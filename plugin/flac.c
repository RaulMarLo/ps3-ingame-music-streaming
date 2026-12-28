/* FLAC decoder, integer only. One frame is decoded completely into the work area before anything is played; bytes come from the stream thread's buffer. */
#include "plat.h"
#include "stream.h"
#ifdef MEASURE
#include "meas.h"
#endif
u32 f_st=FL_MAX,f_bs,f_rate,f_ch,f_bits,f_max,f_pos;u64 f_total;       /* stream info; f_pos = first sample of the last frame */
static u64 acc;static u32 nb,pad,over;static s32 pe;      /* bit cache, left aligned; pad: the data ended (pe = why), 1000 zero bits follow; over: they were used */
static s32 co[32];
#define BAD(n) (pad&&(over||(n)<1000))
static void fill(void){                                    /* afterwards at least 33 bits */
    if(pad){over=1;nb+=1000;return;}
    while(nb<=32){
        if(sn-sp<4&&(pe=more())<=0){
            while(sn-sp&&nb<=56){acc|=(u64)(u8)sbuf[sp++]<<(56-nb);nb+=8;}
            pad=1;nb+=1000;return;
        }
        if(sn-sp>=4){acc|=(u64)*(u32*)(sbuf+sp)<<(32-nb);sp+=4;nb+=32;}
    }
}
static u32 get(u32 n){u32 v;if(!n)return 0;if(nb<33)fill();v=(u32)(acc>>(64-n));acc=n<64?acc<<n:0;nb-=n;return v;}   /* n <= 32 */
static s32 gets_(u32 n){u32 v;if(!n)return 0;v=get(n);return (s32)(v<<(32-n))>>(32-n);}
void flac_sync(void){acc=0;nb=pad=over=0;pe=0;}
/* bytes that are read ahead in the bit cache */
u32 flac_ahead(void){return(pad?nb-1000:nb)>>3;}
#ifdef AIRPLAY
__attribute__((minsize))                                /* once per song */
#endif
s32 flac_head(void){                                       /* behind "fLaC": 0 ok, else as need() */
    u32 last=0,k=0;s32 r;
    while(!last){
        u32 t,n;const u8*p;
        if((r=need(4)))return r;
        p=(const u8*)sbuf+sp;last=p[0]>>7;t=p[0]&127;n=(u32)p[1]<<16|(u32)p[2]<<8|p[3];sp+=4;
        if(!k){
            if(t||n<34)return -3;
            if((r=need(34)))return r;
            p=(const u8*)sbuf+sp;f_max=(u32)p[2]<<8|p[3];f_rate=(u32)p[10]<<12|(u32)p[11]<<4|p[12]>>4;f_ch=(p[12]>>1&7)+1;f_bits=((u32)(p[12]&1)<<4|p[13]>>4)+1;
            f_total=(u64)(p[13]&15)<<32|(u32)p[14]<<24|(u32)p[15]<<16|(u32)p[16]<<8|p[17];
#ifdef MEASURE
{u32 i;for(i=0;i<4;i++)q_ref[i]=(u32)p[18+4*i]<<24|(u32)p[19+4*i]<<16|(u32)p[20+4*i]<<8|p[21+4*i];}
#endif

        }
        k=1;
        while(n){u32 m=sn-sp;if(m>n)m=n;sp+=m;n-=m;if(n&&(r=more())<=0)return r==-2?-2:-1;}
    }
    if(f_max<16||f_max>FL_MAX||f_ch>2||f_bits<8||f_bits>24||f_rate<8000||f_rate>192000)return -3;
    flac_sync();return 0;
}
static u32 crc8(u32 c,u32 b){u32 i;c^=b;for(i=0;i<8;i++)c=(c<<1)^(c&128?0x107:0);return c&255;}
static u32 hb(u32*c){u32 v=get(8);*c=crc8(*c,v);return v;}
/* frame header; 0 = this is none */
static u32 header(u32 b0,u32 b1,u32*asg,u32*bps){
    u32 c=crc8(crc8(0,b0),b1),v,bc,rc,sc,n,i;u64 num;
    if(b0!=0xff||(b1&0xfe)!=0xf8)return 0;
    v=hb(&c);bc=v>>4;rc=v&15;v=hb(&c);*asg=v>>4;sc=v>>1&7;
    if(!bc||rc==15||(v&1)||*asg>10||sc==3)return 0;
    v=hb(&c);n=0;while(n<8&&v<<n&128)n++;                  /* frame or sample number, UTF-8 style */
    if(n==1||n>7)return 0;
    num=n?v&(127u>>n):v;for(i=1;i<n;i++){v=hb(&c);if((v&0xc0)!=0x80)return 0;num=num<<6|(v&63);}
    if(bc==1)f_bs=192;else if(bc<6)f_bs=576u<<(bc-2);else if(bc==6)f_bs=hb(&c)+1;else if(bc==7){f_bs=hb(&c)<<8;f_bs=(f_bs|hb(&c))+1;}else f_bs=256u<<(bc-8);
    if(rc==12)hb(&c);else if(rc>12){hb(&c);hb(&c);}
    if(get(8)!=c||BAD(nb))return 0;
    *bps=sc==0?f_bits:sc==1?8:sc==2?12:sc==4?16:sc==5?20:sc==6?24:32;
    if(f_bs>f_max||*bps!=f_bits||(*asg<8?*asg+1:2)!=f_ch)return 0;
    f_pos=b1&1?(u32)num:(u32)num*f_max;
    return 1;
}
static u32 residual(s32*x,u32 bs,u32 ord){
    u32 m=get(2),po=get(4),pb=m?5:4,esc=m?31:15,k,i=ord,end;
    if(m>1||(bs>>po)<<po!=bs||bs>>po<ord)return 0;
    for(k=0;k<1u<<po;k++){
        u32 p=get(pb);end=(k+1)*(bs>>po);
        if(p==esc){p=get(5);for(;i<end;i++)x[i]=gets_(p);if(BAD(nb))return 0;continue;}
        {u64 a=acc;u32 n=nb;                               /* bit cache in registers */
        for(;i<end;i++){
            u32 q=0,v;
            if(n<33){acc=a;nb=n;fill();a=acc;n=nb;if(over)return 0;}
            while(!(a>>63)){
                a<<=1;q++;n--;
                if(!n){acc=0;nb=0;fill();a=acc;n=nb;if(over||q>1u<<26)return 0;}
            }
            a<<=1;n--;
            if(n<p){acc=a;nb=n;fill();a=acc;n=nb;if(over)return 0;}
            v=q<<p;if(p){v|=(u32)(a>>(64-p));a<<=p;n-=p;}
            x[i]=(s32)(v>>1)^-(s32)(v&1);
        }
        acc=a;nb=n;}
    }
    return 1;
}
static u32 subframe(s32*x,u32 bs,u32 bps){
    u32 t,w=0,i,ord;
    if(get(1))return 0;
    t=get(6);if(get(1)){w=1;while(!get(1)){w++;if(w>=bps||over)return 0;}}
    if(w>=bps)return 0;
    bps-=w;
    if(t==0){s32 v=gets_(bps);for(i=0;i<bs;i++)x[i]=v;}
    else if(t==1){for(i=0;i<bs;i++)x[i]=gets_(bps);}
    else if(t>=8&&t<=12){
        ord=t-8;if(ord>bs)return 0;
        for(i=0;i<ord;i++)x[i]=gets_(bps);
        if(!residual(x,bs,ord))return 0;
        if(ord==1)for(;i<bs;i++)x[i]+=x[i-1];
        else if(ord==2)for(;i<bs;i++)x[i]+=2*x[i-1]-x[i-2];
        else if(ord==3)for(;i<bs;i++)x[i]+=3*x[i-1]-3*x[i-2]+x[i-3];
        else if(ord==4)for(;i<bs;i++)x[i]+=4*x[i-1]-6*x[i-2]+4*x[i-3]-x[i-4];
    }else if(t>=32){
        u32 pr;s32 sh;
        ord=t-31;if(ord>bs)return 0;
        for(i=0;i<ord;i++)x[i]=gets_(bps);
        pr=get(4)+1;if(pr==16)return 0;
        sh=gets_(5);if(sh<0)return 0;
        for(i=0;i<ord;i++)co[i]=gets_(pr);
        if(!residual(x,bs,ord))return 0;
        if(bs>ord)flpc(x+ord,bs-ord,co,ord,(u32)sh);
    }else return 0;
    if(w)for(i=0;i<bs;i++)x[i]=(s32)((u32)x[i]<<w);
    return !BAD(nb);
}
/* 1 = one frame decoded, 0 = end, -1 = connection broken, -2 = command, -3 = not FLAC any more. find: search for the next frame first */
s32 flac_frame(u32 work,u32 find){
    u32 asg,bps,i,b0,b1,tries=0;s32*l=(s32*)P(work),*r=(s32*)P(work+f_st*4);
    b0=get(8);b1=get(8);
    while(!header(b0,b1,&asg,&bps)){
        if(BAD(nb))return pe;
        if(!find||++tries>200000)return -3;
        if(nb&7){acc<<=nb&7;nb&=~7u;}
        do{b0=b1;b1=get(8);}while(!(b0==0xff&&(b1&0xfe)==0xf8)&&!BAD(nb)&&++tries<200000);
    }
    if(!subframe(l,f_bs,bps+(asg==9))||(f_ch>1&&!subframe(r,f_bs,bps+(asg==8||asg==10))))return BAD(nb)?pe:-3;
    i=nb&7;if(i){acc<<=i;nb-=i;}
    get(16);if(BAD(nb))return pe;
    if(asg==8)for(i=0;i<f_bs;i++)r[i]=l[i]-r[i];
    else if(asg==9)for(i=0;i<f_bs;i++)l[i]+=r[i];
    else if(asg==10)for(i=0;i<f_bs;i++){s32 m=l[i],d=r[i];m=(s32)((u32)m<<1)|(d&1);l[i]=(m+d)>>1;r[i]=(m-d)>>1;}
    return 1;
}
