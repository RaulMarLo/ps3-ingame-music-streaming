/* Apple Lossless, 16 bit, one frame of at most 352 samples; model with the same results: ../airplay/alac.py */
#include "plat.h"
#include "air.h"
#ifndef AMAX
#define AMAX 352
#endif
#define INL static inline __attribute__((always_inline))
typedef struct{const u8*p,*d;u64 acc;u32 n;}BR;            /* next byte, start of the frame, bits left aligned, how many */
INL void fill(BR*b){while(b->n<=56){b->acc|=(u64)*b->p++<<(56-b->n);b->n+=8;}}
INL u32 used(const BR*b){return (u32)(b->p-b->d)*8-b->n;}
static u32 get(BR*b,u32 n){u32 v;if(!n)return 0;if(b->n<n)fill(b);v=(u32)(b->acc>>(64-n));b->acc<<=n;b->n-=n;return v;}
static s32 sx(u32 v,u32 b){return (s32)(v<<(32-b))>>(32-b);}
INL u32 lg(u32 v){return 31-(u32)__builtin_clz(v);}      /* highest bit, v > 0 */
INL u32 value(BR*b,u32 size,u32 k){
    u32 x=0,e;u64 a;if(b->n<42)fill(b);                    /* 9 + 1 + 16, or 9 + 17 */
    a=b->acc;
    while(a>>63){a<<=1;if(++x==9){e=(u32)(a>>(64-size));b->acc=a<<size;b->n-=9+size;return e;}}
    a<<=1;b->n-=x+1;
    if(k!=1){
        e=(u32)(a>>(64-k));x=(x<<k)-x;
        if(e>1){x+=e-1;a<<=k;b->n-=k;}else{a<<=k-1;b->n-=k-1;}
    }
    b->acc=a;return x;
}
static u32 rice(BR*z,s32*o,u32 n,u32 size,u32 mb,u32 pb,u32 kb,u32 end){
    u32 h=mb,sm=0,i=0;BR b=*z;const u8*last=b.d+(end>>3)+8;
    while(i<n){
        u32 k=lg((h>>9)+3),x;if(k>kb)k=kb;
        x=value(&b,size,k)+sm;o[i++]=(s32)(x>>1)^-(s32)(x&1);sm=0;
        h=x>0xffff?0xffff:h+x*pb-((h*pb)>>9);
        if(h<128&&i<n){
            u32 q;sm=1;k=(h?31-lg(h):32)+((h+16)>>6)-24;q=value(&b,16,k);
            if(q>n-i)return 0;
            while(q--)((volatile s32*)o)[i++]=0;
            h=0;
        }
        if(b.p>last)return 0;                              /* read past the end */
    }
    *z=b;return used(&b)<=end;
}
#ifdef AIRPLAY                                             /* PS3: airasm.py; the C versions are the reference for it */
extern const u32 MK[16];const u32 MK[16]={0,1,3,7,15,31,63,127,255,511,1023,2047,4095,8191,16383,32767};
void pr4(s32*,u32,const s32*);void pr8(s32*,u32,const s32*);u32 rice17(const u8*,u32,s32*,u32,u32,u32,u32,u32);
#endif
#define SGN(v) (((v)>0)-((v)<0))
static void predict(s32*o,u32 n,s32*c,u32 m,u32 q,u32 size){  /* in place */
    u32 i,j,sh=32-size;s32 rnd=q?1<<(q-1):0;
    if(!m)return;
    if(m==31){for(i=1;i<n;i++)o[i]=sx((u32)(o[i-1]+o[i]),size);return;}
    for(i=1;i<=m&&i<n;i++)o[i]=sx((u32)(o[i-1]+o[i]),size);
#ifdef AIRPLAY
    if((m==4||m==8)&&q==9&&size==17){if(i<n){if(m==4)pr4(o+i,n-i,c);else pr8(o+i,n-i,c);}return;}
#endif
#ifndef AIRPLAY
    if(m==4){                                              /* the usual length, step by step */
        s32 c0=c[0],c1=c[1],c2=c[2],c3=c[3];
        for(;i<n;i++){
            s32 b=o[i-5],r=o[i],v0=o[i-1]-b,v1=o[i-2]-b,v2=o[i-3]-b,v3=o[i-4]-b,g;
            o[i]=(s32)((u32)(((rnd+v0*c0+v1*c1+v2*c2+v3*c3)>>q)+b+r)<<sh)>>sh;
            if(r>0){g=SGN(v3);c3+=g;r-=(v3*g)>>q;if(r>0){g=SGN(v2);c2+=g;r-=((v2*g)>>q)*2;if(r>0){g=SGN(v1);c1+=g;r-=((v1*g)>>q)*3;if(r>0)c0+=SGN(v0);}}}
            else if(r<0){g=SGN(v3);c3-=g;r-=(-v3*g)>>q;if(r<0){g=SGN(v2);c2-=g;r-=((-v2*g)>>q)*2;if(r<0){g=SGN(v1);c1-=g;r-=((-v1*g)>>q)*3;if(r<0)c0-=SGN(v0);}}}
        }
        return;
    }
#endif
    for(;i<n;i++){
        s32 b=o[i-m-1],s=rnd,r=o[i],v,g;const s32*p=o+i-1;
        for(j=0;j<m;j++)s+=(p[-(s32)j]-b)*c[j];
        o[i]=(s32)((u32)((s>>q)+b+r)<<sh)>>sh;
        if(r>0)for(j=m;j--&&r>0;){v=b-p[-(s32)j];g=SGN(v);c[j]-=g;r-=((v*g)>>q)*(s32)(m-j);}
        else if(r<0)for(j=m;j--&&r<0;){v=b-p[-(s32)j];g=-SGN(v);c[j]-=g;r-=((v*g)>>q)*(s32)(m-j);}
    }
}
/* d = frame of n bytes, readable for 32 bytes behind it; f = parameters of the stream (mb, pb, kb); w = 2 * 352 words, then 64 for the coefficients. Result: left << 16 | right. Returns the number of samples, 0 = damaged */
u32 alac(const u8*d,u32 n,const u32*f,s32*w,u32*out){
    u32 ch,has,wb,raw,k=AMAX,i,c,sh,size,q[2],rm[2],m[2],end=n*8;s32 lw,*x=w,*y=w+AMAX,*cf=w+2*AMAX;BR b;
    b.p=b.d=d;b.acc=0;b.n=0;
    if(n<8)return 0;
    ch=get(&b,3)+1;get(&b,16);has=get(&b,1);wb=get(&b,2);raw=get(&b,1);if(has)k=get(&b,32);
    if(ch>2||wb||!k||k>AMAX)return 0;
    if(raw){
        if(used(&b)+k*ch*16>end)return 0;
        for(i=0;i<k;i++){u32 l=get(&b,16),r=ch>1?get(&b,16):l;out[i]=l<<16|r;}
        return k;
    }
    size=15+ch;sh=get(&b,8);lw=sx(get(&b,8),8);
    if(sh>31)return 0;
    for(c=0;c<ch;c++){if(get(&b,4))return 0;q[c]=get(&b,4);rm[c]=get(&b,3);m[c]=get(&b,5);if(used(&b)+m[c]*16>end)return 0;for(i=0;i<m[c];i++)cf[32*c+i]=sx(get(&b,16),16);}
#ifdef AIRPLAY
    if(ch==2){
        u32 pos=used(&b);
        for(c=0;c<2;c++)if(!(pos=rice17(d,pos,w+AMAX*c,k,f[0],rm[c]*(f[1]>>2),f[2],end)))return 0;
    }else
#endif
    for(c=0;c<ch;c++)if(!rice(&b,w+AMAX*c,k,size,f[0],rm[c]*(f[1]>>2),f[2],end))return 0;
    for(c=0;c<ch;c++)predict(w+AMAX*c,k,cf+32*c,m[c],q[c],size);
    if(ch==1)for(i=0;i<k;i++)out[i]=(u32)x[i]<<16|((u32)x[i]&0xffff);
    else if(!lw)for(i=0;i<k;i++)out[i]=(u32)x[i]<<16|((u32)y[i]&0xffff);
    else for(i=0;i<k;i++){s32 r=x[i]-((y[i]*lw)>>sh);out[i]=(u32)(r+y[i])<<16|((u32)r&0xffff);}
    return k;
}
