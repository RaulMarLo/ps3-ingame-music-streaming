"""size pass over the finished PowerPC code of cc.py (only the AirPlay build uses it).
Works on instructions, not on C: every step keeps the values that somebody still reads. Analyses are fresh for every step.
  bits kept: need[r] = how many low bits of r are still read (0 = dead), wide[r] = how many low bits can be non-zero"""
import collections
class N:                                                   # one instruction (GA = address, 2 words or 1)
    __slots__=('w','k','x','lab')
    def __init__(s,w,k=None,x=None,lab=()): s.w=w; s.k=k; s.x=x; s.lab=list(lab)
    def key(s): return (s.w,s.k,s.x)
MR=lambda d,a:31<<26|a<<21|d<<16|a<<11|444<<1
f1=lambda w:w>>21&31; f2=lambda w:w>>16&31; f3=lambda w:w>>11&31; xo=lambda w:w>>1&1023
ARI={266,40,233,235,457,459,489,491,11,9,75,73}; LOG={28,444,316,27,539,24,536,794,792,60,124,476}; ONE={954,922,986,26,58,824,826,827}; LDX={87:8,279:16,23:32,21:64}; STX={215:8,407:16,151:32,149:64}
LD={34:8,40:16,32:32}; ST={38:8,44:16,36:32}
def fields(n):
    """[(shift, role)], role d = written, u = read, z = read unless register 0"""
    w=n.w; p=w>>26
    if n.k=='GA': return [(21,'d')]
    if p in(14,15): return [(21,'d'),(16,'z')]
    if p in(7,8): return [(21,'d'),(16,'u')]
    if p in(24,25,26,27): return [(21,'u'),(16,'d')]
    if p in(10,11): return [(16,'u')]
    if p==21: return [(21,'u'),(16,'d')]
    if p==30: assert w>>2&7 in(0,1); return [(21,'u'),(16,'d')]
    if p in LD: return [(21,'d'),(16,'z')]
    if p in ST: return [(21,'u'),(16,'z')]
    if p==58: assert w&3==0; return [(21,'d'),(16,'z')]
    if p==62: assert w&3 in(0,1); return [(21,'u'),(16,'z')]
    if p in(16,18): return []
    if p==19: assert w==0x4e800020; return []
    if p==31:
        x=xo(w)
        if w==0x7fe00008: return []
        assert not w&1,hex(w)
        if x in ARI: return [(21,'d'),(16,'u'),(11,'u')]
        if x==104: return [(21,'d'),(16,'u')]
        if x in LOG: return [(21,'u'),(16,'d'),(11,'u')]
        if x in ONE: return [(21,'u'),(16,'d')]
        if x in LDX: return [(21,'d'),(16,'z'),(11,'u')]
        if x in STX: return [(21,'u'),(16,'z'),(11,'u')]
        if x in(0,32): return [(16,'u'),(11,'u')]
        if x==339: return [(21,'d')]
        if x==467: return [(21,'u')]
    raise Exception('squeeze: unknown instruction %08x'%w)
def regs(n): 
    F=fields(n); w=n.w; return [w>>s&31 for s,r in F if r=='d'],[w>>s&31 for s,r in F if r=='u' or r=='z' and w>>s&31]
ismr=lambda n:n.w>>26==31 and xo(n.w)==444 and f1(n.w)==f3(n.w)
iscall=lambda n:n.w>>26==18 and n.w&1
isb=lambda n:n.w>>26==18 and not n.w&1
isbc=lambda n:n.w>>26==16
isend=lambda n:isb(n) or n.w in(0x4e800020,0x7fe00008)
VOL=[0]+list(range(3,13)); simm=lambda w:(w&0xffff)-(w&0x8000)*2
def pure(n):
    p=n.w>>26
    return n.k=='GA' or p in(14,15,7,8,24,25,26,27,21,30) or p==31 and (xo(n.w) in ARI|LOG|ONE or xo(n.w)==104)
class Fn:
    def __init__(s,name,ins): s.name=name; s.i=ins
    def blocks(s):
        """split at labels and after branches: [(start, end)], successors"""
        I=s.i; st=[0]
        for k,n in enumerate(I):
            if k and (n.lab or isend(I[k-1]) or isbc(I[k-1])) : st.append(k)
        B=list(zip(st,st[1:]+[len(I)])); at={l:b for b,(a,_) in enumerate(B) for l in I[a].lab}; Q=[]
        for b,(a,e) in enumerate(B):
            n=I[e-1]; q=[]
            if isb(n) or isbc(n): q.append(at.get(n.x,-1))               # -1 = out of the function
            if not isend(n): q.append(b+1)
            Q.append(q)
        assert not isinstance(I[-1],int) and isend(I[-1]),s.name
        return B,Q
    def back(s,n,D):
        """need before n from need after n (D changed in place)"""
        w=n.w; p=w>>26
        if iscall(n):
            for r in VOL: D[r]=0
            for r in range(3,3+s.args(n.x)): D[r]=64
            D[1]=D[2]=64; return
        if w==0x4e800020:
            for r in range(32): D[r]=64 if r in(1,2,3) or r>13 else 0
            return
        if w==0x7fe00008: D[:]=[0]*32; return
        F=fields(n); d=[w>>a&31 for a,r in F if r=='d']; q=D[d[0]] if d else 64
        if d: D[d[0]]=0
        def u(r,b): D[r]=max(D[r],min(64,b))
        if n.k=='GA' or p in(16,18): return
        if n.k=='TOC': D[2]=64
        x=xo(w) if p==31 else None
        if d and not q and pure(n): return                             # dead: reads nothing (it will be removed)
        if p in(14,7,8) or p==15:
            if f2(w) or p in(7,8): u(f2(w),q)
        elif p in(24,25,26,27): u(f1(w),q)
        elif p in(10,11): u(f2(w),64 if w>>21&1 else 32)
        elif p==21: u(f1(w),32)
        elif p==30:
            sh=w>>11&31|(w>>1&1)<<5; m=w>>6&31|(w>>5&1)<<5
            if w>>2&7==0: u(f1(w),min(q,64-m) if sh==0 else min(64,min(q,64-m)+64-sh) if m>=64-sh else 64)
            else: u(f1(w),max(q-sh,1) if m==63-sh else 64)
        elif p in LD or p==58: f2(w) and u(f2(w),64)
        elif p in ST or p==62: u(f1(w),64 if p==62 else ST[p]); f2(w) and u(f2(w),64)
        elif p==31:
            if x in(266,40,233): u(f2(w),q); u(f3(w),q)
            elif x==104: u(f2(w),q)
            elif x in(235,459,491,11,75): u(f2(w),32); u(f3(w),32)
            elif x in(28,444,316,60,124,476): u(f1(w),q); u(f3(w),q)
            elif x in(27,24): u(f1(w),q if x==27 else 32); u(f3(w),7)
            elif x in(539,794): u(f1(w),64); u(f3(w),7)
            elif x in(536,792): u(f1(w),32); u(f3(w),7)
            elif x in(954,922,986): u(f1(w),min(q,{954:8,922:16,986:32}[x]))
            elif x in(26,824): u(f1(w),32)
            elif x in STX: u(f1(w),STX[x]); f2(w) and u(f2(w),64); u(f3(w),64)
            elif x in LDX: f2(w) and u(f2(w),64); u(f3(w),64)
            elif x in(0,32): b=64 if w>>21&1 else 32; u(f2(w),b); u(f3(w),b)
            else:
                for a,r in F:
                    if r!='d': u(w>>a&31,64)
    def leave(s,l):
        """jump to the shared restore code: r_a.. are loaded again there"""
        assert l.startswith('F:_rs'),l; a=int(l[5:]); return [64 if r in(1,2,3) or 13<r<a else 0 for r in range(32)]
    def need(s):
        """list: need after every instruction"""
        B,Q=s.blocks(); IN=[[0]*32 for _ in B]; OUT=[None]*len(s.i); ch=True
        while ch:
            ch=False
            for b in range(len(B)-1,-1,-1):
                D=[0]*32
                for q in Q[b]: E=IN[q] if q>=0 else s.leave(s.i[B[b][1]-1].x); D=[max(x,y) for x,y in zip(D,E)]
                for k in range(B[b][1]-1,B[b][0]-1,-1): OUT[k]=D[:]; s.back(s.i[k],D)
                if D!=IN[b]: IN[b]=D; ch=True
        return OUT
    def fwd(s,n,W):
        """W[r] = (bits that can be set, value is a sign-extended 32-bit number)"""
        w=n.w; p=w>>26
        if iscall(n):
            for r in VOL: W[r]=(64,False)
            return
        F=fields(n); d=[w>>a&31 for a,r in F if r=='d']
        if not d: return
        d=d[0]; g=lambda r:W[r][0]; x=xo(w) if p==31 else None; v=64; sx=False
        if n.k in('GA','TOC','HA','REL') and p in(14,15): v=31
        elif p in(14,15):
            i=simm(w)<<(16 if p==15 else 0)
            if not f2(w): v=i.bit_length() if i>=0 else 64; sx=True
            elif i>=0: v=max(g(f2(w)),i.bit_length())+1
        elif p==7 and simm(w)>=0: v=g(f2(w))+simm(w).bit_length()
        elif p in(24,26): v=max(g(f1(w)),(w&0xffff).bit_length())
        elif p in(25,27): v=max(g(f1(w)),((w&0xffff)<<16).bit_length())
        elif p==21 and w>>6&31<=(w>>1&31): v=32-(w>>6&31)
        elif p==30:
            sh=w>>11&31|(w>>1&1)<<5; m=w>>6&31|(w>>5&1)<<5
            if w>>2&7==0: v=min(g(f1(w)),64-m) if sh==0 else min(64-m,max(0,g(f1(w))-(64-sh))) if m>=64-sh else 64-m
            elif m==63-sh: v=g(f1(w))+sh
        elif p in LD: v=LD[p]
        elif p==31:
            if x==266: v=max(g(f2(w)),g(f3(w)))+1
            elif x==233: v=g(f2(w))+g(f3(w))
            elif x==457: v=g(f2(w))
            elif x==28: v=min(g(f1(w)),g(f3(w)))
            elif x in(444,316):
                v=max(g(f1(w)),g(f3(w)))
                if f1(w)==f3(w): sx=W[f1(w)][1] if x==444 else False
            elif x in(539,60): v=g(f1(w))
            elif x in(954,922,986): b={954:8,922:16,986:32}[x]; v=g(f1(w)) if g(f1(w))<b else 64; sx=True
            elif x==824: v=g(f1(w)) if g(f1(w))<32 else 64; sx=True
            elif x in(26,58): v=7
            elif x in LDX: v=LDX[x]
        v=min(v,64); W[d]=(v,sx or v<32)
    def wide(s):
        B,Q=s.blocks(); TOP=[(64,False)]*32; IN=[None]*len(B); IN[0]=TOP[:]; OUT=[None]*len(s.i); todo=[0]
        while todo:
            b=todo.pop(); W=IN[b][:]
            for k in range(*B[b]): OUT[k]=W[:]; s.fwd(s.i[k],W)
            for q in Q[b]:
                if q<0: continue
                J=W[:] if IN[q] is None else [(max(a[0],c[0]),a[1] and c[1]) for a,c in zip(IN[q],W)]
                if IN[q] is None or J!=IN[q]:
                    # widening: a counter that grows by a bit every round goes straight to 64
                    if IN[q] is not None: J=[a if a==c else (64 if c[0]<a[0] and a[0]>32 else a[0],a[1]) for a,c in zip(J,IN[q])]
                    IN[q]=J; todo.append(q)
        return OUT                                                     # None = never reached
    # ---- steps; each returns True when it changed something
    def flow(s):
        I=s.i; ch=False
        # drop what follows an unconditional end until the next label
        O=[]; dead=False
        for n in I:
            if n.lab: dead=False
            if not dead: O.append(n)
            if isend(n): dead=True
        ch|=len(O)!=len(I); I=O; at={l:k for k,n in enumerate(I) for l in n.lab}
        def final(l,c=0):
            k=at.get(l)
            if k is None or c>20 or not isb(I[k]) or I[k].x==l or I[k].x not in at: return l
            return final(I[k].x,c+1)
        for n in I:
            if (isb(n) or isbc(n)) and n.x in at:
                t=final(n.x)
                if at[t]!=at[n.x]: n.x=t; ch=True
        O=[]; k=0
        while k<len(I):
            n=I[k]
            if isb(n) and n.x in at and at[n.x]==k+1:                  # jump to the next instruction
                I[k+1].lab+=n.lab; ch=True; k+=1; continue
            if isbc(n) and n.x in at and at[n.x]==k+1: I[k+1].lab+=n.lab; ch=True; k+=1; continue
            if isbc(n) and k+2<len(I) and isb(I[k+1]) and not I[k+1].lab and at.get(n.x)==k+2 and I[k+1].x in at:   # branch around a jump
                n.w^=8<<21; n.x=I[k+1].x; O.append(n); ch=True; k+=2; continue
            O.append(n); k+=1
        used={n.x for n in O if n.w>>26 in(16,18)}
        for n in O:
            q=[l for l in n.lab if l in used or l.startswith('F:')]
            if len(q)!=len(n.lab): n.lab=q; ch=True
        s.i=O; return ch
    def drop(s,kill):
        """remove instructions; labels move on"""
        O=[]; L=[]
        for k,n in enumerate(s.i):
            if k in kill: L+=n.lab
            else: n.lab=L+n.lab; L=[]; O.append(n)
        assert not L; s.i=O
    def dead(s):
        A=s.need(); K={k for k,n in enumerate(s.i) if (pure(n) and not A[k][regs(n)[0][0]]) or ismr(n) and f1(n.w)==f2(n.w)}
        if K: s.drop(K)
        return bool(K)
    def masks(s):
        ch=False; W=s.wide()
        for k,n in enumerate(s.i):                                     # compare with 32 bits where 64 are not needed
            if W[k] is None or n.k: continue
            w=n.w; p=w>>26; w0=W[k]
            if p==10 and w>>21&1 and w0[f2(w)][0]<=32: n.w^=1<<21; ch=True
            elif p==11 and w>>21&1 and w0[f2(w)][1]: n.w^=1<<21; ch=True
            elif p==31 and xo(w)==32 and w>>21&1 and max(w0[f2(w)][0],w0[f3(w)][0])<=32: n.w^=1<<21; ch=True
            elif p==31 and xo(w)==0 and w>>21&1 and w0[f2(w)][1] and w0[f3(w)][1]: n.w^=1<<21; ch=True
            elif p==30 and w>>2&7==0 and not w>>11&31 and not w>>1&1 and w0[f1(w)][0]<=64-(w>>6&31|(w>>5&1)<<5): n.w=MR(f2(w),f1(w)); ch=True
            elif p==31 and xo(w) in(954,922,986) and w0[f1(w)][0]<{954:8,922:16,986:32}[xo(w)]: n.w=MR(f2(w),f1(w)); ch=True
        for only in(0,1):                                              # one kind after the other: removing a mask changes the bits above it
            A=s.need()
            for k,n in enumerate(s.i):
                w=n.w; p=w>>26
                if n.k: continue
                if p==30 and w>>2&7==0 and not w>>11&31 and not w>>1&1 and A[k][f2(w)]<=64-(w>>6&31|(w>>5&1)<<5) and not only: n.w=MR(f2(w),f1(w)); ch=True
                elif only and p==31 and xo(w) in(954,922,986) and A[k][f2(w)]<={954:8,922:16,986:32}[xo(w)]: n.w=MR(f2(w),f1(w)); ch=True
        return ch
    def copies(s):
        """use the original instead of the copy (inside a block)"""
        ch=False; B,_=s.blocks()
        for a,e in B:
            C={}
            for k in range(a,e):
                n=s.i[k]
                if iscall(n): C={d:o for d,o in C.items() if d>13 and o>13}; continue
                for sh,r in fields(n):
                    q=n.w>>sh&31
                    if r in'uz' and q in C and not(r=='z' and not q) and C[q]:
                        if ismr(n): n.w=MR(f2(n.w),C[q]); ch=True; break
                        n.w=n.w&~(31<<sh)|C[q]<<sh; ch=True
                for d in regs(n)[0]: C={x:o for x,o in C.items() if x!=d and o!=d}
                if ismr(n) and f1(n.w)!=f2(n.w): C[f2(n.w)]=f1(n.w)
        return ch
    def coalesce(s):
        """calculate straight into the register the value is copied to"""
        B,_=s.blocks(); A=s.need(); ch=False
        for a,e in B:
            for k in range(a,e):
                n=s.i[k]
                if not ismr(n): continue
                T,D=f1(n.w),f2(n.w)
                if T==D or A[k][T] or 1 in(T,D) or 2 in(T,D) or not D: continue
                j=k-1; U=[]
                while j>=a:
                    m=s.i[j]
                    if iscall(m) and (T in VOL or D in VOL): j=-1; break
                    if iscall(m): j-=1; continue
                    d,u=regs(m)
                    if T in d:
                        if any(x=='d' and r!='d' for x,r in()) : j=-1
                        break
                    if D in d or D in u: j=-1; break
                    if T in u: U.append(j)
                    j-=1
                if j<a: continue
                m=s.i[j]
                for sh,r in fields(m):
                    if r=='d': m.w=m.w&~(31<<sh)|D<<sh
                for i in U:
                    m=s.i[i]
                    for sh,r in fields(m):
                        if r in'uz' and m.w>>sh&31==T and not(r=='z' and not T): m.w=m.w&~(31<<sh)|D<<sh
                n.w=MR(D,D); ch=True                             # A stays valid: it only becomes too careful
        return ch
    def addr(s,isdata):
        """addresses: data segment = one instruction from r2; straight into the load / store when the register is not needed afterwards"""
        ch=False
        for n in s.i:
            if n.k=='GA' and isdata(n.x[0]): n.w=14<<26|f1(n.w)<<21|2<<16; n.k='TOC'; ch=True
        A=s.need(); B,_=s.blocks(); K=set()
        for a,e in B:
            G={}
            for k in range(a,e):
                n=s.i[k]; w=n.w; p=w>>26
                if iscall(n): G={r:g for r,g in G.items() if r>13}; continue
                if n.k is None and (p in LD or p in ST or p in(58,62)) and f2(w) in G and not(p==62 and w&3):
                    g,j=G[f2(w)]; m=s.i[j]; o=(w&0xfffc if p in(58,62) else w&0xffff); o-=(o&0x8000)*2; r=f2(w); gone=A[k][r]==0 or p not in ST and p!=62 and f1(w)==r
                    if p in ST or p==62: gone=gone and f1(w)!=r
                    once=not any(r in regs(s.i[i])[1] for i in range(j+1,k))
                    if g=='TOC' and (gone and once or True) and -0x100<=o: n.w=w&~(31<<16|(0xfffc if p in(58,62) else 0xffff))|2<<16; n.k='TOC'; n.x=(m.x[0],m.x[1]+o); ch=True
                    elif g=='GA' and gone and once and p!=62: s.i[j]=N(15<<26|r<<21,'HA',(m.x[0],m.x[1]+o),m.lab); n.w=w&~0xffff; n.k='LO'; n.x=(m.x[0],m.x[1]+o); ch=True
                for d in regs(n)[0]: G.pop(d,None)
                if n.k=='GA' or n.k=='TOC' and p==14: G[f1(n.w)]=(n.k,k)
        # the same address again
        B,_=s.blocks()
        for a,e in B:
            H={}
            for k in range(a,e):
                n=s.i[k]
                if iscall(n): H={g:r for g,r in H.items() if r>13}; continue
                g=(n.k,n.x) if n.k=='GA' or n.k=='TOC' and n.w>>26==14 else None
                if g in H and g: n.w=MR(f1(n.w),H[g]); n.k=n.x=None; ch=True; g=None
                for d in regs(n)[0]: H={q:r for q,r in H.items() if r!=d}
                if g: H[g]=f1(n.w)
        return ch
    def consts(s):
        """a register that already holds the constant is not loaded again; a comparison that was just made is not repeated"""
        B,Q=s.blocks(); IN=[None]*len(B); IN[0]={}; todo=[0]
        isk=lambda n:(n.k in(None,'GA') and n.w>>26 in(14,15) and (n.k or not f2(n.w))) or n.k=='TOC' and n.w>>26==14
        def step(n,C):
            w=n.w
            if iscall(n):
                for r in VOL: C.pop(r,None)
                C.pop('cr',None); return
            k=(n.w&~(31<<21),n.k,n.x) if isk(n) else None
            for d in regs(n)[0]:
                C.pop(d,None)
                if 'cr' in C and d in C['cr'][1]: del C['cr']
            if k: C[f1(w)]=k
            if w>>26 in(10,11) or w>>26==31 and xo(w) in(0,32): C['cr']=(w,tuple(regs(n)[1]))
        while todo:
            b=todo.pop(); C=dict(IN[b])
            for k in range(*B[b]): step(s.i[k],C)
            for q in Q[b]:
                if q<0: continue
                J=dict(C) if IN[q] is None else {r:v for r,v in IN[q].items() if C.get(r)==v}
                if J!=IN[q]: IN[q]=J; todo.append(q)
        K=set()
        for b,(a,e) in enumerate(B):
            if IN[b] is None: continue
            C=dict(IN[b])
            for k in range(a,e):
                n=s.i[k]
                if isk(n) and C.get(f1(n.w))==(n.w&~(31<<21),n.k,n.x): K.add(k); continue
                if (n.w>>26 in(10,11) or n.w>>26==31 and xo(n.w) in(0,32)) and C.get('cr',(0,))[0]==n.w: K.add(k); continue
                step(n,C)
        if K: s.drop(K)
        return bool(K)
    def merge(s):
        """equal ends of blocks that go to the same place: keep one"""
        I=s.i; at={l:k for k,n in enumerate(I) for l in n.lab}; E=collections.defaultdict(list)
        for k,n in enumerate(I):
            if n.w==0x4e800020: E['ret'].append(k)
            elif isb(n): E[n.x].append(k)
        for l,q in list(E.items()):
            if l in at and at[l] and not isend(I[at[l]-1]) and not isbc(I[at[l]-1]): q.append(at[l])   # falls through into l (position of l itself)
        best=None
        for l,q in E.items():
            for x in range(len(q)):
                for y in range(x):
                    i,j=q[x],q[y]; c=0
                    # i, j = first instruction not compared (the jump, or the label itself)
                    if l=='ret': i+=1; j+=1
                    while i-1>=0 and j-1>=0 and i-1!=j and j-1!=i and I[i-1].key()==I[j-1].key() and not isbc(I[i-1]) and not(isb(I[i-1])) and (l=='ret' and c==0 or not isend(I[i-1])) and abs(q[x]-q[y])>c+1:
                        i-=1; j-=1; c+=1
                        if I[i].lab and I[j].lab: pass
                    if l=='ret': c-=1
                    if c>=(2 if l=='ret' else 1) and (best is None or c>best[0]): best=(c,l,q[x],q[y],i,j)
        if not best: return False
        c,l,ex,ey,i,j=best
        # keep the copy at j; the copy at i becomes a jump. The one that falls through must be the one that is kept
        if l in at and ex==at[l]: ex,ey,i,j=ey,ex,j,i
        new='.sq%d'%Fn.cnt; Fn.cnt+=1; I[j].lab.append(new); end=ex if (l=='ret' or isb(I[ex])) else ex-1
        lab=[x for k in range(i,end+1) for x in I[k].lab]
        if any(I[k].lab for k in range(i+1,end+1)):                   # somebody jumps into the middle: send them to the same place in the kept copy
            for d in range(0,end-i+1):
                if I[i+d].lab:
                    if j+d<len(I): I[j+d].lab+=I[i+d].lab
            lab=[]
            jmp=N(18<<26,'b',new)
        else: jmp=N(18<<26,'b',new,lab)
        s.i=I[:i]+[jmp]+I[end+1:]; return True
    cnt=0
def prologue(f,hot):
    """shared save / restore of r14.. (the registers move to the top of the frame, stored before the frame is made)"""
    I=f.i
    if len(I)<6 or I[0].w!=0x7c0802a6 or I[1].w!=(62<<26|1<<16|16) or I[2].w>>16!=0xf821: return None
    F=0x10000-(I[2].w&0xfffc); k=3; R=[]
    while I[k].w>>26==62 and f2(I[k].w)==1 and f1(I[k].w)>13 and not I[k].lab and I[k].k is None and (not R or f1(I[k].w)>R[-1][0]) and (not R or (I[k].w&0xfffc)==R[-1][1]+8): R.append((f1(I[k].w),I[k].w&0xfffc)); k+=1
    if not R: return None
    a=R[0][0]
    if [r for r,_ in R]!=list(range(a,32)) or len(R)<2: return None
    ep=[58<<26|r<<21|1<<16|o for r,o in R]+[14<<26|1<<21|1<<16|F,58<<26|1<<16|16,0x7c0803a6,0x4e800020]; O=[N(0x7c0802a6,None,None,I[0].lab),N(18<<26|1,'b','F:_sv%d'%a),N(I[2].w)]; j=k; c=0
    while j<len(I):
        if [n.w for n in I[j:j+len(ep)]]==ep and all(not n.lab for n in I[j+1:j+len(ep)]): O+=[N(14<<26|1<<21|1<<16|F,None,None,I[j].lab),N(18<<26,'b','F:_rs%d'%a)]; j+=len(ep); c+=1
        else: O.append(I[j]); j+=1
    if any(n.w==0x4e800020 for n in O): return None
    f.i=O; return a
def helpers(A,used):
    for kind in('sv','rs'):
        if not used: return
        for r in range(min(used),32):
            A.L('F:_%s%d'%(kind,r))
            if kind=='sv': A.ldst(1,64,r,1,-8*(32-r))
            else: A.ldst(0,64,r,1,-8*(32-r))
        if kind=='sv': A.ldst(1,64,0,1,16); A.blr()
        else: A.ldst(0,64,0,1,16); A.mtlr(0); A.blr()
def strings(fns,out,own,least=5):
    """constant address as a parameter: one instruction (distance from .ro) and an entry that adds the base"""
    C=collections.defaultdict(list)
    for f in fns:
        for i,n in enumerate(f.i):
            if n.k!='GA' or not 3<=f1(n.w)<=10: continue
            d=f1(n.w)
            for m in f.i[i+1:]:
                if m.lab or isend(m) or isbc(m) or not iscall(m) and (d in regs(m)[0] or d in regs(m)[1]): break
                if iscall(m):
                    if m.x in own and d<3+Fn.args(m.x): C[m.x,d].append((n,m))
                    break
    c=0; done=set()
    for (l,d),q in sorted(C.items(),key=lambda t:(-len(t[1]),t[0])):
        q=[(n,m) for n,m in q if id(m) not in done]
        if len(q)<least: continue
        name='F:_s%d'%c; c+=1; out.append(Fn(name,[N(15<<26|12<<21,'GA',('.ro',0),[name]),N(31<<26|d<<21|d<<16|12<<11|266<<1),N(18<<26,'b',l)]))
        for n,m in q: n.w=14<<26|d<<21; n.k='REL'; m.x=name; done.add(id(m))
    return c
def outline(fns,out):
    """sequences that occur several times in rarely used code: one copy, called. Every function here has saved LR"""
    cnt=0
    while 1:
        T=[]                                                           # (function, start, keys) of straight pieces
        ids={}
        for f in fns:
            k=0; I=f.i; p=getattr(f,'body',0)
            run=[]
            def flush():
                if len(run)>1: T.append((f,run[:]))
                run.clear()
            for k,n in enumerate(I):
                if k<p: continue
                w=n.w
                if n.lab: flush()
                bad=isb(n) or isbc(n) or w in(0x4e800020,0x7fe00008) or w>>26==31 and xo(w) in(339,467) or w>>26==62 and w&1 or f2(w)==1 and w>>26==14 and f1(w)==1
                if bad: flush(); continue
                run.append(k)
                if iscall(n): flush()
            flush()
        C=collections.defaultdict(list)
        for f,run in T:
            K=[ids.setdefault(f.i[k].key(),len(ids)) for k in run]; Z=[2 if f.i[k].k=='GA' else 1 for k in run]
            for i in range(len(run)):
                z=0
                for e in range(i,min(len(run),i+20)):
                    z+=Z[e]
                    if z>1: C[tuple(K[i:e+1])].append((f,run[i],e-i+1,z,iscall(f.i[run[e]])))
        best=[]
        for key,q in C.items():
            if len(q)<2: continue
            z,call=q[0][3],q[0][4]; g=(z-1)*len(q)-(z if call else z+1)
            if g>0: best.append((g,len(q),key,q))
        if not best: return cnt
        best.sort(key=lambda b:(-b[0],b[1],b[2])); taken=set(); todo=collections.defaultdict(list); did=0; lim=best[0][0]*.5
        for g,_,key,q in best+[(0,0,None,None)]+best:
            if key is None:
                if did: break
                lim=0; continue                                    # the best ones overlapped with themselves: take anything that helps
            q=[o for o in q if not any((id(o[0]),k) in taken for k in range(o[1],o[1]+o[2]))]
            S=[]; last={}
            for o in q:                                                # no overlaps with itself
                if last.get(id(o[0]),-1)<=o[1]: S.append(o); last[id(o[0])]=o[1]+o[2]
            if len(S)<2: continue
            z,call=S[0][3],S[0][4]; g2=(z-1)*len(S)-(z if call else z+1)
            if g2<=0 or g2<lim: continue
            f,a,l=S[0][:3]; body=[N(n.w,n.k,n.x) for n in f.i[a:a+l]]; name='F:_o%d'%cnt; cnt+=1; did+=1
            if call: body[-1].w&=~1
            else: body.append(N(0x4e800020))
            body[0].lab=[name]; out.append(Fn(name,body))
            for o in S:
                todo[id(o[0])].append((o[0],o[1],o[2],name))
                for k in range(o[1],o[1]+o[2]): taken.add((id(o[0]),k))
        if not did: return cnt
        for q in todo.values():
            f=q[0][0]
            for _,a,l,name in sorted(q,key=lambda t:-t[1]): f.i[a:a+l]=[N(18<<26|1,'b',name,f.i[a].lab)]
def run(A,start,isdata,nargs,cold,hot):
    """A.w from word 'start' on = functions of cc.py. nargs(label) = number of parameters, cold(name) = may be made slower"""
    end=len(A.w); fx={w:(k,x) for w,k,x in A.fix if w>=start}; lab=collections.defaultdict(list)
    for l,p in A.lab.items():
        if p>=start: lab[p].append(l)
    I=[]; k=start; fns=[]
    while k<end:
        if any(l.startswith('F:') for l in lab[k]): fns.append(Fn([l for l in lab[k] if l.startswith('F:')][0][2:],[]))
        kind,x=fx.get(k,(None,None))
        if kind=='ga': fns[-1].i.append(N(A.w[k],'GA',x,lab[k])); assert not lab[k+1]; k+=2; continue
        fns[-1].i.append(N(A.w[k],kind,x,lab[k])); k+=1
    assert not lab[end]; Fn.args=staticmethod(nargs)
    del A.w[start:]; A.fix=[q for q in A.fix if q[0]<start]; A.lab={l:p for l,p in A.lab.items() if p<start}
    size=lambda:sum((2 if n.k=='GA' else 1) for f in fns for n in f.i)*4; t0=size(); saved=set()
    for f in fns:
        a=None if hot(f.name) else prologue(f,0); a and saved.add(a)
        for r in range(40):
            c=False
            while f.flow(): c=True
            for st in(f.masks,f.copies,f.dead,f.coalesce,f.dead,lambda:f.addr(isdata),f.dead,f.consts): c|=bool(st())
            if not c: break
        while not hot(f.name) and f.merge():
            while f.flow(): pass
    t1=size(); extra=[]; C=[f for f in fns if cold(f.name)]; strings(C,extra,{'F:'+f.name for f in fns})
    for f in C: f.body=3 if f.i[0].w==0x7c0802a6 else 0; assert f.body,f.name
    n=outline(C,extra); helpers(A,saved)
    for f in fns+extra:
        for q in f.i:
            for l in q.lab: A.L(l)
            if q.k=='GA': A.fix.append((len(A.w),'ga',q.x)); A.e(q.w); d=f1(q.w); A.e(14<<26|d<<21|d<<16); continue
            if q.k: A.fix.append((len(A.w),{'TOC':'toc','HA':'ha','LO':'lo','REL':'rel'}.get(q.k,q.k),q.x))
            A.e(q.w)
    print('   squeeze: %d -> %d -> %d bytes, %d shared pieces'%(t0,t1,4*(len(A.w)-start),n))
