/* AirPlay: answer to the Apple-Challenge (RSA 2048, padding type 1), key of a session (RSA OAEP, SHA-1), AES-128-CBC. Models with the same results: ../airplay/apcrypt.py */
#include "plat.h"
#include "air.h"
#include "airkey.h"
#ifdef AIRPLAY
#define AT                                                 /* also used by airasm.py */
#else
#define AT static
#endif
#include "airtab.h"
/* r = a * b / 2^1024 mod m; a, b < 2^1024 with a * b < 2^1024 * m */
static void mm(u32*r,const u32*a,const u32*b,const u32*m,u32 mi){
    u32 t[34],i,j,k;u64 c,d;
    for(i=0;i<34;i++)((volatile u32*)t)[i]=0;
    for(i=0;i<32;i++){
        u64 x=a[i];c=0;for(j=0;j<32;j++){c+=x*b[j]+t[j];t[j]=(u32)c;c>>=32;}
        c+=t[32];t[32]=(u32)c;t[33]=(u32)(c>>32);
        k=t[0]*mi;d=((u64)k*m[0]+t[0])>>32;for(j=1;j<32;j++){d+=(u64)k*m[j]+t[j];t[j-1]=(u32)d;d>>=32;}
        d+=t[32];t[31]=(u32)d;t[32]=t[33]+(u32)(d>>32);
    }
    k=t[32];if(!k){k=1;for(i=32;i--;)if(t[i]!=m[i]){k=t[i]>m[i];break;}}
    c=1;for(i=0;i<32;i++){c+=(u64)t[i]+(k?~m[i]:0xffffffffu);((volatile u32*)r)[i]=(u32)c;c>>=32;}
}
/* (hi * 2^1024 + lo)^e mod m */
static void power(u32*r,const u32*lo,const u32*hi,const u32*e,const u32*m,const u32*rr,u32 mi){
    u32 x[32],y[32];s32 i;u64 c=0;u32 k;
    mm(x,lo,rr,m,mi);mm(y,hi,rr,m,mi);mm(y,y,rr,m,mi);
    for(i=0;i<32;i++){c+=(u64)x[i]+y[i];x[i]=(u32)c;c>>=32;}
    k=(u32)c;if(!k){k=1;for(i=31;i>=0;i--)if(x[i]!=m[i]){k=x[i]>m[i];break;}}
    if(k){c=1;for(i=0;i<32;i++){c+=(u64)x[i]+(~m[i]);x[i]=(u32)c;c>>=32;}}
    for(i=0;i<32;i++)((volatile u32*)y)[i]=x[i];
    for(i=1022;i>=0;i--)if(e[(i+1)>>5]>>((i+1)&31))break;   /* highest bit of the exponent = i + 1 */
    for(;i>=0;i--){mm(x,x,x,m,mi);if(e[i>>5]>>(i&31)&1)mm(x,x,y,m,mi);}
    for(i=0;i<32;i++)((volatile u32*)y)[i]=i==0;
    mm(r,x,y,m,mi);
}
/* 256 bytes, highest first, in place */
void rsa(u8*b){
    u32 lo[32],hi[32],a[32],q[32],i,j;u64 c;
    for(i=0;i<32;i++){const volatile u8*p=b+252-4*i;lo[i]=(u32)p[0]<<24|(u32)p[1]<<16|(u32)p[2]<<8|p[3];p-=128;hi[i]=(u32)p[0]<<24|(u32)p[1]<<16|(u32)p[2]<<8|p[3];}
    power(a,lo,hi,KDP,KP,KRP,KPI);power(q,lo,hi,KDQ,KQ,KRQ,KQI0);
    /* h = (a - q) * qi mod p: a - q + 2p is positive, then taken down below p */
    c=0;{u32 bor=1;for(i=0;i<32;i++){c=(u64)a[i]+(~q[i])+bor;lo[i]=(u32)c;bor=(u32)(c>>32);}
     while(!bor){c=0;for(i=0;i<32;i++){c+=(u64)lo[i]+KP[i];lo[i]=(u32)c;c>>=32;}bor=(u32)c;}}
    mm(lo,lo,KRP,KP,KPI);mm(lo,lo,KQI,KP,KPI);
    for(i=0;i<32;i++){((volatile u32*)hi)[i]=0;}
    {u32 t[64];for(i=0;i<64;i++)((volatile u32*)t)[i]=i<32?q[i]:0;
     for(i=0;i<32;i++){c=0;for(j=0;j<32;j++){c+=(u64)lo[i]*KQ[j]+t[i+j];t[i+j]=(u32)c;c>>=32;}for(j=i+32;c;j++){c+=t[j];t[j]=(u32)c;c>>=32;}}
     for(i=0;i<256;i++)((volatile u8*)b)[255-i]=(u8)(t[i>>2]>>(8*(i&3)));}
}
#define rol(x,n) ((x)<<(n)|(x)>>(32-(n)))
/* SHA-1 of n < 248 bytes; in = 256-byte work buffer that starts with them */
static void sha1(u8*in,u32 n,u8*o){
    u32 h[5],w[16],i,k,z=(n+72)/64*64;
    h[0]=0x67452301u;h[1]=0xefcdab89u;h[2]=0x98badcfeu;h[3]=0x10325476u;h[4]=0xc3d2e1f0u;
    ((volatile u8*)in)[n]=128;for(i=n+1;i<z;i++)((volatile u8*)in)[i]=0;
    in[z-1]=(u8)(n<<3);in[z-2]=(u8)(n>>5);
    for(k=0;k<z;k+=64){
        u32 a=h[0],b=h[1],c=h[2],d=h[3],e=h[4];
        for(i=0;i<80;i++){
            u32 f,x;
            if(i<16){const volatile u8*p=in+k+4*i;x=(u32)p[0]<<24|(u32)p[1]<<16|(u32)p[2]<<8|p[3];}
            else x=rol(w[(i+13)&15]^w[(i+8)&15]^w[(i+2)&15]^w[i&15],1);
            w[i&15]=x;
            if(i<20)f=((b&c)|(~b&d))+0x5a827999u;else if(i<40)f=(b^c^d)+0x6ed9eba1u;else if(i<60)f=((b&c)|(b&d)|(c&d))+0x8f1bbcdcu;else f=(b^c^d)+0xca62c1d6u;
            x+=rol(a,5)+f+e;e=d;d=c;c=rol(b,30);b=a;a=x;
        }
        h[0]+=a;h[1]+=b;h[2]+=c;h[3]+=d;h[4]+=e;
    }
    for(i=0;i<20;i++)((volatile u8*)o)[i]=(u8)(h[i>>2]>>(24-8*(i&3)));
}
/* x[0..n) ^= MGF1(seed) */
static void mask(u8*x,u32 n,const u8*seed,u32 sn,u8*w){
    u32 c,i,k;u8 d[20];
    for(c=0,i=0;i<n;c++){for(k=0;k<sn;k++)((volatile u8*)w)[k]=seed[k];for(k=0;k<4;k++)((volatile u8*)w)[sn+k]=k==3?(u8)c:0;sha1(w,sn+4,d);for(k=0;k<20&&i<n;k++)x[i++]^=d[k];}
}
/* session key out of its RSA packet (256 bytes); w = 384 bytes of work space. 1 = ok */
u32 air_key(u8*b,u8*key,u8*w){
    u32 i,bad;u8 l[20];
    rsa(b);mask(b+1,20,b+21,235,w);mask(b+21,235,b+1,20,w);
    sha1(w,0,l);bad=b[0];for(i=0;i<20;i++)bad|=l[i]^b[21+i];
    for(i=41;i<256&&!b[i];i++);
    if(bad||i!=239||b[i]!=1)return 0;                      /* 1 + 16 bytes at the end */
    for(i=0;i<16;i++)((volatile u8*)key)[i]=b[240+i];
    return 1;
}
/* n <= 32 bytes -> 256 bytes of signature in b */
void air_sign(u8*b){u32 i;for(i=0;i<224;i++)((volatile u8*)b)[i]=i==0||i==223?0:i==1?1:0xff;rsa(b);}   /* the 32 bytes to sign are already at b + 224 */
/* ---- AES-128, decryption only */
#define ror(x,n) ((x)>>(n)|(x)<<(32-(n)))
static u32 mix(u32 x){return TD[SF[x>>24]]^ror(TD[SF[x>>16&255]],8)^ror(TD[SF[x>>8&255]],16)^ror(TD[SF[x&255]],24);}
void aes_key(u32*k,const u8*key){                          /* k[44], in the order of use */
    u32 w[44],i,r=1;
    for(i=0;i<4;i++){const volatile u8*p=key+4*i;w[i]=(u32)p[0]<<24|(u32)p[1]<<16|(u32)p[2]<<8|p[3];}
    for(;i<44;i++){u32 t=w[i-1];if(!(i&3)){t=(u32)SF[t>>16&255]<<24|(u32)SF[t>>8&255]<<16|(u32)SF[t&255]<<8|SF[t>>24];t^=r<<24;r=r<<1^(r&128?0x11b:0);}w[i]=w[i-4]^t;}
    for(i=0;i<44;i++){u32 x=w[40-(i&~3u)+(i&3)];k[i]=i<4||i>=40?x:mix(x);}
}
#ifndef AIRPLAY                                            /* PS3: airasm.py */
/* n = whole blocks; d is 4-byte aligned */
void aes_cbc(const u32*k,const u32*iv,u32*d,u32 n){
    u32 a=iv[0],b=iv[1],c=iv[2],e=iv[3];
    for(;n;n--,d+=4){
        u32 p=d[0],q=d[1],r=d[2],s=d[3],w=p^k[0],x=q^k[1],y=r^k[2],z=s^k[3],i;
        for(i=4;i<40;i+=4){
            u32 w1=TD[w>>24]^ror(TD[z>>16&255],8)^ror(TD[y>>8&255],16)^ror(TD[x&255],24)^k[i],x1=TD[x>>24]^ror(TD[w>>16&255],8)^ror(TD[z>>8&255],16)^ror(TD[y&255],24)^k[i+1],
                y1=TD[y>>24]^ror(TD[x>>16&255],8)^ror(TD[w>>8&255],16)^ror(TD[z&255],24)^k[i+2],z1=TD[z>>24]^ror(TD[y>>16&255],8)^ror(TD[x>>8&255],16)^ror(TD[w&255],24)^k[i+3];
            w=w1;x=x1;y=y1;z=z1;
        }
        #define LAST(g,h,m,o) ((u32)IB[g>>24]<<24|(u32)IB[h>>16&255]<<16|(u32)IB[m>>8&255]<<8|IB[o&255])
        d[0]=LAST(w,z,y,x)^k[40]^a;d[1]=LAST(x,w,z,y)^k[41]^b;d[2]=LAST(y,x,w,z)^k[42]^c;d[3]=LAST(z,y,x,w)^k[43]^e;
        a=p;b=q;c=r;e=s;
    }
}
#endif
