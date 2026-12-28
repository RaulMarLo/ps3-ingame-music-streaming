/* AAC LC decoder, integer only: one raw_data_block in memory -> 1024 samples per channel. Coefficients carry 3 fraction bits. */
#include "plat.h"
#include "aac.h"
#ifdef MEASURE
#include "meas.h"
#endif
#include "aactab.h"
typedef struct{u32 seq,shape,pshape,pseq,msfb,ng,glen[8],nw,nswb;const u16*swl;const u8*sws;}ICS;
typedef struct{
    s32 co[2][1024],sv[2][512],bf[1024],sil[1024],twl[1024],ftw[512],tmp[128];
    s16 sf[2][128];u8 cb[2][128],ms[128];
    ICS ic[2];s32 tns[2][8][3][13];u8 tn[2][8],tl[2][8][3],to[2][8][3],td[2][8][3];
    s32 lpc[16],lpb[16];u8 rv[64];
}AW;
_Static_assert(sizeof(AW)<=0x8000,"work area");
static AW*w_;static const u8*B;static u32 bp,be,sri,rnd;
u32 aac_size(void){return sizeof(AW);}
static u32 pk(void){const u8*p=B+(bp>>3);return LD32(p)<<(bp&7);}                  /* 25 valid bits */
static u32 gb(u32 n){u32 v;if(!n)return 0;v=pk()>>(32-n);bp+=n;return v;}            /* n <= 25 */
static s32 mq(s32 a,s32 b){return (s32)(((s64)a*b)>>31);}
static u32 hd(u32 k){                                      /* one code word of book k (0..10 spectral, 11 scale factors) */
    u32 v=pk(),e=HF[k<<8|v>>24],lo,hi;
    if(!e){
        lo=HO[k];hi=HO[k+1];if(lo==hi)return 0;
        while(hi-lo>1){u32 m=(lo+hi)>>1;if(HC[m]<=v)lo=m;else hi=m;}
        e=HS[lo];
    }
    bp+=e>>9;return e&511;
}
static void turn(s32*o,u32 n,u32 st,const s32*r){          /* n values cos, sin (st = 2) or only sin (st = 1) */
    s32 c=r[0],s=r[1];u32 i;
    for(i=0;i<n;i++){
        s64 a,b;if(st==2){o[2*i]=c;o[2*i+1]=s;}else o[i]=s;
        a=(s64)c*r[2]-(s64)s*r[3]+(1<<30);b=(s64)s*r[2]+(s64)c*r[3]+(1<<30);a>>=31;b>>=31;
        c=a>0x7fffffff?0x7fffffff:(s32)a;s=b>0x7fffffff?0x7fffffff:(s32)b;
    }
}
void aac_reset(void){u32 i,c;for(c=0;c<2;c++){for(i=0;i<512;i++)w_->sv[c][i]=0;w_->ic[c].pseq=0;w_->ic[c].pshape=0;}}
void aac_init(void*work,u32 sr_index){
    u32 i;w_=(AW*)work;sri=sr_index;rnd=0x1f2e3d4c;turn(w_->sil,1024,1,ROT);turn(w_->twl,512,2,ROT+4);turn(w_->ftw,256,2,ROT+8);
    w_->rv[0]=0;for(i=1;i<64;i++)w_->rv[i]=(u8)(w_->rv[i>>1]>>1|(i&1)<<5);
    aac_reset();
}
static void fft(s32*z,u32 n){                              /* e^(+i..), radix 2, input in bit-reversed order */
    u32 h,i,j,st;
    for(i=0;i<n;i+=4){                                     /* first two steps together */
        s32*p=z+2*i,a=p[0]+p[2],b=p[1]+p[3],c=p[0]-p[2],d=p[1]-p[3],e=p[4]+p[6],f=p[5]+p[7],g=p[4]-p[6],k=p[5]-p[7];
        p[0]=a+e;p[1]=b+f;p[4]=a-e;p[5]=b-f;p[2]=c-k;p[3]=d+g;p[6]=c+k;p[7]=d-g;
    }
    for(h=4;h<n;h<<=1){
        const s32*t=w_->ftw;st=256/h*2;
        for(j=0;j<h;j++){
            s32 wr=t[0],wi=t[1];s32*p=z+2*j;t+=st;
            for(i=j;i<n;i+=2*h){
                s32*q=p+2*h;s32 xr=(s32)(((s64)q[0]*wr-(s64)q[1]*wi)>>31),xi=(s32)(((s64)q[0]*wi+(s64)q[1]*wr)>>31),yr=p[0],yi=p[1];
                p[0]=yr+xr;p[1]=yi+xi;q[0]=yr-xr;q[1]=yi-xi;p+=4*h;
            }
        }
    }
}
/* middle half of the inverse MDCT: n coefficients -> n samples */
static void imdct(s32*z,const s32*x,u32 n,const s32*t){
    u32 n4=n>>1,k,j;
    for(k=0;k<n4;k++){
        s32 a=x[n-1-2*k],b=x[2*k],c=-t[2*k],s=-t[2*k+1];
        if(n4==64)j=w_->rv[k];else j=(u32)w_->rv[k&63]<<3|w_->rv[k>>6]>>3;
        z[2*j]=(s32)(((s64)a*c-(s64)b*s)>>31);z[2*j+1]=(s32)(((s64)a*s+(s64)b*c)>>31);
    }
    fft(z,n4);
    for(k=0;k<n4>>1;k++){
        u32 p=n4/2-1-k,q=n4/2+k;s32 a=z[2*p+1],b=z[2*p],c=-t[2*p],s=-t[2*p+1],r0,i1,r1,i0;
        r0=(s32)(((s64)a*s-(s64)b*c)>>31);i1=(s32)(((s64)a*c+(s64)b*s)>>31);
        a=z[2*q+1];b=z[2*q];c=-t[2*q];s=-t[2*q+1];
        r1=(s32)(((s64)a*s-(s64)b*c)>>31);i0=(s32)(((s64)a*c+(s64)b*s)>>31);
        z[2*p]=r0;z[2*p+1]=i0;z[2*q]=r1;z[2*q+1]=i1;
    }
}
static void olap(s32*d,const s32*a,const s32*b,const s32*w,u32 n){  /* 2n outputs from the end of a and the start of b */
    u32 i,j;for(i=0,j=2*n-1;i<n;i++,j--){s32 x=a[i],y=b[j-n],wi=w[i],wj=w[j];d[i]=(s32)(((s64)x*wj-(s64)y*wi)>>31);d[j]=(s32)(((s64)x*wi+(s64)y*wj)>>31);}
}
static void cp(s32*d,const s32*s,u32 n){u32 i;for(i=0;i<n;i++)((volatile s32*)d)[i]=s[i];}
static void synth(u32 c){                                  /* co[c] -> samples, in place */
    ICS*I=&w_->ic[c];s32*b=w_->bf,*o=w_->co[c],*sv=w_->sv[c],*t=w_->tmp;const s32*wl=I->pshape?KBL:w_->sil,*wp=I->pshape?KBS:SIS,*ws=I->shape?KBS:SIS;u32 i;
    if(I->seq==2){for(i=0;i<8;i++)imdct(b+128*i,o+128*i,128,TWS);for(i=0;i<1024;i++)b[i]=(s32)((u32)b[i]<<3);}else imdct(b,o,1024,w_->twl);
    if((I->pseq==0||I->pseq==3)&&I->seq<2)olap(o,sv,b,wl,512);
    else{
        cp(o,sv,448);
        if(I->seq==2){
            olap(o+448,sv+448,b,wp,64);for(i=1;i<4;i++)olap(o+448+128*i,b+128*i-64,b+128*i,ws,64);
            olap(t,b+448,b+512,ws,64);cp(o+960,t,64);
        }else{olap(o+448,sv+448,b,wp,64);cp(o+576,b+64,448);}
    }
    if(I->seq==2){cp(sv,t+64,64);for(i=5;i<8;i++)olap(sv+64+128*(i-5),b+128*i-64,b+128*i,ws,64);cp(sv+448,b+960,64);}
    else cp(sv,b+512,512);
    I->pseq=I->seq;I->pshape=I->shape;
    for(i=0;i<1024;i++){
#ifdef ROOM
s32 v=(s32)(((1ll<<(AAC_Q+14))-(s64)o[i]*23198)>>(AAC_Q+15));   /* -3 dB: AAC peaks may be higher than full scale */
#else
s32 v=((1<<(AAC_Q-1))-o[i])>>AAC_Q;
#endif

#ifdef MEASURE
if(v>32767||v<-32768)q_dec(v);
#endif
o[i]=v>32767?32767:v<-32768?-32768:v;}
}
static u32 ics(ICS*I){                                     /* 1 = ok */
    u32 i,g;
    gb(1);I->seq=gb(2);I->shape=gb(1);I->nw=I->ng=1;I->glen[0]=1;
    if(I->seq==2){
        I->msfb=gb(4);g=gb(7);I->nw=8;for(i=0;i<7;i++)if(g>>(6-i)&1)I->glen[I->ng-1]++;else I->glen[I->ng++]=1;
        I->nswb=NST[MAPT[sri]];I->sws=SWT+16*MAPT[sri];
    }else{I->msfb=gb(6);if(gb(1))return 0;I->nswb=NSL[MAPL[sri]];I->swl=SWL+52*MAPL[sri];}
    return I->msfb<=I->nswb;
}
static u32 so(ICS*I,u32 k){return I->seq==2?I->sws[k]:I->swl[k];}
/* quantised value -> coefficient; g = scale factor */
static s32 deq(s32 q,u32 g){
    u32 a=(u32)(q<0?-q:q);u64 v;s32 s=47-((s32)g-100>>2);
    if(!a)return 0;
    if(a<257)v=(u64)P43[a]*E4[g&3];
    else{                                                  /* a^(4/3) = 16 (a/8)^(4/3) = 256 (a/64)^(4/3): curve through three table values */
        u32 h=a<2048?3:6,n=1u<<h,x=a>>h,f=a&(n-1);u64 p=P43[x];
        p+=((u64)(P43[x+1]-P43[x])*f+(n>>1))>>h;p-=((u64)(P43[x+1]-2*P43[x]+P43[x-1])*f*(n-f))>>(2*h+1);
        v=p*E4[g&3];s-=h==3?4:8;
    }
    if(s>63)return 0;
    if(s<0)s=0;
    v=s?(v+(1ull<<(s-1)))>>s:v;if(v>0x1fffffff)v=0x1fffffff;
    return q<0?-(s32)v:(s32)v;
}
static u32 isq(u64 v){u64 r=0,b=1ull<<62;while(b>v)b>>=2;while(b){if(v>=r+b){v-=r+b;r=(r>>1)+b;}else r>>=1;b>>=2;}return(u32)r;}
static void noise(s32*d,u32 n,s32 g){                      /* energy of the band = 2^(g/2) */
    u32 i,r;u64 e=0;s32 s;u64 m;
    for(i=0;i<n;i++){rnd=rnd*1664525u+1013904223u;d[i]=(s32)rnd>>12;e+=(u64)((s64)d[i]*d[i]);}
    r=isq(e);if(!r)r=1;
    m=((u64)E4[g&3]<<23)/r;s=50-(g>>2);                    /* 2^(30+f) * 2^23 / r */
    for(i=0;i<n;i++){s64 v=(s64)d[i]*(s64)(m>>8);s32 q=s-8;d[i]=q>62?0:q<0?0:(s32)(v>>q);}
}
static u32 chan(u32 c,u32 common){                         /* individual_channel_stream; 1 = ok */
    ICS*I=&w_->ic[c];s32*o=w_->co[c];s16*sf=w_->sf[c];u8*cb=w_->cb[c];u32 gg,g,i,k,b,w,win,pn=0,ps=0,po[4],pa[4],lb,el;s32 v[3],nf=1;
    gg=gb(8);if(!common&&!ics(I))return 0;
    lb=I->seq==2?3:5;el=(1u<<lb)-1;
    for(g=0;g<I->ng;g++)for(k=0;k<I->msfb;){
        u32 x=gb(4),l=0,t;if(x==12)return 0;
        do{t=gb(lb);l+=t;if(bp>be)return 0;}while(t==el);
        if(k+l>I->msfb)return 0;
        while(l--)cb[g*I->msfb+k++]=(u8)x;
    }
    v[0]=(s32)gg;v[1]=(s32)gg-90;v[2]=0;
    for(i=0;i<I->ng*I->msfb;i++){
        b=cb[i];if(!b){sf[i]=0;continue;}
        k=b==13?1:b>13?2:0;
        if(k==1&&nf){nf=0;v[1]+=(s32)gb(9)-256;}else v[k]+=(s32)hd(11)-60;
        if((!k&&(u32)v[0]>255)||bp>be)return 0;
        if(v[k]>32000||v[k]<-32000)return 0;
        sf[i]=(s16)v[k];
    }
    if(gb(1)){                                             /* pulses */
        if(I->seq==2)return 0;
        pn=gb(2)+1;ps=gb(6);if(ps>=I->nswb)return 0;
        k=I->swl[ps];for(i=0;i<pn;i++){k+=gb(5);po[i]=k;pa[i]=gb(4);if(k>1023)return 0;}
    }
    for(win=0;win<8;win++)w_->tn[c][win]=0;
    if(gb(1))for(win=0;win<I->nw;win++){                   /* temporal noise shaping */
        u32 sh=I->seq==2,n=gb(sh?1:2),res,f;w_->tn[c][win]=(u8)n;if(!n)continue;
        res=gb(1);
        for(f=0;f<n;f++){
            u32 od,cm;w_->tl[c][win][f]=(u8)gb(sh?4:6);od=gb(sh?3:5);if(od>12)return 0;
            w_->to[c][win][f]=(u8)od;if(!od)continue;
            w_->td[c][win][f]=(u8)gb(1);cm=gb(1);
            for(i=0;i<od;i++){u32 bt=res+3-cm;s32 q=(s32)gb(bt);if(q>>(bt-1))q-=1<<bt;w_->tns[c][win][f][i]=res?TN4[q&15]:TN3[q&7];}
        }
    }
    if(gb(1))return 0;                                     /* gain control: not LC */
    for(i=0;i<1024;i++)o[i]=0;
    for(g=0,w=0;g<I->ng;w+=I->glen[g++])for(k=0;k<I->msfb;k++){
        u32 s=so(I,k),e=so(I,k+1),x;b=cb[g*I->msfb+k];if(!b||b>12)continue;
        if(bp>be)return 0;
        for(win=w;win<w+I->glen[g];win++){
            s32*q=o+win*128;
            if(b<5)for(i=s;i<e;i+=4){
                s32 y[4];u32 j;x=hd(b-1);y[0]=(s32)(x/27);y[1]=(s32)(x/9%3);y[2]=(s32)(x/3%3);y[3]=(s32)(x%3);
                if(b<3)for(j=0;j<4;j++)q[i+j]=y[j]-1;
                else for(j=0;j<4;j++){if(y[j]&&gb(1))y[j]=-y[j];q[i+j]=y[j];}
            }else{
                u32 m=b<7?9:b<9?8:b<11?13:17;
                for(i=s;i<e;i+=2){
                    s32 y,z;x=hd(b-1);y=(s32)(x/m);z=(s32)(x%m);
                    if(b<7){y-=4;z-=4;}
                    else{
                        u32 u=0;if(y)u|=gb(1);if(z)u|=gb(1)<<1;
                        if(b==11){
                            if(y==16){u32 n=4;while(gb(1)){if(++n>12)return 0;}y=(s32)(1u<<n|gb(n));}
                            if(z==16){u32 n=4;while(gb(1)){if(++n>12)return 0;}z=(s32)(1u<<n|gb(n));}
                        }
                        if(u&1)y=-y;
                        if(u&2)z=-z;
                    }
                    q[i]=y;q[i+1]=z;
                }
            }
        }
    }
    if(bp>be)return 0;
    for(i=0;i<pn;i++){s32*q=o+po[i];*q+=*q>0?(s32)pa[i]:-(s32)pa[i];}
    for(g=0,w=0;g<I->ng;w+=I->glen[g++])for(k=0;k<I->msfb;k++){
        u32 s=so(I,k),e=so(I,k+1);s32 f=sf[g*I->msfb+k];b=cb[g*I->msfb+k];if(!b||b>13)continue;
        for(win=w;win<w+I->glen[g];win++){s32*q=o+win*128;if(b==13)noise(q+s,e-s,f);else for(i=s;i<e;i++)if(q[i])q[i]=deq(q[i],(u32)f);}
    }
    return 1;
}
static void shape(u32 c){                                  /* TNS filters */
    ICS*I=&w_->ic[c];u32 win,f,sh=I->seq==2,mx=sh?TNT[sri]:TNL[sri];s32*a=w_->lpc,*b=w_->lpb;
    if(mx>I->msfb)mx=I->msfb;
    for(win=0;win<I->nw;win++){
        u32 top,bot=I->nswb;s32*o=w_->co[c]+128*win;
        for(f=0;f<w_->tn[c][win];f++){
            u32 od=w_->to[c][win][f],m,i,s,e,n;s32 st;const s32*r=w_->tns[c][win][f];
            top=bot;bot=top>w_->tl[c][win][f]?top-w_->tl[c][win][f]:0;if(!od)continue;
            for(m=0;m<od;m++){                             /* reflection -> direct form, 20 fraction bits */
                s32 q=r[m];for(i=0;i<m;i++)b[i]=a[i]+(s32)(((s64)q*a[m-1-i]+(1<<30))>>31);
                for(i=0;i<m;i++)a[i]=b[i];
                a[m]=(q+1024)>>11;
            }
            s=so(I,bot<mx?bot:mx);e=so(I,top<mx?top:mx);if(s>=e)continue;
            n=e-s;st=1;if(w_->td[c][win][f]){st=-1;s=e-1;}
            {s32*p=o+s;for(m=0;m<n;m++,p+=st){s64 t=(s64)*p<<20;u32 l=m<od?m:od;for(i=0;i<l;i++)t-=(s64)p[-st*(s32)(i+1)]*a[i];*p=(s32)((t+(1<<19))>>20);}}
        }
    }
}
static u32 pair(void){                                     /* channel pair element */
    ICS*I=w_->ic;u32 cw,mp=0,g,w,k,i,win;s32*l=w_->co[0],*r=w_->co[1];
    gb(4);cw=gb(1);
    if(cw){
        ICS*J=w_->ic+1;
        if(!ics(I))return 0;
        J->seq=I->seq;J->shape=I->shape;J->msfb=I->msfb;J->ng=I->ng;J->nw=I->nw;J->nswb=I->nswb;J->swl=I->swl;J->sws=I->sws;for(i=0;i<8;i++)J->glen[i]=I->glen[i];
        mp=gb(2);if(mp==3)return 0;
        for(i=0;i<I->ng*I->msfb;i++)w_->ms[i]=(u8)(mp==1?gb(1):mp>>1);
    }
    if(!chan(0,cw)||!chan(1,cw))return 0;
    I=w_->ic+1;
    for(g=0,w=0;g<I->ng;w+=I->glen[g++])for(k=0;k<I->msfb;k++){
        u32 x=g*I->msfb+k,s=so(I,k),e=so(I,k+1),b=w_->cb[1][x],ba=cw?w_->cb[0][x]:0;
        if(b>13){
            s32 f=w_->sf[1][x],sh=30+(f>>2);u32 m=E4[(4-(f&3))&3],neg=b==14;if(f&3)sh++;   /* 2^(-f/4) */
            if(cw&&mp==1&&w_->ms[x])neg^=1;
            for(win=w;win<w+I->glen[g];win++)for(i=s;i<e;i++){s64 v=(s64)l[win*128+i]*(s64)m;s32 y=sh<0||sh>63?0:(s32)(v>>sh);r[win*128+i]=neg?-y:y;}
        }else if(cw&&w_->ms[x]&&b!=13&&ba!=13)for(win=w;win<w+I->glen[g];win++)for(i=s;i<e;i++){s32 a=l[win*128+i],d=r[win*128+i];l[win*128+i]=a+d;r[win*128+i]=a-d;}
    }
    shape(0);shape(1);synth(0);synth(1);return 2;
}
/* one raw_data_block: number of channels, 0 = broken; *used = bytes */
u32 aac_block(const u8*p,u32 n,u32*used){
    u32 ch=0,id,i;B=p;bp=0;be=n*8;
    while((id=gb(3))!=7){
        if(bp>be)return 0;
        if(id==1){if(ch)return 0;ch=pair();if(!ch)return 0;}
        else if(id==0||id==3){
            if(ch||id==3){return 0;}
            gb(4);if(!chan(0,0))return 0;
            shape(0);synth(0);ch=1;
        }else if(id==4){u32 al;gb(4);al=gb(1);i=gb(8);if(i==255)i+=gb(8);if(al)bp=(bp+7)&~7u;bp+=8*i;}
        else if(id==6){i=gb(4);if(i==15)i+=gb(8)-1;bp+=8*i;}
        else return 0;                                     /* coupling, program config */
        if(bp>be)return 0;
    }
    bp=(bp+7)&~7u;if(bp>be)return 0;
    *used=bp>>3;return ch;
}
