#!/usr/bin/env python3
"""C -> PS3 ELF without a PowerPC compiler: clang makes optimised LLVM IR for big-endian ppc64, this file turns it
into PPC64 (ELFv1 calling convention) and links it in the layout of a homebrew that is known to start."""
import re,struct,subprocess,sys,os
CL=['clang','--target=powerpc64-unknown-linux-gnu','-mabi=elfv1','-std=c11','-O1','-ffreestanding','-fno-builtin','-fno-vectorize','-fno-slp-vectorize',
    '-fno-pic','-fno-stack-protector','-fno-unroll-loops','-fno-strict-aliasing','-fwrapv','-S','-emit-llvm','-o','-']
M64=(1<<64)-1
# ---------------------------------------------------------------- IR parsing
TOK=re.compile(r'\s*(c"(?:[^"\\]|\\.)*"|[%@](?:[\w.$-]+|"[^"]*")|"[^"]*"|\.\.\.|-?\d+(?![\w.])|[\w.]+|<\{|\}>|[^\s\w])')
def tokenize(s):
    r=[];p=0;s=s.rstrip()
    while p<len(s):
        m=TOK.match(s,p); assert m,s[p:p+40]; r.append(m.group(1)); p=m.end()
    return r
ATTR=set('fastcc noundef signext zeroext nonnull readonly writeonly readnone captures nocapture noalias returned writable immarg dso_local local_unnamed_addr unnamed_addr inreg'.split())
class P:
    def __init__(s,toks,mod): s.t=toks;s.i=0;s.m=mod
    def pk(s): return s.t[s.i] if s.i<len(s.t) else None
    def nx(s): x=s.t[s.i]; s.i+=1; return x
    def ex(s,x): y=s.nx(); assert y==x,(x,y,s.t[max(0,s.i-8):s.i+5])
    def ac(s,x):
        if s.pk()==x: s.i+=1; return True
    def ty(s):
        x=s.nx()
        if x=='ptr': t='ptr'
        elif x=='void': t='void'
        elif re.fullmatch(r'i\d+',x): t=('i',int(x[1:]))
        elif x[0]=='%': t=s.m.types[x]
        elif x=='[': n=int(s.nx()); s.ex('x'); e=s.ty(); s.ex(']'); t=('a',n,e)
        elif x in('{','<{'):
            f=[]; end='}' if x=='{' else '}>'
            while not s.ac(end): f.append(s.ty()); s.ac(',')
            t=('s',f,x=='<{')
        else: raise Exception(('type',x,s.t))
        return t
    def attrs(s):
        a=set()
        while True:
            x=s.pk()
            if x in ATTR or x in('align','range','dereferenceable','dereferenceable_or_null','initializes','memory','dead_on_unwind','nofpclass'):
                s.nx(); a.add(x)
                if s.pk()=='(':
                    d=0
                    while True:
                        y=s.nx(); d+=(y=='(')-(y==')')
                        if d==0: break
                elif x=='align': s.nx()
            else: return a
    def val(s,t):
        x=s.nx()
        if x[0]=='%': return ('v',x)
        if x[0]=='@': return ('g',x[1:],0)
        if re.fullmatch(r'-?\d+',x): return ('c',int(x)&((1<<(t[1] if t[0]=='i' else 64))-1))
        if x=='true': return ('c',1)
        if x in('false','null','undef','poison','zeroinitializer'): return ('c',0) if t=='ptr' or t[0]=='i' else ('z',)
        if x in('ptrtoint','inttoptr'):                             # constant address as a number: symbols sit below 2 GB
            s.ex('('); a=s.ty(); v=s.val(a); s.ex('to'); b=s.ty(); s.ex(')'); assert v[0] in 'gc' and (b=='ptr' or b[1]>=32); return v
        if x=='getelementptr':
            while s.pk()!='(': s.nx()
            s.ex('('); bt=s.ty(); s.ex(','); pt=s.ty(); b=s.val(pt); o=0; first=True; ct=bt
            while s.ac(','):
                it=s.ty(); k=s.val(it); assert k[0]=='c'; k=k[1]; k-=(1<<it[1]) if k>>(it[1]-1) else 0
                if first: o+=k*size(ct); first=False
                elif ct[0]=='a': o+=k*size(ct[2]); ct=ct[2]
                else: o+=foff(ct,k); ct=ct[1][k]
            s.ex(')'); assert b[0]=='g'; return ('g',b[1],b[2]+o)
        if x[0]=='c' and x[1:2]=='"':
            q=x[2:-1]; o=bytearray(); i=0
            while i<len(q):
                if q[i]=='\\': 
                    if q[i+1]=='\\': o.append(92); i+=2
                    else: o.append(int(q[i+1:i+3],16)); i+=3
                else: o+=q[i].encode('latin1'); i+=1
            return ('b',bytes(o))
        if x in('[','{','<{'):
            end={'[':']','{':'}','<{':'}>'}[x]; r=[]
            while not s.ac(end): et=s.ty(); r.append((et,s.val(et))); s.ac(',')
            return ('l',r)
        raise Exception(('val',x,s.t))
def align(t):
    if t=='ptr': return 8
    if t[0]=='i': return {1:1,8:1,16:2,32:4,64:8}[t[1]]
    if t[0]=='a': return align(t[2])
    return 1 if t[2] else max([align(x) for x in t[1]] or [1])
def size(t):
    if t=='ptr': return 8
    if t[0]=='i': return {1:1,8:1,16:2,32:4,64:8}[t[1]]
    if t[0]=='a': return t[1]*size(t[2])
    o=0
    for x in t[1]:
        if not t[2]: o+=-o%align(x)
        o+=size(x)
    return o+(-o%align(t))
def foff(t,k):
    o=0
    for i,x in enumerate(t[1]):
        if not t[2]: o+=-o%align(x)
        if i==k: return o
        o+=size(x)
class Ins: pass
class Func: pass
class Mod:
    def __init__(s,src,pre):
        s.types={}; s.globals={}; s.funcs=[]; s.pre=pre; s.local=set(); L=src.split('\n')
        td=[(m.group(1),m.group(2)) for l in L for m in [re.match(r'(%[\w.]+) = type (.*)',l)] if m]
        while td:                                                   # any order
            rest=[]
            for n,b in td:
                try: s.types[n]=P(tokenize(b),s).ty()
                except KeyError: rest.append((n,b))
            assert len(rest)<len(td); td=rest
        i=0
        while i<len(L):
            l=L[i]
            if l.startswith('@'): s.glob(l)
            elif l.startswith('define'):
                j=i
                while L[j]!='}': j+=1
                s.func(L[i:j]); i=j
            i+=1
        for f in s.funcs:
            if f.internal: s.local.add(f.name)
    def glob(s,l):
        l=re.sub(r', !\w+ !\d+','',l); p=P(tokenize(l),s); n=p.nx()[1:]; p.ex('='); ext=False; ro=False
        while p.pk() not in('global','constant'):
            x=p.nx()
            if x=='external': ext=True
            if x in('private','internal'): s.local.add(n)
        ro=p.nx()=='constant'; t=p.ty()
        if ext: return
        v=p.val(t); al=align(t)
        if p.ac(','): p.ex('align'); al=int(p.nx())
        s.globals[n]=(t,v,al,ro)
    def func(s,L):
        f=Func(); h=L[0]; f.internal=' internal ' in h; p=P(tokenize(h[len('define'):].rsplit('{',1)[0]),s)
        while p.pk() in('dso_local','internal','noundef','signext','zeroext','range','nonnull','noalias','fastcc') or p.pk()=='(' :
            p.attrs() or p.nx()
        f.ret=p.ty(); f.name=p.nx()[1:]; p.ex('('); f.params=[]
        while not p.ac(')'): t=p.ty(); p.attrs(); f.params.append((t,p.nx())); p.ac(',')
        n=len(f.params); f.blocks=[]; cur=('%%%d'%n,[]); f.blocks.append(cur); j=1
        # unnamed entry block label = number after the parameters
        while j<len(L):
            l=L[j].split(' ;')[0] if not 'c"' in L[j] else L[j]; j+=1
            if not l.strip(): continue
            m=re.match(r'([\w.]+):',l)
            if m: cur=('%'+m.group(1),[]); f.blocks.append(cur); continue
            if l.strip().startswith('switch'):
                while ']' not in l: l+=' '+L[j].strip(); j+=1
            l=re.sub(r',? ![\w.]+ !\d+','',l); l=re.sub(r' #\d+','',l); cur[1].append(s.ins(l,f))
        s.funcs.append(f)
    def ins(s,l,f):
        p=P(tokenize(l),s); I=Ins(); I.d=None; I.src=l
        if len(p.t)>1 and p.t[1]=='=': I.d=p.nx(); p.nx()
        o=p.nx()
        if o in('tail','musttail','notail'): o=p.nx()
        I.op=o; B='add sub mul udiv sdiv urem srem and or xor shl lshr ashr'.split()
        def flags(): 
            while p.pk() in('nuw','nsw','exact','disjoint','nneg','inbounds','nusw','samesign','volatile'): p.nx()
        def lab(): p.ex('label'); return p.nx()
        if o in B: flags(); I.t=p.ty(); a=p.val(I.t); p.ex(','); I.a=[a,p.val(I.t)]
        elif o=='icmp': flags(); I.c=p.nx(); I.t=p.ty(); a=p.val(I.t); p.ex(','); I.a=[a,p.val(I.t)]
        elif o in('zext','sext','trunc','ptrtoint','inttoptr'): flags(); I.t=p.ty(); I.a=[p.val(I.t)]; p.ex('to'); I.t2=p.ty()
        elif o=='freeze': I.t=p.ty(); I.a=[p.val(I.t)]
        elif o=='select': p.ty(); c=p.val(('i',1)); p.ex(','); I.t=p.ty(); a=p.val(I.t); p.ex(','); p.ty(); I.a=[c,a,p.val(I.t)]
        elif o=='load': flags(); I.t=p.ty(); p.ex(','); p.ty(); I.a=[p.val('ptr')]
        elif o=='store': flags(); I.t=p.ty(); v=p.val(I.t); p.ex(','); p.ty(); I.a=[v,p.val('ptr')]
        elif o=='alloca': I.t=p.ty(); I.a=[]; I.al=8; assert p.ac(','); p.ex('align'); I.al=int(p.nx())
        elif o=='getelementptr':
            flags(); ct=p.ty(); p.ex(','); p.ty(); I.a=[p.val('ptr')]; I.k=0; I.ix=[]; first=True
            while p.ac(','):
                it=p.ty(); v=p.val(it)
                if first: sz=size(ct); first=False
                elif ct[0]=='a': ct=ct[2]; sz=size(ct)
                else: I.k+=foff(ct,v[1]); ct=ct[1][v[1]]; continue
                if v[0]=='c': k=v[1]; k-=(1<<it[1]) if k>>(it[1]-1) else 0; I.k+=k*sz
                else: I.ix.append((len(I.a),it[1],sz)); I.a.append(v)
        elif o=='phi':
            I.t=p.ty(); I.phi={}
            while p.ac('['): v=p.val(I.t); p.ex(','); b=p.nx(); p.ex(']'); I.phi[b]=v; p.ac(',')
            I.a=[]
        elif o=='br':
            if p.pk()=='label': I.a=[]; I.l=[lab()]
            else: p.ty(); I.a=[p.val(('i',1))]; p.ex(','); a=lab(); p.ex(','); I.l=[a,lab()]
        elif o=='switch':
            I.t=p.ty(); I.a=[p.val(I.t)]; p.ex(','); I.l=[lab()]; p.ex('['); I.cs=[]
            while not p.ac(']'): p.ty(); c=p.val(I.t)[1]; p.ex(','); b=lab(); I.cs.append((c,b)); I.l.append(b)
        elif o=='ret': I.t=p.ty(); I.a=[] if I.t=='void' else [p.val(I.t)]; I.l=[]
        elif o=='unreachable': I.a=[]; I.l=[]
        elif o=='call':
            p.attrs(); I.t=p.ty()
            if p.pk()=='(':
                while p.nx()!=')': pass
            c=p.nx(); assert c[0]=='@',l; I.f=c[1:]; p.ex('('); I.a=[]; I.at=[]
            while not p.ac(')'): t=p.ty(); a=p.attrs(); I.a.append(p.val(t)); I.at.append((t,a)); p.ac(',')
        else: raise Exception(('ins',l))
        return I
# ---------------------------------------------------------------- PPC64 encoder
class Asm:
    def __init__(s): s.w=[]; s.lab={}; s.fix=[]
    def e(s,w): assert 0<=w<1<<32; s.w.append(w)
    def L(s,n): assert n not in s.lab,n; s.lab[n]=len(s.w)
    def D(s,op,d,a,i): assert -32768<=i<32768,i; s.e(op<<26|d<<21|a<<16|i&0xffff)
    def U(s,op,d,a,i): assert 0<=i<65536; s.e(op<<26|d<<21|a<<16|i)
    def X(s,x,d,a,b): s.e(31<<26|d<<21|a<<16|b<<11|x<<1)
    def addi(s,d,a,i): assert a!=0; s.D(14,d,a,i)
    def li(s,d,v):
        v&=M64; sv=v-(1<<64) if v>>63 else v
        if -32768<=sv<32768: s.D(14,d,0,sv)
        elif -(1<<31)<=sv<1<<31: s.e(15<<26|d<<21|(sv>>16&0xffff)); (sv&0xffff) and s.U(24,d,d,sv&0xffff)
        elif v<1<<32: s.D(14,d,0,0); s.U(25,d,d,v>>16); (v&0xffff) and s.U(24,d,d,v&0xffff)
        else:
            s.li(d,(sv>>32)&M64); s.sldi(d,d,32); (v>>16&0xffff) and s.U(25,d,d,v>>16&0xffff); (v&0xffff) and s.U(24,d,d,v&0xffff)
    def mr(s,d,a):
        if d!=a: s.X(444,a,d,a)
    def rld(s,k,a,r,sh,m): s.e(30<<26|r<<21|a<<16|(sh&31)<<11|(m&31)<<6|(m>>5)<<5|k<<2|(sh>>5)<<1)
    def clrldi(s,a,r,n): s.rld(0,a,r,0,n)
    def sldi(s,a,r,n): s.rld(1,a,r,n,63-n)
    def srdi(s,a,r,n): s.rld(0,a,r,(64-n)&63,n)
    def sradi(s,a,r,n): s.e(31<<26|r<<21|a<<16|(n&31)<<11|413<<2|(n>>5)<<1)
    def mask(s,a,r,n):
        if n<64: s.clrldi(a,r,64-n)
        else: s.mr(a,r)
    def sx(s,a,r,n):
        if n==64: s.mr(a,r)
        elif n in(8,16,32): s.X({8:954,16:922,32:986}[n],r,a,0)
        else: s.sldi(a,r,64-n); s.sradi(a,a,64-n)
    def ldst(s,st,n,r,a,o):
        if n==64: assert o%4==0 and -32768<=o<32768; s.e((62 if st else 58)<<26|r<<21|a<<16|o&0xfffc)
        else: s.D({8:38,16:44,32:36}[n] if st else {8:34,16:40,32:32}[n],r,a,o)
    def cmp(s,sg,a,b): s.X(0 if sg else 32,7<<2|1,a,b)
    def bc(s,bo,bi,l): s.fix.append((len(s.w),'bc',l)); s.e(16<<26|bo<<21|bi<<16)
    def b(s,l,lk=0): s.fix.append((len(s.w),'b',l)); s.e(18<<26|lk)
    def mflr(s,r): s.e(0x7c0802a6|r<<21)
    def mtlr(s,r): s.e(0x7c0803a6|r<<21)
    def mtctr(s,r): s.e(0x7c0903a6|r<<21)
    def blr(s): s.e(0x4e800020)
    def ga(s,d,sym,o=0): s.fix.append((len(s.w),'ga',(sym,o))); s.e(15<<26|d<<21); s.e(24<<26|d<<21|d<<16)
CC={'eq':(12,30),'ne':(4,30),'ugt':(12,29),'sgt':(12,29),'uge':(4,28),'sge':(4,28),'ult':(12,28),'slt':(12,28),'ule':(4,29),'sle':(4,29)}   # cr7
INTR=('llvm.lifetime','llvm.assume','llvm.experimental.noalias')
def reads(I): return [a[1] for a in I.a if a[0]=='v']
# ---------------------------------------------------------------- code generation
class Gen:
    def __init__(s,A,mod,ext): s.A=A;s.m=mod;s.ext=ext;s.n=0
    def sym(s,n): return s.m.pre+n if n in s.m.local else n
    def fold(s,f):
        """opt: addresses inside loads / stores. Values are SSA, so the base of a getelementptr may be used wherever its result is"""
        G={I.d:I for n,b in f.blocks for I in b if I.op=='getelementptr'}; cnt={}
        for n,b in f.blocks:
            for I in b:
                for v in reads(I)+([v[1] for v in I.phi.values() if v[0]=='v'] if I.op=='phi' else []): cnt[v]=cnt.get(v,0)+1
        for n,b in f.blocks:
            for I in b:
                if I.op not in('load','store'): continue
                j=0 if I.op=='load' else 1; I.off=0; I.xi=None; w=64 if I.t=='ptr' else I.t[1]
                while I.a[j][0]=='v' and I.a[j][1] in G:
                    g=G[I.a[j][1]]; k=I.off+g.k
                    if not g.ix and -30000<k<30000 and (w<64 or k%4==0): I.off=k; I.a=list(I.a); I.a[j]=g.a[0]; continue
                    if len(g.ix)==1 and k==0 and I.xi is None and cnt[g.d]==1 and (g.ix[0][2]&(g.ix[0][2]-1))==0 and g.a[g.ix[0][0]][0]=='v' and g.a[0][0]!='c':
                        x,xw,z=g.ix[0]; I.a=list(I.a); I.a[j]=g.a[0]; I.a.append(g.a[x]); I.xi=(len(I.a)-1,xw,z)
                    break
        while 1:                                                       # address calculations nobody needs any more
            u=set()
            for n,b in f.blocks:
                for I in b: u|=set(reads(I))|({v[1] for v in I.phi.values() if v[0]=='v'} if I.op=='phi' else set())
            nb=[(n,[I for I in b if not(I.op=='getelementptr' and I.d not in u)]) for n,b in f.blocks]
            if sum(len(b) for _,b in nb)==sum(len(b) for _,b in f.blocks): break
            f.blocks=nb
    def mem(s,I,st,n,r,p):
        """load / store register r; p = operand index of the address"""
        A=s.A; v=I.a[p]; o=getattr(I,'off',0); x=getattr(I,'xi',None)
        if x:
            b=s.use(v,3); q=s.use(I.a[x[0]],12)
            if x[1]<64: A.sx(12,q,x[1]); q=12
            if x[2]!=1: A.sldi(12,q,x[2].bit_length()-1); q=12
            assert b!=0; A.X(({8:215,16:407,32:151,64:149} if st else {8:87,16:279,32:23,64:21})[n],r,b,q); return
        if v[0]=='v' and v[1] in s.alloca and s.alloca[v[1]]+o<32000: A.ldst(st,n,r,1,s.alloca[v[1]]+o); return
        A.ldst(st,n,r,s.use(v,3),o)
    def func(s,f):
        A=s.A; s.f=f; blk=dict(f.blocks); s.alloca={}; ty={}
        f.blocks=[(n,[I for I in b if not(I.op=='call' and I.f.startswith(INTR))]) for n,b in f.blocks]
        opt=getattr(s,'opt',0)
        if opt: s.fold(f)
        blk=dict(f.blocks)
        for t,n in f.params: ty[n]=t
        nph=0; out=48+64
        for n,b in f.blocks:
            for I in b:
                if I.op=='alloca': out+=-out%max(16 if I.al>=16 else 8,I.al); s.alloca[I.d]=out; out+=size(I.t)
        # liveness
        succ={n:list(dict.fromkeys(b[-1].l)) for n,b in f.blocks}; use={};df={}
        isv=lambda v: v not in s.alloca
        for n,b in f.blocks:
            u=set();d=set()
            for I in b:
                if I.op!='phi': u|={v for v in reads(I) if isv(v)}-d
                if I.d and isv(I.d): d.add(I.d)
            use[n]=u;df[n]=d
        phid={n:{I.d for I in b if I.op=='phi'} for n,b in f.blocks}
        phiu=lambda n,p:{I.phi[p][1] for I in blk[n] if I.op=='phi' and I.phi[p][0]=='v' and isv(I.phi[p][1])}
        li={n:set() for n in blk}; lo={n:set() for n in blk}; ch=True
        while ch:
            ch=False
            for n,b in reversed(f.blocks):
                o=set()
                for q in succ[n]: o|=(li[q]-phid[q])|phiu(q,n)
                i=use[n]|(o-df[n])|phid[n]
                if o!=lo[n] or i!=li[n]: lo[n]=o;li[n]=i;ch=True
        # weights by loop depth (back edge = to an earlier block in layout)
        order={n:i for i,(n,_) in enumerate(f.blocks)}; dep={n:0 for n in blk}; pred={n:[] for n in blk}
        for n in blk:
            for q in succ[n]: pred[q].append(n)
        heads={}
        for n in blk:
            for q in succ[n]:
                if order[q]<=order[n]:
                    body={q,n};st=[n] if n!=q else []
                    while st:
                        x=st.pop()
                        for y in pred[x]:
                            if y not in body: body.add(y);st.append(y)
                    heads.setdefault(q,set()).update(body)
        for bd in heads.values():
            for x in bd: dep[x]+=1
        adj={};wt={}
        def node(v): adj.setdefault(v,set());wt.setdefault(v,0)
        def clique(S):
            for v in S: node(v)
            for v in S: adj[v]|=S-{v}
        P0={n for _,n in f.params}; clique(P0|li[f.blocks[0][0]])
        for n,b in f.blocks:
            w=8**min(dep[n],6); live=set(lo[n]); clique(live) if n==f.blocks[0][0] else None
            for q in succ[n]:
                for v in phiu(q,n): node(v);wt[v]+=w
            for I in reversed(b):
                if I.op=='phi': continue
                if I.d and isv(I.d):
                    node(I.d);wt[I.d]+=w; live.discard(I.d)
                    for v in live: node(v);adj[v].add(I.d);adj[I.d].add(v)
                for v in reads(I):
                    if isv(v): node(v);wt[v]+=w;live.add(v)
            for v in phid[n]: node(v);wt[v]+=w
            clique(phid[n]|live)
        s.loc={};used=set(); rel={}
        if opt:                                                        # values that should share a register: loop variables, plain conversions
            for n,b in f.blocks:
                w=8**min(dep[n],6)
                for I in b:
                    if I.op=='phi': P=[(v[1],8**min(dep[p],6)) for p,v in I.phi.items() if v[0]=='v']
                    elif I.op in('zext','ptrtoint','inttoptr','trunc','freeze','getelementptr','add','sub','or','and','xor','shl','lshr') and I.a[0][0]=='v': P=[(I.a[0][1],w//2 or 1)]
                    else: continue
                    for v,q in P:
                        if v in adj and I.d in adj and v!=I.d: rel.setdefault(v,{}); rel.setdefault(I.d,{}); rel[v][I.d]=rel[v].get(I.d,0)+q; rel[I.d][v]=rel[I.d].get(v,0)+q
        for v in sorted(adj,key=lambda v:(-wt[v]/(1+len(adj[v])**.5),v)):
            t={s.loc[u] for u in adj[v] if u in s.loc}
            pr={}
            for u,q in rel.get(v,{}).items():
                if u in s.loc and s.loc[u][0]=='r' and s.loc[u] not in t: pr[s.loc[u][1]]=pr.get(s.loc[u][1],0)+q
            for r in sorted(pr,key=lambda r:(-pr[r],-r))+list(range(31,13,-1)):
                if ('r',r) not in t: s.loc[v]=('r',r);used.add(r);break
            else:
                k=0
                while ('s',k) in t: k+=1
                s.loc[v]=('s',k);nph=max(nph,k+1)
        for v in adj:
            for u in adj[v]: assert s.loc[u]!=s.loc[v],(f.name,u,v)
        out+=-out%8; s.slot=out; out+=8*nph; sv=out; used=sorted(used); out+=8*len(used); F=out+(-out%16); assert F<32000,(f.name,F); s.F=F
        s.maxframe=F; f.frame=F; f.priv=(s.slot,F)
        A.L('F:'+s.sym(f.name)); A.mflr(0); A.ldst(1,64,0,1,16); A.e(62<<26|1<<21|1<<16|(-F&0xfffc)|1)
        for i,r in enumerate(used): A.ldst(1,64,r,1,sv+8*i)
        assert len(f.params)<=8,f.name
        for i,(t,n) in enumerate(f.params):
            if n not in s.loc: continue
            w=64 if t=='ptr' else t[1]; A.mask(0 if s.loc[n][0]=='s' else s.loc[n][1],3+i,w)
            if s.loc[n][0]=='s': A.ldst(1,64,0,1,s.slot+8*s.loc[n][1])
        s.ep=[(r,sv+8*i) for i,r in enumerate(used)]
        cnt={}
        for n,b in f.blocks:
            for I in b:
                for v in reads(I): cnt[v]=cnt.get(v,0)+1
                if I.op=='phi':
                    for v in I.phi.values():
                        if v[0]=='v': cnt[v[1]]=cnt.get(v[1],0)+1
        for bi,(n,b) in enumerate(f.blocks):
            s.next=f.blocks[bi+1][0] if bi+1<len(f.blocks) else None; s.cur=n
            A.L(s.lb(n)); s.fused=None
            for i,I in enumerate(b):
                if I.op=='icmp' and i+1<len(b) and b[i+1].op in('br','select') and b[i+1].a and b[i+1].a[0]==('v',I.d) and cnt[I.d]==1: s.compare(I); s.fused=I; continue
                s.ins(I); s.fused=None
    def lb(s,n): return s.sym(s.f.name)+'/'+n
    def tmpl(s): s.n+=1; return '.%s%d'%(s.m.pre,s.n)
    # operands: values are kept zero-extended to 64 bits
    def use(s,v,tmp):
        A=s.A
        if v[0]=='c': A.li(tmp,v[1]); return tmp
        if v[0]=='g': A.ga(tmp,s.addrsym(v[1]),v[2]); return tmp
        if v[1] in s.alloca: A.addi(tmp,1,s.alloca[v[1]]); return tmp
        l=s.loc[v[1]]
        if l[0]=='r': return l[1]
        A.ldst(0,64,tmp,1,s.slot+8*l[1]); return tmp
    def addrsym(s,n): return s.sym(n)
    def into(s,v,r): s.A.mr(r,s.use(v,r))
    def dst(s,d,tmp=3): l=s.loc[d]; return l[1] if l[0]=='r' else tmp
    def fin(s,d,r):
        l=s.loc[d]
        if l[0]=='r': s.A.mr(l[1],r)
        else: s.A.ldst(1,64,r,1,s.slot+8*l[1])
    def compare(s,I):
        n=64 if I.t=='ptr' else I.t[1]; sg=I.c[0]=='s'; A=s.A
        a=s.use(I.a[0],3)
        if sg and n<64: A.sx(3,a,n); a=3
        k=I.a[1]
        if k[0]=='c':
            v=k[1]-(1<<n) if sg and k[1]>>(n-1) else k[1]
            if sg and -32768<=v<32768: A.D(11,7<<2|1,a,v); return
            if not sg and v<65536: A.U(10,7<<2|1,a,v); return
        b=s.use(k,4)
        if sg and n<64: A.sx(4,b,n); b=4
        A.cmp(sg,a,b)
    def moves(s,q):
        M=[(s.loc[I.d],I.phi[s.cur]) for I in dict(s.f.blocks)[q] if I.op=='phi']; A=s.A
        L=lambda v: s.loc[v[1]] if v[0]=='v' and v[1] in s.loc else None
        M=[[d,L(v),v] for d,v in M if L(v)!=d]
        def put(d,src,v):
            if src=='T': r=11
            elif src: 
                r=src[1] if src[0]=='r' else 12
                if src[0]=='s': A.ldst(0,64,12,1,s.slot+8*src[1])
            else: r=s.use(v,d[1] if d[0]=='r' else 12)
            if d[0]=='r': A.mr(d[1],r)
            else: A.ldst(1,64,r,1,s.slot+8*d[1])
        while M:
            for m in M:
                if not any(x[1]==m[0] for x in M if x is not m): put(*m); M.remove(m); break
            else:
                d=M[0][0]; assert not any(x[1]=='T' for x in M)
                if d[0]=='r': A.mr(11,d[1])
                else: A.ldst(0,64,11,1,s.slot+8*d[1])
                for x in M:
                    if x[1]==d: x[1]='T'
    def goto(s,q,last=True):
        s.moves(q)
        if not(last and q==s.next): s.A.b(s.lb(q))
    def ins(s,I):
        A=s.A;o=I.op
        if o in('phi','alloca'): return
        if o=='br':
            if len(I.l)==1 or I.l[0]==I.l[1]: return s.goto(I.l[0])
            if s.fused: bo,bi=CC[s.fused.c]
            else: A.U(10,7<<2|1,s.use(I.a[0],3),0); bo,bi=CC['ne']
            t,e=I.l; has=lambda q:any(x.op=='phi' for x in dict(s.f.blocks)[q])
            # near branch over a far one: always in range
            free=lambda q: getattr(s,'short',0) and not any(x.op=='phi' and not(x.phi[s.cur][0]=='v' and s.loc.get(x.phi[s.cur][1])==s.loc[x.d]) for x in dict(s.f.blocks)[q])
            if free(t) and t!=s.next: A.bc(bo,bi,s.lb(t)); s.goto(e); return           # one instruction; the link step checks the range
            if free(e): A.bc(bo^8,bi,s.lb(e)); s.goto(t); return
            y=s.tmpl(); A.bc(bo^8,bi,y); s.goto(t,False); A.L(y); s.goto(e); return
        if o=='switch':
            n=I.t[1]; r=s.use(I.a[0],5)
            for c,q in I.cs:
                if c<65536: A.U(10,7<<2|1,r,c)
                else: A.li(4,c); A.cmp(0,r,4)
                y=s.tmpl(); A.bc(4,30,y); s.goto(q,False); A.L(y)
            return s.goto(I.l[0])
        if o=='unreachable': return A.e(0x7fe00008)
        if o=='ret':
            if I.a:
                s.into(I.a[0],3)
                if I.t!='ptr' and I.t[1]==32: A.sx(3,3,32) if False else None
            for r,x in s.ep: A.ldst(0,64,r,1,x)
            A.addi(1,1,s.F); A.ldst(0,64,0,1,16); A.mtlr(0); A.blr(); return
        opt=getattr(s,'opt',0)
        if o=='store' and opt:
            n=64 if I.t=='ptr' else 8 if I.t[1]==1 else I.t[1]; s.mem(I,1,n,s.use(I.a[0],4),1); return
        if o=='store':
            n=64 if I.t=='ptr' else 8 if I.t[1]==1 else I.t[1]; r=s.use(I.a[0],4); A.ldst(1,n,r,s.use(I.a[1],3),0); return
        if o=='call': return s.call(I)
        d=I.d
        if d not in s.loc: return
        D=s.dst(d)
        if opt and s.better(I,D): return s.fin(d,D)
        if o=='load':
            n=64 if I.t=='ptr' else 8 if I.t[1]==1 else I.t[1]; A.ldst(0,n,D,s.use(I.a[0],3),0)
        elif o in('zext','ptrtoint','inttoptr','trunc','freeze'):
            a=s.use(I.a[0],3); n=lambda t:64 if t=='ptr' else t[1]
            if o!='freeze' and n(I.t2)<n(I.t): A.mask(D,a,n(I.t2))
            else: A.mr(D,a)
        elif o=='sext': A.sx(3,s.use(I.a[0],3),I.t[1]); A.mask(D,3,I.t2[1])
        elif o=='icmp':
            s.compare(I); bo,bi=CC[I.c]; y=s.tmpl(); A.li(4,1); A.bc(bo,bi,y); A.li(4,0); A.L(y); A.mr(D,4)
        elif o=='select':
            if s.fused: bo,bi=CC[s.fused.c]
            else: A.U(10,7<<2|1,s.use(I.a[0],3),0); bo,bi=CC['ne']
            y=s.tmpl(); s.into(I.a[1],5); A.bc(bo,bi,y); s.into(I.a[2],5); A.L(y); A.mr(D,5)
        elif o=='getelementptr':
            b=s.use(I.a[0],3); k=I.k
            for j,w,z in I.ix:
                x=s.use(I.a[j],4)
                if w<64: A.sx(4,x,w); x=4
                if z!=1:
                    if z&(z-1)==0: A.sldi(4,x,z.bit_length()-1)
                    else: assert z<32768; A.D(7,4,x,z)
                    x=4
                A.X(266,3,b,x); b=3
            if k:
                if -32768<=k<32768: A.addi(3,b,k)
                else: A.li(4,k); A.X(266,3,b,4)
                b=3
            A.mr(D,b)
        else:
            n=I.t[1]; a=s.use(I.a[0],3); k=I.a[1]; c=k[1] if k[0]=='c' else None; sc=None if c is None else c-(1<<n) if c>>(n-1) else c
            if o=='add' and c is not None and -32768<=sc<32768: A.addi(3,a,sc); A.mask(D,3,n)
            elif o=='mul' and c is not None and -32768<=sc<32768: A.D(7,3,a,sc); A.mask(D,3,n)
            elif o=='and' and c is not None and c&(c+1)==0 and c: A.clrldi(D,a,64-c.bit_length())
            elif o in('or','xor') and c is not None and c<65536: A.U({'or':24,'xor':26}[o],a,D,c)
            elif o in('shl','lshr','ashr') and c is not None:
                assert c<n
                if o=='shl': A.sldi(3,a,c) if c else A.mr(3,a); A.mask(D,3,n)
                elif o=='lshr': A.srdi(D,a,c) if c else A.mr(D,a)
                else: A.sx(3,a,n); A.sradi(3,3,c); A.mask(D,3,n)
            else:
                b=s.use(k,4)
                if o=='add': A.X(266,3,a,b)
                elif o=='sub': A.X(40,3,b,a)
                elif o=='mul': A.X(233,3,a,b)
                elif o in('and','or','xor'): A.X({'and':28,'or':444,'xor':316}[o],a,3,b)
                elif o=='shl': A.X(27,a,3,b)
                elif o=='lshr': A.X(539,a,3,b)
                elif o=='ashr': A.sx(3,a,n); A.X(794,3,3,b)
                elif o in('udiv','urem'):
                    x=457 if n==64 else 459; A.X(x,5,a,b); n<64 and A.clrldi(5,5,32)
                    if o=='urem': A.X(233,5,5,b); A.X(40,3,5,a)
                    else: A.mr(3,5)
                elif o in('sdiv','srem'):
                    A.sx(6,a,n); A.sx(7,b,n); A.X(489,5,6,7)
                    if o=='srem': A.X(233,5,5,7); A.X(40,3,5,6)
                    else: A.mr(3,5)
                A.mask(D,3,n)
        s.fin(d,D)
    def better(s,I,D):
        """opt: same results with fewer instructions. D may be the register of an operand: it is only written by the last instruction that reads operands"""
        A=s.A; o=I.op; nb=lambda t:64 if t=='ptr' else t[1]
        opr=lambda v: s.loc[v[1]][1] if v[0]=='v' and v[1] in s.loc and s.loc[v[1]][0]=='r' else None
        if o=='load': s.mem(I,0,64 if I.t=='ptr' else 8 if I.t[1]==1 else I.t[1],D,0); return 1
        if o=='sext' and I.t2[1]==64 and I.t[1] in(8,16,32): A.sx(D,s.use(I.a[0],3),I.t[1]); return 1
        if o=='icmp': s.compare(I); bo,bi=CC[I.c]; y=s.tmpl(); A.li(D,1); A.bc(bo,bi,y); A.li(D,0); A.L(y); return 1
        if o=='select':
            if s.fused: bo,bi=CC[s.fused.c]
            else: A.U(10,7<<2|1,s.use(I.a[0],3),0); bo,bi=CC['ne']
            p,q=I.a[1],I.a[2]
            if opr(q)==D: p,q=q,p; bo^=8                               # the value already in place stays
            y=s.tmpl(); s.into(p,D); A.bc(bo,bi,y); s.into(q,D); A.L(y); return 1
        if o=='getelementptr':
            b=s.use(I.a[0],3); k=I.k; L=len(I.ix); kk=k and -32768<=k<32768
            for i,(j,w,z) in enumerate(I.ix):
                x=s.use(I.a[j],4)
                if w<64: A.sx(4,x,w); x=4
                if z!=1:
                    if z&(z-1)==0: A.sldi(4,x,z.bit_length()-1)
                    else: assert z<32768; A.D(7,4,x,z)
                    x=4
                T=D if i==L-1 and not k else 3; A.X(266,T,b,x); b=T
            if kk: A.addi(D,b,k); return 1
            if k: A.li(4,k); A.X(266,D,b,4); return 1
            A.mr(D,b); return 1
        if o in('add','sub','mul','and','or','xor','shl','lshr','ashr'):
            n=I.t[1]; k=I.a[1]; c=k[1] if k[0]=='c' else None; sc=None if c is None else c-(1<<n) if c>>(n-1) else c
            if n==64 and c is None and o in('add','sub','mul','and','or','xor'):
                a=s.use(I.a[0],3); b=s.use(k,4)
                if o in('add','mul'): A.X({'add':266,'mul':233}[o],D,a,b)
                elif o=='sub': A.X(40,D,b,a)
                else: A.X({'and':28,'or':444,'xor':316}[o],a,D,b)
                return 1
            if n<64 and c is None and o in('and','or','xor'):          # zero-extended operands give a zero-extended result
                a=s.use(I.a[0],3); b=s.use(k,4); A.X({'and':28,'or':444,'xor':316}[o],a,D,b); return 1
            if n==64 and c is not None and -32768<=sc<32768 and o in('add','mul'):
                a=s.use(I.a[0],3)
                if o=='add': A.addi(D,a,sc)
                else: A.D(7,D,a,sc)
                return 1
            if n<=32 and c and o=='shl': A.e(21<<26|s.use(I.a[0],3)<<21|D<<16|c<<11|(32-n)<<6|(31-c)<<1); return 1
            if n==64 and c and o=='shl': A.sldi(D,s.use(I.a[0],3),c); return 1
            if n==32 and c and o=='ashr': A.X(824,s.use(I.a[0],3),3,c); A.clrldi(D,3,32); return 1     # srawi
            if n==64 and c and o=='ashr': A.sradi(D,s.use(I.a[0],3),c); return 1
        return 0
    def call(s,I):
        A=s.A;n=I.f
        m=re.match(r'llvm\.(memcpy|memset|memmove)\.',n)
        if m: I.a=I.a[:3];I.at=I.at[:3];n='mem'+m.group(1)[3:];assert m.group(1)!='memmove',I.src; f=n
        else:
            m=re.match(r'llvm\.([us]max|[us]min|usub\.sat|abs)\.i(\d+)',n)
            if m:
                w=int(m.group(2));k=m.group(1);D=s.dst(I.d) if I.d in s.loc else 3
                s.into(I.a[0],5)
                if k=='abs':
                    A.sx(5,5,w);A.D(11,7<<2|1,5,0);y=s.tmpl();A.bc(4,28,y);A.X(104,5,5,0);A.L(y);A.mask(D,5,w)
                else:
                    s.into(I.a[1],6);p,q=5,6
                    if k[0]=='s': A.sx(7,5,w);A.sx(8,6,w);p,q=7,8
                    A.cmp(k[0]=='s',p,q);y=s.tmpl()
                    if k=='usub.sat': A.X(40,7,6,5);A.bc(4,28,y);A.li(7,0);A.L(y);A.mr(D,7)
                    else: A.bc(4,29 if 'min' in k else 28,y);A.mr(5,6);A.L(y);A.mr(D,5)
                if I.d in s.loc: s.fin(I.d,D)
                return
            m=re.match(r'llvm\.fshl\.i(32|64)',n)
            if m and I.a[2][0]=='c':                                 # rotate / funnel shift by a constant
                w=int(m.group(1));k=I.a[2][1]%w; s.into(I.a[0],5); s.into(I.a[1],6); D=s.dst(I.d); assert k
                A.sldi(5,5,k);A.srdi(6,6,w-k);A.X(444,5,D,6);A.mask(D,D,w);s.fin(I.d,D);return
            m=re.match(r'llvm\.ct([tl])z\.i(32|64)',n)
            if m:                                                   # zero input: only when declared impossible (i1 true)
                w=int(m.group(2)); assert I.a[1]==('c',1) or m.group(1)=='l',I.src; s.into(I.a[0],5); D=s.dst(I.d)
                if m.group(1)=='t': A.X(104,6,5,0);A.X(28,5,5,6);A.X(58,5,5,0);A.D(8,D,5,63)
                else: A.X(58,5,5,0);A.addi(D,5,w-64)
                s.fin(I.d,D);return
            assert not n.startswith('llvm.'),I.src; f=n
        assert len(I.a)<=8
        for i,(v,(t,at)) in enumerate(zip(I.a,I.at)):
            s.into(v,3+i)
            if 'signext' in at: A.sx(3+i,3+i,t[1])
        if n in s.ext: s.ext[n].add(s.sym(s.f.name)); A.b('S:'+n,1); A.ldst(0,64,2,1,40)
        else: A.b('F:'+s.sym(f),1)
        if I.d and I.d in s.loc: A.mask(3,3,64 if I.t=='ptr' else I.t[1]); s.fin(I.d,3)
# ---------------------------------------------------------------- firmware imports and link
LIBS={'sysPrxForUser':['sysThreadInitialzeTLS','sysProcessExit'],
 'cellSysutil':['videoGetState','videoGetResolution','videoConfigure','sysUtilRegisterCallbackEx','sysUtilUnregisterCallback','sysUtilCheckCallback','sysUtilGetSystemParamInt'],
 'cellGcmSys':['gcmInitBodyEx','gcmSetDisplayBuffer','gcmGetControlRegister','gcmAddressToOffset','gcmGetConfiguration','gcmSetFlipMode','gcmGetFlipStatus','gcmResetFlipStatus','gcmSetFlipCommand','gcmSetWaitFlip'],
 'sys_io':['ioPadInit','ioPadEnd','ioPadGetInfo2','ioPadGetData'],
 'sys_fs':['sysFsOpen','sysFsClose','sysFsRead','sysFsWrite','sysFsUnlink','sysFsOpendir','sysFsReaddir','sysFsClosedir']}
def fnids(root):
    import glob; N={}
    for f in glob.glob(root+'/ppu/sprx/*/exports.h'):
        for n,h in re.findall(r'EXPORT(?:_VA)?\((\w+),\s*(0x[0-9a-fA-F]+)',open(f).read()): N[n]=int(h,16)
    return N
def runtime(A):
    A.L('F:_start')                                  # r7-r10: thread-local storage arguments from the loader
    A.ga(2,'TOC'); A.e(0xf821ff91); A.li(0,0); A.ldst(1,64,0,1,0)
    A.mr(3,7); A.clrldi(4,8,32); A.clrldi(5,9,32); A.clrldi(6,10,32); A.b('S:sysThreadInitialzeTLS',1); A.ldst(0,64,2,1,40)
    A.b('F:main',1); A.sx(3,3,32); A.b('S:sysProcessExit',1); A.ldst(0,64,2,1,40); A.L('spin'); A.b('spin')
    A.L('F:lv2'); A.mflr(0); A.ldst(1,64,0,1,16); A.mr(11,3)          # the kernel destroys LR
    for r in(3,4,5,6): A.mr(r,r+1)
    A.li(7,0); A.li(8,0); A.li(9,0); A.li(10,0)
    A.e(0x44000002); A.ldst(0,64,0,1,16); A.mtlr(0); A.blr()
    A.L('F:call_opd'); A.mflr(0); A.ldst(1,64,0,1,16); A.e(0xf821ff91); A.ldst(1,64,2,1,40)
    A.mr(9,3); A.mr(3,4); A.mr(4,5); A.ldst(0,32,0,9,0); A.ldst(0,32,2,9,4); A.mtctr(0); A.e(0x4e800421)
    A.ldst(0,64,2,1,40); A.addi(1,1,0x70); A.ldst(0,64,0,1,16); A.mtlr(0); A.sx(3,3,32); A.blr()
    A.L('F:hw_sync'); A.e(0x7c0004ac); A.blr()
    A.L('F:copy64'); A.U(10,1,5,0); A.e(0x4d820020); A.mtctr(5); A.li(12,256); A.L('c64'); A.X(278,0,4,12)      # beqlr; dcbt 256 bytes ahead
    for i in range(8): A.ldst(0,64,[0,6,7,8,9,10,11,5][i],4,8*i)
    for i in range(8): A.ldst(1,64,[0,6,7,8,9,10,11,5][i],3,8*i)
    A.addi(4,4,64); A.addi(3,3,64); A.bc(16,0,'c64'); A.blr()
    A.L('F:memset'); A.U(10,1,5,0); A.e(0x4d820020); A.mtctr(5); A.mr(6,3); A.L('ms'); A.ldst(1,8,4,6,0); A.addi(6,6,1); A.bc(16,0,'ms'); A.blr()
    A.L('F:memcpy'); A.U(10,1,5,0); A.e(0x4d820020); A.mtctr(5); A.mr(6,3); A.L('mc'); A.ldst(0,8,0,4,0); A.ldst(1,8,0,6,0); A.addi(4,4,1); A.addi(6,6,1); A.bc(16,0,'mc'); A.blr()
def build(srcs,blobs,out,root):
    N=fnids(root); ext={n:set() for l in LIBS.values() for n in l}; A=Asm(); runtime(A); mods=[]
    for i,c in enumerate(srcs):
        r=subprocess.run(CL+[c],capture_output=True,text=True,env=dict(os.environ)); assert r.returncode==0,r.stderr
        m=Mod(r.stdout,'m%d.'%i); mods.append(m); g=Gen(A,m,ext)
        for f in m.funcs: g.func(f)
    TB=0x10200; text0=len(A.w)
    for l,ns in LIBS.items():
        for n in ns: A.L('S:'+n); A.e(0x39800000); A.fix.append((len(A.w),'slot',n)); A.e(0x658c0000); A.e(0x818c0000); A.ldst(1,64,2,1,40); A.ldst(0,32,0,12,0); A.ldst(0,32,2,12,4); A.mtctr(0); A.e(0x4e800420)
    S={k[2:]:TB+4*v for k,v in A.lab.items() if k.startswith('F:')}; stubs={k[2:]:TB+4*v for k,v in A.lab.items() if k.startswith('S:')}; fn=dict(S)
    # ---- read-only data after the code
    ro=bytearray(); robase=TB+4*len(A.w); robase+=-robase%16
    def put(b,al):
        while (robase+len(ro))%al: ro.append(0)
        a=robase+len(ro); ro.extend(b); return a
    DB=None; pend=[]; dat=bytearray(); bss=[]
    for m in mods:
        for n,(t,v,al,isro) in m.globals.items():
            q=m.pre+n if n in m.local else n; assert q not in S,q
            zero=v[0]=='z' or v==('c',0)
            if zero and not isro: bss.append((q,size(t),al)); continue
            pend.append((q,t,v,al,isro,m))
    for n,b in blobs.items(): S[n]=put(b,16)
    for q,t,v,al,isro,m in pend:
        if isro: S[q]=put(bytes(size(t)),al)
    ro_items=[p for p in pend if p[4]]
    # import tables
    ids={}; 
    for l,ns in LIBS.items(): ids[l]=sorted(ns,key=lambda n:N[n])
    put(b'\0\0\0\0',4); names={l:put(l.encode()+b'\0',4) for l in LIBS}; ft={l:put(b''.join(struct.pack('>I',N[n]) for n in ids[l]),4) for l in LIBS}
    ent=put(b'\0'*8,4)+4; stub0=ent+4; assert stub0==robase+len(ro); sr=len(ro); ro.extend(bytes(0x2c*len(LIBS))); stub1=robase+len(ro); ro.extend(b'\0'*4)
    pp=put(struct.pack('>9I',0x24,0x13bcc5f6,0x00330000,0x00475001,1001,0x10000,0x100000,0,0)+b'\0'*4,8)
    px=put(struct.pack('>9I',0x40,0x1b434cec,4,0x00475001,ent,ent,stub0,stub1,0x01010000)+b'\0'*28,4)
    TE=robase+len(ro); DB=(TE+0xffff)&~0xffff
    if DB<0x80000: DB=0x80000
    # ---- data
    slot={}
    def dput(b,al):
        while len(dat)%al: dat.append(0)
        a=DB+len(dat); dat.extend(b); return a
    for l in LIBS:
        base=None
        for n in ids[l]: slot[n]=dput(struct.pack('>I',stubs[n]),4); base=base or slot[n]
        struct.pack_into('>IHHIIIIIIIII',ro,sr,0x2c000001,9,len(ids[l]),0,0,names[l],ft[l],base,0,0,0,0); sr+=0x2c
    for q,t,v,al,isro,m in pend:
        if not isro: S[q]=dput(bytes(size(t)),al)
    opd={}; TOC=DB+0x8000; S['TOC']=TOC
    entry=dput(struct.pack('>II',fn['_start'],TOC),8)
    def addr(sym,o=0):
        if sym in fn:                                                # address of a function = its descriptor
            assert o==0
            if sym not in opd: opd[sym]=dput(struct.pack('>II',fn[sym],TOC),8)
            return opd[sym]
        return S[sym]+o
    for w,k,x in A.fix:                                               # create descriptors before the bss is placed
        if k=='ga' and x[0] in fn: addr(x[0])
    def walk(t,v,m):
        if v[0]=='g': addr(m.pre+v[1] if v[1] in m.local else v[1],v[2])  if (m.pre+v[1] if v[1] in m.local else v[1]) in fn else None
        elif v[0]=='l': [walk(a,b,m) for a,b in v[1]]
    for q,t,v,al,isro,m in pend: walk(t,v,m)
    FS=len(dat); p=DB+FS
    for q,z,al in bss: p+=-p%max(al,16 if z>=64 else al); S[q]=p; p+=z
    BE=p+(-p%16)
    def emit(buf,o,t,v,m):
        if v[0]=='z': return
        if v[0]=='c': n=size(t); buf[o:o+n]=(v[1]&((1<<8*n)-1)).to_bytes(n,'big')
        elif v[0]=='g': buf[o:o+8]=addr(m.pre+v[1] if v[1] in m.local else v[1],v[2]).to_bytes(8,'big')
        elif v[0]=='b': assert len(v[1])==size(t); buf[o:o+len(v[1])]=v[1]
        else:
            for i,(a,b) in enumerate(v[1]): emit(buf,o+(i*size(t[2]) if t[0]=='a' else foff(t,i)),a,b,m)
    n0=len(dat)
    for q,t,v,al,isro,m in pend: emit(ro if isro else dat,S[q]-(robase if isro else DB),t,v,m)
    assert len(dat)==n0
    # ---- fixups
    for w,k,x in A.fix:
        if k=='ga': a=addr(*x); assert 0<a<1<<31; A.w[w]|=a>>16; A.w[w+1]|=a&0xffff
        elif k=='slot': a=slot[x]; hi=(a+0x8000)>>16; A.w[w]|=hi; A.w[w+1]|=a&0xffff
        else:
            d=4*(A.lab[x]-w)
            if k=='b': assert -1<<25<=d<1<<25; A.w[w]|=d&0x3fffffc
            else: assert -32768<=d<32768,(x,d); A.w[w]|=d&0xfffc
    code=b''.join(struct.pack('>I',w) for w in A.w); img=bytearray(TE-0x10000); img[TB-0x10000:TB-0x10000+len(code)]=code; img[robase-0x10000:]=ro
    dofs=DB-0x10000; phs=[(1,0x400005,0,0x10000,len(img),len(img),0x10000),(1,0x600006,dofs,DB,len(dat),BE-DB,0x10000),(1,4,dofs+len(dat),0,0,0,0x10000),(1,6,dofs+len(dat),0,0,0,0x10000),(1,0x6600006,dofs+len(dat),0,0,0,0x10000),
        (7,4,dofs+len(dat),DB+len(dat),0,4,4),(0x60000001,0,pp-0x10000,pp,0x28,0x28,8),(0x60000002,0,px-0x10000,px,0x40,0x40,4)]
    # sections, as signing tools expect them
    sn=b'\0.text\0.rodata\0.data\0.bss\0.shstrtab\0'; f=bytearray(dofs); f[:len(img)]=img; f+=dat; so=len(f); f+=sn; f+=b'\0'*(-len(f)%8); sh=len(f)
    def sec(nm,ty,fl,a,o,z,al): return struct.pack('>IIQQQQIIQQ',sn.index(nm+b'\0') if nm else 0,ty,fl,a,o,z,0,0,al,0)
    f+=sec(b'',0,0,0,0,0,0)+sec(b'.text',1,6,TB,TB-0x10000,len(code),4)+sec(b'.rodata',1,2,robase,robase-0x10000,len(ro),16)+sec(b'.data',1,3,DB,dofs,len(dat),16)+sec(b'.bss',8,3,DB+len(dat),dofs+len(dat),BE-DB-len(dat),16)+sec(b'.shstrtab',3,0,0,so,len(sn),1)
    f[:64]=b'\x7fELF\x02\x02\x01\x66'+bytes(8)+struct.pack('>HHIQQQIHHHHHH',2,21,1,entry,64,sh,0,64,56,8,64,6,5)
    for i,(t,fl,o,a,fz,mz,al) in enumerate(phs): f[64+56*i:120+56*i]=struct.pack('>IIQQQQQQ',t,fl,o,a,a,fz,mz,al)
    open(out,'wb').write(f)
    info=dict(S={k:v for k,v in S.items()},fn=fn,stubs=stubs,frames={g.pre+x.name if x.name in g.local else x.name:x.frame for g in mods for x in g.funcs},text=(TB,TB+len(code)),data=(DB,BE),toc=TOC,entry=entry,A=A)
    print('%s: %d bytes, code %d, data %#x-%#x'%(out,len(f),len(code),DB,BE)); return info
if __name__=='__main__':
    here=os.path.dirname(os.path.abspath(__file__)); os.chdir(here)
    RES=len(sys.argv)>1 and sys.argv[1]=='res'                  # 'res' = the 720p / 1080p only variant
    if RES: CL.append('-DRESONLY')
    build(['sfo.c','files.c','icon.c','app.c','ps3.c'],{'font_blob':open('font.bin','rb').read()},'EBOOT_res.elf' if RES else 'EBOOT.elf',here+'/../resigner_mac/src/ref/PSL1GHT-HEAD')
