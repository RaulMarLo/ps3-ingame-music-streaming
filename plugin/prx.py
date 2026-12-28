#!/usr/bin/env python3
"""C -> PS3 VSH plugin (PRX) without a PowerPC compiler: code generator from ../sfoedit/cc.py, own PRX link step.
Only relocation types / import and export shapes seen in plugins that run on the user's console (1, 4, 6)."""
import sys,os,struct,re,subprocess
H=os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0,H+'/../sfoedit'); import cc
from cc import Asm,Gen,Mod,size,foff,CL
LIBS={'_cellAudio':(9,{'aPortOpen':0xCD7BC431,'aPortStart':0x89BE28F2,'aPortStop':0x5B1E2C73,'aPortClose':0x4129FE2D,'aGetPortConfig':0x74A66AF0,'aPortOpenB':0xB8C3BB95,'aPortOpenC':0x95E90F95}),
 'sys_net':(9,{'nSocket':0x9C056962,'nBind':0xB0A59804,'nConnect':0x64F66D35,'nListen':0x28E208BB,'nAccept':0xC94F6939,'nSockName':0x13EFE7F5,'nSetOpt':0x88F03575,'nGetOpt':0x5A045BD1,'nRecv':0xFBA04F37,'nRecvFrom':0x1F953B9F,'nSend':0xDC751B40,'nSendTo':0x9647570B,'nPoll':0x051EE3EE,'nClose':0x6DB6E8CD}),
 'sys_fs':(9,{'fsOpen':0x718BF5F8,'fsClose':0x2CB51F0D,'fsWrite':0xECDCF2AB}),
 'sysPrxForUser':(9,{'thCreate':0x24A1EA07,'thExit':0xAFF080A4}),
 'vsh':(9,{'vshContainer':0xE7C34044}),
 'vshmain':(9,{'vshMode':0xEB757101,'vshSendEvent':0x23DC28E8,'vshBgmPlaying':0x1524F9DC,'vshBgmDisabled':0x02517B76}),
 'netctl_main':(1,{'netInfo':0x9A528B81}),
 'vshtask':(9,{'vshNotify':0xA02D46E7})}
class PAsm(Asm):
    def ga(s,d,sym,o=0): assert d!=0; s.fix.append((len(s.w),'ga',(sym,o))); s.e(15<<26|d<<21); s.e(14<<26|d<<21|d<<16)      # lis / addi (HA, LO)
def runtime(A):
    def sc(n): A.li(11,n); A.e(0x44000002)
    for name,f,stop in(('_mstart','plugin_start',0),('_mstop','plugin_stop',1)):
        A.L('F:'+name); A.mflr(0); A.ldst(1,64,0,1,16); A.e(0xf821ff81); A.b('F:'+f,1); A.ldst(1,64,3,1,0x70); A.ldst(0,64,4,1,0x90)
        # Cobra's loader thread: no TLS (r13 = 0) or a poisoned / empty / misaligned return address -> end by system call
        A.D(11,7<<2|1,13,0); A.bc(12,30,name+'x'); A.U(10,7<<2|1,4,0); A.bc(12,30,name+'x')
        A.clrldi(5,4,62); A.U(10,7<<2,5,0); A.bc(4,30,name+'x'); A.li(5,0xBADADD00); A.cmp(0,5,4); A.clrldi(6,4,32); A.X(32,7<<2,6,5,0) if 0 else A.e(31<<26|(7<<2|1)<<21|6<<16|5<<11|32<<1); A.bc(12,30,name+'x')
        A.mtlr(4); A.addi(1,1,0x80); A.blr(); A.L(name+'x')
        if stop:                                                       # "stop finished" report, as webMAN / PSL1GHT send it
            A.ga(3,'stop_rep'); sc(461); A.sx(3,3,32); A.ga(5,'stop_rep'); A.li(0,0x28); A.ldst(1,64,0,5,0); A.li(0,2); A.ldst(1,64,0,5,8); A.li(0,0); A.ldst(1,64,0,5,16)
            A.ldst(0,64,0,1,0x70); A.ldst(1,64,0,5,24); A.li(0,0); A.ldst(1,64,0,5,32); A.li(4,0); sc(482)
        A.ldst(0,64,3,1,0x70); sc(41); A.L(name+'s'); A.b(name+'s')
    A.L('F:lv2'); A.mflr(0); A.ldst(1,64,0,1,16); A.mr(11,3)
    for r in(3,4,5,6): A.mr(r,r+1)
    A.li(7,0); A.li(8,0); A.li(9,0); A.li(10,0); A.e(0x44000002); A.ldst(0,64,0,1,16); A.mtlr(0); A.blr()
    A.L('F:timebase'); A.L('tbl'); A.e(0x7c6c42a6); A.clrldi(4,3,32); A.U(10,7<<2|1,4,0); A.bc(12,30,'tbl'); A.blr()
    A.L('F:hw_sync'); A.e(0x7c0004ac); A.blr()
    A.L('F:memset'); A.U(10,1,5,0); A.e(0x4d820020); A.mtctr(5); A.mr(6,3); A.L('ms'); A.ldst(1,8,4,6,0); A.addi(6,6,1); A.bc(16,0,'ms'); A.blr()
    A.L('F:memcpy'); A.U(10,1,5,0); A.e(0x4d820020); A.mtctr(5); A.mr(6,3); A.L('mc'); A.ldst(0,8,0,4,0); A.ldst(1,8,0,6,0); A.addi(4,4,1); A.addi(6,6,1); A.bc(16,0,'mc'); A.blr()
def vector(A):
    """two hand-written vector loops: vmix (one block of 256 frames, ring -> audio port) and vrs (one output frame, 16 taps)"""
    vx=lambda x,d,a,b:A.e(4<<26|d<<21|a<<16|b<<11|x); va=lambda x,d,a,b,c:A.e(4<<26|d<<21|a<<16|b<<11|c<<6|x); lvx=lambda d,a,b:A.X(103,d,a,b); stvx=lambda d,a,b:A.X(231,d,a,b)
    def allv(): A.li(0,-1); A.e(0x7c0043a6)                               # VRSAVE: all vector registers in use
    # fetch both blocks (1 KB ring, 2 KB port) at the same time instead of waiting for one line after the other; hints only, never a fault
    A.L('F:vmix'); A.li(7,8); A.mtctr(7); A.mr(9,4); A.mr(10,3); A.li(6,128); A.L('vp'); A.X(278,0,0,9); A.X(246,0,0,10); A.X(246,0,6,10); A.addi(9,9,128); A.addi(10,10,256); A.bc(16,0,'vp')
    allv(); A.li(6,16); A.li(7,64); A.mtctr(7)             # r3 out, r4 in, r5 = 4 gains, 4 steps
    lvx(0,0,5); lvx(1,6,5); vx(842,0,16,0); vx(842,1,22,1); vx(1220,13,13,13); A.L('vm')
    lvx(2,0,4); A.addi(4,4,16); vx(590,3,0,2); vx(718,4,0,2); vx(842,3,15,3); vx(842,4,15,4); va(46,3,3,13,0); va(46,4,4,13,0); stvx(3,0,3); stvx(4,6,3); A.addi(3,3,32); vx(10,0,0,1); A.bc(16,0,'vm'); A.blr()
    A.L('F:vrs'); allv(); vx(1220,0,0,0); vx(1220,2,2,2); vx(1220,3,3,3); A.X(6,15,0,4); lvx(1,0,4)      # r3 out word, r4 first input frame, r5 = 16 coefficients (32 bytes, aligned)
    for i in range(4):
        A.li(6,16*(i+1) if i<3 else 63); lvx(4,6,4); va(43,5,1,4,15); (i&1) or (A.li(7,8*i),lvx(10,7,5)); vx(332 if i&1 else 76,6,10,0); va(40,2,5,6,2); va(44,7,0,6,14); va(40,3,5,7,3); va(44,1,4,4,0)
    vx(1928,2,2,0); vx(1928,3,3,0); vx(396,2,2,3); vx(908,8,1,0); vx(908,9,14,0); vx(388,8,8,9); vx(908,9,15,0); vx(896,2,2,8); vx(900,2,2,9); vx(462,2,2,2); vx(652,2,1,2); A.X(199,2,0,3); A.blr()
def predict(A):
    """flpc(x, n, coefficients, order, shift): x holds the residual; 64-bit sums"""
    lwz=lambda d,a,o:A.ldst(0,32,d,a,o); A.L('F:flpc'); A.L('lp'); A.mtctr(6); A.addi(9,3,-4); A.mr(10,5); A.li(8,0)
    A.L('lq'); lwz(11,9,0); lwz(12,10,0); A.addi(9,9,-4); A.addi(10,10,4); A.X(235,11,11,12); A.X(266,8,8,11); A.bc(16,0,'lq')
    A.X(794,8,8,7); lwz(11,3,0); A.X(266,11,11,8); A.ldst(1,32,11,3,0); A.addi(3,3,4); A.addi(4,4,-1); A.D(11,7<<2,4,0); A.bc(4,30,'lp'); A.blr()
FAST={'flac.c','aac.c','alac.c'}                     # the decoders: nearly all of the plugin's processor time
COLD={'net.c','util.c','dns.c','stream.c','m4a.c','aircrypt.c'}; WARM={'m1.convert','now_ms','aes_key'}; SLOW={'aac_init','ics','flac_head','flac_sync','alac'}; HOT={'chan','synth','imdct','subframe','residual','flac_frame','fill','shape','aac_block','audio_main','look'}        # squeeze.py: may / must not become slower
SMALL={'meas.c','net.c','util.c','dns.c','stream.c','m4a.c'}                      # small instead of fast: the whole plugin has to stay below 128 KB
def build(srcs,out,name,defs=()):
    ext={n:set() for l in LIBS.values() for n in l[1]}; A=PAsm(); runtime(A); vector(A); predict(A); mods=[]
    if '-DAIRPLAY' in defs: import airasm; airasm.emit(A)
    start=len(A.w); fast=FAST-{'alac.c'} if '-DAIRPLAY' in defs else FAST; small=SMALL|{'alac.c'} if '-DAIRPLAY' in defs else SMALL       # alac.c: its hot loops are in airasm.py
    for i,c in enumerate(srcs):
        r=subprocess.run([('-Oz' if c in small else ('-Os' if small is not SMALL else '-O2') if c in fast else x) if x=='-O1' else x for x in CL]+list(defs)+[c],capture_output=True,text=True,cwd=H); assert r.returncode==0,r.stderr
        for l in r.stdout.split('\n'): assert not (l.startswith(('  ','define','declare')) and re.search(r'\b(float|double)\b',re.sub(r'".*?"','',l))),('floating point',l)
        m=Mod(r.stdout,'m%d.'%i); mods.append(m); g=Gen(A,m,ext); g.short=1; g.opt=1
        for f in m.funcs: g.func(f)
    used=[(l,at,{n:i for n,i in d.items() if ext[n]}) for l,(at,d) in LIBS.items()]; used=[u for u in used if u[2]]
    if '-DAIRPLAY' in defs:                                               # smaller code: this variant has to fit into two pages of 64 KB
        import squeeze; kind={'stop_rep':1}; na={}
        for m in mods:
            for n,(t,v,al,isro) in m.globals.items(): kind[m.pre+n if n in m.local else n]=not isro
            for f in m.funcs: na['F:'+(m.pre+f.name if f.name in m.local else f.name)]=len(f.params)
        slow={'m%d.'%i for i,c in enumerate(srcs) if c in COLD}; own={n:i for i,m in enumerate(mods) for n in ('F:'+(m.pre+f.name if f.name in m.local else f.name) for f in m.funcs)}
        squeeze.run(A,start,lambda n:kind.get(n,True),lambda l:na.get(l,8),lambda n:(srcs[own['F:'+n]] in COLD or n.split('.')[-1] in SLOW) and n not in WARM,lambda n:n.split('.')[-1] in HOT)
    A.L('F:_missing'); A.li(3,-0x7ffefffa); A.blr()                       # initial target of every import slot: returns 0x80010006
    for l,at,d in used:
        for n in d:
            if '-DAIRPLAY' in defs:                                       # slot address from r2, the rest shared
                if 'F:_imp' not in A.lab: A.L('F:_imp'); A.ldst(1,64,2,1,40); A.ldst(0,32,0,12,0); A.ldst(0,32,2,12,4); A.mtctr(0); A.e(0x4e800420)
                A.L('S:'+n); A.fix.append((len(A.w),'slot2',n)); A.ldst(0,32,12,2,0); A.b('F:_imp'); continue
            A.L('S:'+n); A.e(0x39800000); A.fix.append((len(A.w),'slot',n)); A.e(0x658c0000); A.e(0x818c0000); A.ldst(1,64,2,1,40); A.ldst(0,32,0,12,0); A.ldst(0,32,2,12,4); A.mtctr(0); A.e(0x4e800420)
    if ext['vshBgmPlaying']:                                              # bgm_code(): address of the XMB's own "is music playing" function (import slot -> descriptor -> code)
        A.L('F:bgm_code'); A.e(0x39800000); A.fix.append((len(A.w),'slot','vshBgmPlaying')); A.e(0x658c0000); A.e(0x818c0000); A.ldst(0,32,3,12,0); A.blr()
    fn={k[2:]:4*v for k,v in A.lab.items() if k.startswith('F:')}
    # segment 0: code + read-only; segment 1: data + bss. Symbols are (segment, offset)
    ro=bytearray(4*len(A.w)); dat=bytearray(); S={}; rel=[]
    def put(b,al,seg=0):
        B=dat if seg else ro
        while len(B)%al: B.append(0)
        a=len(B); B.extend(b); return a
    def r32(seg,off,t): rel.append((off,seg,1,t)); struct.pack_into('>I',dat if seg else ro,off,0)
    bss=[('stop_rep',40,8)]; pend=[]
    if '-DAIRPLAY' in defs: S['.ro']=(0,len(ro)+20000)                    # middle of the constants, see squeeze.strings
    for m in mods:
        for n,(t,v,al,isro) in m.globals.items():
            q=m.pre+n if n in m.local else n
            if (v[0]=='z' or v==('c',0)) and not isro: bss.append((q,size(t),al)); continue
            S[q]=(0 if isro else 1,put(bytes(size(t)),al,0 if isro else 1)); pend.append((q,t,v,isro))
    def emit(buf,o,t,v):
        if v[0]=='z': return
        if v[0]=='c': n=size(t); buf[o:o+n]=(v[1]&((1<<8*n)-1)).to_bytes(n,'big')
        elif v[0]=='b': buf[o:o+len(v[1])]=v[1]
        elif v[0]=='g': raise Exception('initialised pointer: not supported')
        else:
            for i,(a,b) in enumerate(v[1]): emit(buf,o+(i*size(t[2]) if t[0]=='a' else foff(t,i)),a,b)
    for q,t,v,isro in pend: emit(ro if isro else dat,S[q][1],t,v)
    opd={}
    def desc(f):
        if f not in opd: o=put(bytes(8),8,1); opd[f]=(1,o); r32(1,o,(0,fn[f])); r32(1,o+4,('toc',))
        return opd[f]
    miss=desc('_missing'); slot={}; tabs=[]
    mi=put(b'\0\0\0\1'+name.encode().ljust(28,b'\0')+bytes(20),4)
    en=put(struct.pack('>3I',0xBC9A0086,0xAB779874,0xD7F43016),4); ea=put(bytes(12),4)
    r32(0,ea,desc('_mstart')); r32(0,ea+4,desc('_mstop')); r32(0,ea+8,(0,mi))
    put(bytes(4),4); e0=put(struct.pack('>BBHHHHHIIII',0x1c,0,0,0x8000,2,1,0,0,0,0,0),4); r32(0,e0+20,(0,en)); r32(0,e0+24,(0,ea)); e1=put(bytes(4),4)
    L=[]
    for l,at,d in used:
        ids=sorted(d,key=lambda n:d[n]); nm=put(l.encode()+b'\0',4); nt=put(b''.join(struct.pack('>I',d[n]) for n in ids),4); s0=None
        for n in ids:
            o=put(bytes(4),4,1); r32(1,o,miss); slot[n]=(1,o); s0=s0 or slot[n]
        L.append((at,len(ids),nm,nt,s0))
    put(bytes(4),4); i0=len(ro)
    for at,n,nm,nt,s0 in L: o=put(struct.pack('>BBHHHHH',0x2c,0,1,at,n,0,0)+bytes(32),4); r32(0,o+16,(0,nm)); r32(0,o+20,(0,nt)); r32(0,o+24,s0)
    i1=put(bytes(4),4)
    for k,t in enumerate((('toc',),(0,e0),(0,e1),(0,i0),(0,i1))): r32(0,mi+32+4*k,t)
    for w,k,x in A.fix:                                                   # descriptors for functions whose address is taken
        if k in('ga','toc') and x[0] in fn: desc(x[0])
    while len(dat)%16: dat.append(0)
    p=len(dat)
    for q,z,al in bss: p+=-p%max(al,16 if z>=64 else al); S[q]=(1,p); p+=z
    memsz=p+(-p%16); TOC=(1,0x8000); assert memsz<0x10000
    val=lambda t:TOC if t==('toc',) else t
    for w,k,x in A.fix:
        if k=='slot2': t=slot[x]; assert t[0]==1; A.w[w]|=(t[1]-0x8000)&0xffff
        elif k=='rel': t=S[x[0]]; o=t[1]+x[1]-S['.ro'][1]; assert t[0]==0 and -32768<=o<32768; A.w[w]|=o&0xffff
        elif k in('toc','ha','lo'):
            t=opd[x[0]] if x[0] in fn else (S[x[0]][0],S[x[0]][1]+x[1])
            if k=='toc': assert t[0]==1 and 0<=t[1]<0x10000 and A.w[w]&3==0 and (A.w[w]>>26 not in(58,62) or t[1]%4==0),x; A.w[w]|=(t[1]-0x8000)&0xffff
            else: assert t[0]==0 and (A.w[w]>>26!=58 or t[1]%4==0),x; rel.append((4*w+2,0,6 if k=='ha' else 4,t))
        elif k in('ga','slot'):
            t=(opd[x[0]] if x[0] in fn else (S[x[0]][0],S[x[0]][1]+x[1])) if k=='ga' else slot[x]
            rel.append((4*w+2,0,6,t)); rel.append((4*w+6,0,4,t))
        else:
            d=4*(A.lab[x]-w)
            if k=='b': assert -1<<25<=d<1<<25; A.w[w]|=d&0x3fffffc
            else: assert -32768<=d<32768; A.w[w]|=d&0xfffc
    ro[:4*len(A.w)]=b''.join(struct.pack('>I',w) for w in A.w)
    while len(ro)%16: ro.append(0)
    R=b''.join(struct.pack('>QHBBIQ',o,0,val(t)[0],seg,ty,val(t)[1]) for o,seg,ty,t in rel)
    # link-time image: segment 0 at 0, segment 1 right behind; ptr / offset in relocations are relative to the segments
    assert '-DAIRPLAY' not in defs or len(ro)<=0x20000,('does not fit into two pages',len(ro)-0x20000)
    V1=len(ro); base=(0,V1); f=bytearray(0xf0)
    for o,seg,ty,t in rel:                                                # same values as an unrelocated image would have
        B=dat if seg else ro; v=base[val(t)[0]]+val(t)[1]
        struct.pack_into('>I' if ty==1 else '>H',B,o,v if ty==1 else v&0xffff if ty==4 else (v+0x8000)>>16)
    o1=0xf0+len(ro); o2=o1+len(dat); o2+=-o2%16
    f[:64]=b'\x7fELF\x02\x02\x01\x66'+bytes(8)+struct.pack('>HHIQQQIHHHHHH',0xffa4,21,1,0,64,0,0x01000000,64,56,3,0,0,0)
    for i,q in enumerate([(1,0x400005,0xf0,0,0xf0+mi,len(ro),len(ro),16),(1,0x600006,o1,V1,0,len(dat),memsz,16),(0x700000a4,0,o2,0,0,len(R),0,16)]): f[64+56*i:120+56*i]=struct.pack('>IIQQQQQQ',*q)
    f+=ro; f+=dat; f+=b'\0'*(o2-len(f)); f+=R; open(out,'wb').write(f)
    fr={x.name:x.frame for m in mods for x in m.funcs}
    print('%s: %d bytes, code %d, data %d + bss %d, %d relocations, largest frame %d'%(os.path.basename(out),len(f),4*len(A.w),len(dat),memsz-len(dat),len(rel),max(fr.values())))
    return dict(S=S,fn=fn,slot=slot,opd=opd,frames=fr,mods=mods)
if __name__=='__main__': build(['tone.c'],H+'/ps3dlna_test.prx','ps3dlna_test'); build(['beeps.c'],H+'/ps3dlna_beeps.prx','ps3dlna_beeps'); build(['net.c','stream.c','flac.c','aac.c','m4a.c','dns.c','audio.c','util.c'],H+'/ps3dlna.prx','ps3dlna',('-DROOM',)); build(['net.c','stream.c','flac.c','aac.c','m4a.c','dns.c','audio.c','util.c'],H+'/ps3dlna_mute.prx','ps3dlna',('-DMUTE','-DROOM')); build(['net.c','stream.c','flac.c','aac.c','m4a.c','dns.c','audio.c','util.c'],H+'/ps3dlna_song.prx','ps3dlna',('-DROOM','-DSONG')); build(['net.c','stream.c','flac.c','aac.c','m4a.c','dns.c','audio.c','util.c'],H+'/ps3dlna_mute_song.prx','ps3dlna',('-DMUTE','-DROOM','-DSONG')); build(['net.c','stream.c','flac.c','aac.c','m4a.c','dns.c','audio.c','util.c','alac.c','aircrypt.c'],H+'/ps3dlna_airplay.prx','ps3dlna',('-DMUTE','-DROOM','-DSONG','-DAIRPLAY')); FAST.discard('aac.c'); SMALL.add('aac.c'); build(['net.c','stream.c','flac.c','aac.c','m4a.c','dns.c','audio.c','util.c','meas.c'],H+'/ps3dlna_measure.prx','ps3dlna',('-DMEASURE',)); build(['net.c','stream.c','flac.c','aac.c','m4a.c','dns.c','audio.c','util.c','meas.c'],H+'/ps3dlna_room.prx','ps3dlna',('-DMEASURE','-DROOM'))      # measuring: does not fit otherwise
