"""hand-written PowerPC for the AirPlay build: fir (44.1 -> 48 kHz, 32 taps), pr4 / pr8 (lossless predictor), rice17 (lossless residual), aes_cbc.
No load right after a store to the same place, no record forms, as few variable shifts and unpredictable branches as possible"""
def emit(A):
    X,D,U,L,bc,b=A.X,A.D,A.U,A.L,A.bc,A.b
    rl=lambda a,s,sh,mb,me:A.e(21<<26|s<<21|a<<16|sh<<11|mb<<6|me<<1); mr=lambda d,s:X(444,s,d,s); add=lambda d,a,c:X(266,d,a,c); sub=lambda d,a,c:X(40,d,c,a)     # d = a - c
    xor=lambda d,a,c:X(316,a,d,c); or_=lambda d,a,c:X(444,a,d,c); and_=lambda d,a,c:X(28,a,d,c); srawi=lambda d,a,n:X(824,a,d,n); neg=lambda d,a:X(104,d,a,0); mullw=lambda d,a,c:X(235,d,a,c)
    lwz=lambda d,o,a:D(32,d,a,o); stw=lambda d,o,a:D(36,d,a,o); lwzx=lambda d,a,c:X(23,d,a,c); cmpwi=lambda a,i:D(11,7<<2,a,i); cmplwi=lambda a,i:U(10,7<<2,a,i); cmplw=lambda a,c:X(32,7<<2,a,c); cmpw=lambda a,c:X(0,7<<2,a,c)
    srwi=lambda d,a,n:rl(d,a,32-n,n,31); slwi=lambda d,a,n:rl(d,a,n,0,31-n); subfic=lambda d,a,i:D(8,d,a,i); sld=lambda d,a,c:X(27,a,d,c); cntlzw=lambda d,a:X(26,a,d,0); cntlzd=lambda d,a:X(58,a,d,0)
    LT,GT,EQ=(12,28),(12,29),(12,30); GE,LE,NE=(4,28),(4,29),(4,30); br=lambda c,l:bc(c[0],c[1],l)
    save=lambda R:[A.ldst(1,64,r,1,-8*(i+1)) for i,r in enumerate(R)]; load=lambda R:[A.ldst(0,64,r,1,-8*(i+1)) for i,r in enumerate(R)]       # red zone: these functions call nothing
    # ---- u64 fir(out, in, table, phase, n): n outputs, returns in << 32 | phase; FP = two permute masks, FM = highest / lowest value so far
    vx=lambda x,d,a,c:A.e(4<<26|d<<21|a<<16|c<<11|x); va=lambda x,d,a,c,e:A.e(4<<26|d<<21|a<<16|c<<11|e<<6|x); lvx=lambda d,a,c:X(103,d,a,c); stvx=lambda d,a,c:X(231,d,a,c)
    L('F:fir'); A.mtctr(7); A.li(0,-1); A.e(0x7c0043a6); A.li(10,16); A.ga(12,'FP'); lvx(11,0,12); lvx(12,10,12); A.addi(12,12,32); save([31,30]); mr(31,12); A.ga(8,'FM'); lvx(16,0,8); lvx(17,10,8)
    A.li(12,32); A.li(0,48); A.li(7,63); A.li(8,160); vx(1220,0,0,0); vx(908,13,1,0); vx(908,9,14,0); vx(388,13,13,9); vx(908,14,15,0)
    L('fl'); subfic(9,6,80); srawi(9,9,31); xor(11,6,9); sub(11,11,9); rl(30,9,0,24,24); add(11,11,30); rl(30,9,0,26,26); add(11,11,30); A.sldi(11,11,6); add(11,11,5)      # row p or 160 - p
    rl(30,9,0,27,27); lvx(20,30,31); rl(30,9,0,26,27); add(30,30,11); xor(9,10,9); srwi(11,9,31); add(9,9,11); A.addi(11,4,64)                  # r30 = first four pairs, r9 = step
    X(6,15,0,4); lvx(1,0,4); lvx(18,10,4); lvx(19,12,4)
    ld=[None,(18,10,4),(19,12,4),(18,4,0),(19,0,11),(18,10,11),(19,12,11),(18,11,0),(19,7,11)]
    for q in range(4):
        if q: lvx(*ld[2*q+1]); lvx(*ld[2*q+2])
        lvx(8,0,30); add(30,30,9) if q<3 else None; va(43,8,8,8,20); va(43,6,1,18,15); va(43,7,18,19,15); vx(1220,1,19,19) if 0 else vx(1156,1,19,19); va(43,9,6,7,11); va(43,10,6,7,12); k=2 if q%2==0 else 4
        va(40,k,9,8,0 if q<2 else k); va(40,k+1,10,8,0 if q<2 else k+1)
    vx(128,2,2,4); vx(128,3,3,5); vx(1928,2,2,0); vx(1928,3,3,0); vx(396,2,2,3); vx(128,2,2,13); vx(900,2,2,14); vx(462,2,2,2); vx(652,2,1,2); X(199,2,0,3); vx(322,16,16,2); vx(834,17,17,2)
    A.addi(6,6,-13); A.addi(3,3,4); srawi(9,6,31); and_(11,9,8); A.sldi(9,9,2); add(6,6,11); A.addi(4,4,4); add(4,4,9); bc(16,0,'fl'); load([31,30])
    A.ga(8,'FM'); stvx(16,0,8); stvx(17,10,8); A.sldi(3,4,32); or_(3,3,6); A.blr()
    # ---- void pr4 / pr8(first sample, count, coefficients): 17-bit samples, shift 9
    for m in(4,8):
        n='p%d'%m; h=list(range(14,15+m)); c=list(range(15+m,15+2*m)); R=h+c; bb=h[m]; e,G,rnd,r,s,t1,t2,t3=6,7,8,9,10,11,12,0
        L('F:pr%d'%m); save(R); A.mtctr(4); A.li(rnd,256)
        for j in range(m+1): lwz(h[j],-4*(j+1),3)
        for j in range(m): lwz(c[j],4*j,5)
        L(n+'l'); lwz(e,0,3); mr(s,rnd)
        for j in range(0,m,2): sub(t1,h[j],bb); sub(t2,h[j+1],bb); mullw(t1,t1,c[j]); mullw(t2,t2,c[j+1]); add(s,s,t1); add(s,s,t2)
        srawi(s,s,9); add(s,s,bb); add(s,s,e); slwi(s,s,15); srawi(s,s,15); srawi(G,e,31); xor(e,e,G); stw(s,0,3); sub(e,e,G); rl(r,G,0,23,31); cmpwi(e,0); A.addi(3,3,4); br(EQ,n+'d')
        for w in range(1,m+1):
            j=m-w; sub(t1,h[j],bb); neg(t3,t1); srawi(t2,t1,31); srwi(t3,t3,31); or_(t3,t3,t2)
            if w<m: xor(t1,t1,t2); sub(t1,t1,t2); add(t1,t1,r)
            xor(t3,t3,G)
            if w<m: srawi(t1,t1,9)
            sub(t3,t3,G); add(c[j],c[j],t3)
            if w<m:
                if w in(2,4): slwi(t1,t1,{2:1,4:2}[w])
                elif w>1: slwi(t2,t1,{3:1,5:2,6:2,7:3}[w]); (sub(t1,t2,t1) if w==7 else add(t1,t2,t1) if w<6 else (add(t1,t1,t1),add(t1,t2,t1)))
                sub(e,e,t1); cmpwi(e,0); br(LE,n+'d')
        L(n+'d')
        for j in range(m,0,-1): mr(h[j],h[j-1])
        mr(h[0],s); bc(16,0,n+'l'); load(R); A.blr()
    # ---- u32 rice17(frame, bit position, out, count, history, mult, limit, last bit): new bit position, 0 = damaged. MK = masks
    R=list(range(14,28)); d,p,o,oe,H,pb,kb,end,acc,nb,tab,lim,sm,k,x,w,t,y,z=3,14,5,6,7,8,9,10,11,12,15,16,17,18,19,20,21,22,23
    L('F:rice17'); save(R); A.ga(tab,'MK'); rl(p,4,29,3,29); add(p,p,d); rl(t,4,0,27,31); lwz(acc,0,p); lwz(w,4,p); A.sldi(acc,acc,32); or_(acc,acc,w); A.addi(p,p,8); sld(acc,acc,t); subfic(nb,t,64)
    srwi(lim,end,3); add(lim,lim,d); A.addi(lim,lim,8); slwi(oe,oe,2); add(oe,oe,o); A.li(sm,0); b('rl')
    def value(n,size):
        cmplwi(nb,32); br(LE,n+'f'); L(n+'g'); X(124,acc,z,acc); add(t,x,k) if 0 else None; cntlzd(x,z); rl(y,k,2,0,29); cmplwi(x,9); add(t,x,k); lwzx(y,tab,y); br(GE,n+'e'); A.addi(t,t,1)
        A.e(30<<26|acc<<21|w<<16|t<<11|8<<1); mullw(x,x,y); and_(w,w,y); cmplwi(w,1); br(LE,n+'s'); add(x,x,w); A.addi(x,x,-1); L(n+'b'); sld(acc,acc,t); sub(nb,nb,t); L(n+'x')
        def out():
            L(n+'f'); lwz(w,0,p); subfic(z,nb,32); A.addi(p,p,4); sld(w,w,z); A.addi(nb,nb,32); or_(acc,acc,w); cmplw(p,lim); br(LE,n+'g'); b('rf')
            L(n+'s'); A.addi(t,t,-1); b(n+'b')
            L(n+'e'); A.rld(0,x,acc,9+size,64-size); A.sldi(acc,acc,9+size); A.addi(nb,nb,-9-size); b(n+'x')
        return out
    L('rl'); srwi(k,H,9); A.addi(k,k,3); cntlzw(k,k); subfic(k,k,31); cmpw(k,kb); br(GT,'rk'); L('rk2'); o1=value('ra',17)
    add(x,x,sm); mullw(z,H,pb); A.li(sm,0); mullw(y,x,pb); rl(w,x,0,31,31); srwi(t,x,1); neg(w,w); srwi(z,z,9); xor(t,t,w); cmplwi(x,0xffff); stw(t,0,o); sub(H,H,z); A.addi(o,o,4); add(H,H,y); br(GT,'rb'); L('rb2'); cmplwi(H,128); br(LT,'rz'); L('rz2'); cmplw(o,oe); br(LT,'rl')
    L('rd'); sub(3,p,d); slwi(3,3,3); sub(3,3,nb); cmplw(3,end); br(LE,'rr'); L('rf'); A.li(3,0); L('rr'); load(R); A.blr()
    L('rk'); mr(k,kb); b('rk2'); L('rb'); A.li(H,0xffff); b('rb2')
    L('rz'); cmplw(o,oe); br(GE,'rd'); cntlzw(k,H); A.addi(t,H,16); srwi(t,t,6); add(k,k,t); A.addi(k,k,-24); o2=value('rq',16); sub(y,oe,o); srwi(y,y,2); cmplw(x,y); br(GT,'rf'); A.li(sm,1); A.li(H,0); cmpwi(x,0); br(EQ,'rz2'); A.mtctr(x); A.li(w,0); L('r0'); stw(w,0,o); A.addi(o,o,4); bc(16,0,'r0'); b('rz2')
    o1(); o2()
    # ---- void aes_cbc(keys, iv, data, blocks): decryption
    R=list(range(14,32)); st=[14,15,16,17]; nx=[18,19,20,21]; T,I=22,31; tp=[23,24,25,26]; cph=[27,28,29,30]; ch=[7,8,9,10]
    L('F:aes_cbc'); cmpwi(6,0); br(EQ,'aer'); save(R); A.ga(T,'TD'); A.ga(I,'IB'); [lwz(ch[i],4*i,4) for i in range(4)]; L('ael')
    for i in range(4): lwz(cph[i],4*i,5)
    for i in range(4): lwz(tp[i],4*i,3)
    for i in range(4): xor(st[i],cph[i],tp[i])
    def rnd(o):
        nonlocal st,nx
        for i in range(4):
            for j in range(4): rl(tp[j],st[(i-j)&3],(10,18,26,2)[j],22,29)
            lwzx(nx[i],T,tp[0])
            for j in(1,2,3): lwzx(tp[j],T,tp[j])
            lwz(0,o+4*i,3); rl(tp[1],tp[1],24,0,31); rl(tp[2],tp[2],16,0,31); rl(tp[3],tp[3],8,0,31); xor(nx[i],nx[i],tp[1]); xor(tp[2],tp[2],tp[3]); xor(nx[i],nx[i],0); xor(nx[i],nx[i],tp[2])
        st,nx=nx,st
    rnd(16); A.li(0,4); A.mtctr(0); L('aei'); rnd(32); rnd(48); A.addi(3,3,32); bc(16,0,'aei')       # 1 + 4 x 2 rounds
    for i in range(4):
        for j in range(4): rl(tp[j],st[(i-j)&3],(8,16,24,0)[j],24,31)
        for j in range(4): X(87,tp[j],I,tp[j])
        lwz(0,32+4*i,3); slwi(tp[0],tp[0],24); rl(tp[1],tp[1],16,8,15); rl(tp[2],tp[2],8,16,23); or_(tp[0],tp[0],tp[1]); or_(tp[2],tp[2],tp[3]); xor(0,0,ch[i]); or_(tp[0],tp[0],tp[2]); xor(nx[i],tp[0],0)
    for i in range(4): stw(nx[i],4*i,5); mr(ch[i],cph[i])
    A.addi(6,6,-1); A.addi(3,3,-128); cmpwi(6,0); A.addi(5,5,16); br(NE,'ael'); load(R); L('aer'); A.blr()
