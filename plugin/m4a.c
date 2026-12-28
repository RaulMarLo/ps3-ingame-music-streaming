/* .m4a / .aac files: finds the AAC track, feeds the decoder block by block, jumps to a time with the size table of the file */
#include "plat.h"
#include "stream.h"
#include "aac.h"
u32 m_kind,m_sri,m_prime;                                  /* kind: 1 = m4a, 2 = raw AAC with headers (ADTS); prime: the next block only warms up the decoder */
static u32 m_ts,m_dur,m_n,m_fix,m_frag;static u64 m_co,m_tab;u64 m_pos,m_end;
static const u32 SR[13]={96000,88200,64000,48000,44100,32000,24000,22050,16000,12000,11025,8000,7350};
static u32 be(u32 o){const u8*p=(const u8*)sbuf+sp+o;return(u32)p[0]<<24|(u32)p[1]<<16|(u32)p[2]<<8|p[3];}
static u64 at(void){return s_pos()-(sn-sp);}
static s32 pass(u64 n){                                    /* skip; a big part by a new request */
    s32 r;if(n>0x20000)return s_open(at()+n);
    while(n){u32 k=sn-sp;if(k>n)k=(u32)n;sp+=k;n-=k;if(n&&(r=more())<=0){if(r!=-2)g_err=E_FORMAT;return r==-2?-2:-1;}}
    return 0;
}
static u32 dlen(const u8*p,u32*i,u32 n){u32 v=0,k;for(k=0;k<4&&*i<n;k++){u8 c=p[(*i)++];v=v<<7|(c&127);if(!(c&128))break;}return v;}
static u32 bits(const u8*p,u32*o,u32 n){u32 v=0;while(n--){v=v<<1|(p[*o>>3]>>(7-(*o&7))&1);++*o;}return v;}
static u32 config(const u8*p,u32 n){                       /* sample description -> decoder settings; 1 = AAC LC */
    u32 i,o=0,t,s;
    for(i=0;i+4<n&&!(p[i]=='e'&&p[i+1]=='s'&&p[i+2]=='d'&&p[i+3]=='s');i++);
    i+=8;if(i+8>n)return 0;
    if(p[i]==3){i++;dlen(p,&i,n);t=i+2<n?p[i+2]:0;i+=3;if(t&128)i+=2;if(t&64)i+=1+(i<n?p[i]:0);if(t&32)i+=2;}
    if(i>=n||p[i]!=4)return 0;
    i++;dlen(p,&i,n);i+=13;if(i>=n||p[i]!=5)return 0;
    i++;if(dlen(p,&i,n)<2||i+8>n)return 0;
    p+=i;t=bits(p,&o,5);s=bits(p,&o,4);if(s==15)return 0;
    bits(p,&o,4);if(t==5||t==29){if(bits(p,&o,4)==15)bits(p,&o,24);t=bits(p,&o,5);}    /* HE-AAC: only its LC part is played */
    if(t!=2||s>12||bits(p,&o,1))return 0;
    m_sri=s;return 1;
}
/* reads boxes up to the sound data. 0 = ok; want = 1: only the next data part of a fragmented file */
static s32 boxes(u32 want){
    u32 have=want,sel=0,ts=0,du=0;s32 r;u64 md=0,me=0,moov=0;
    for(;;){
        u32 t,hl=8;u64 z,p=at();
        if(have&&!want&&md&&p>=moov){if(m_co>=md&&m_co<me)md=m_co;m_pos=md;m_end=me;return s_open(md);}
        if((r=need(8)))return r;
        z=be(0);t=be(4);if(z==1){if((r=need(16)))return r;z=(u64)be(8)<<32|be(12);hl=16;}
        if(!z)z=s_len()>p?s_len()-p:~0ull>>2;
        if(z<hl||z>1ull<<40){g_err=E_FORMAT;return -1;}
        if(t==0x6d646174){                                 /* mdat */
            u64 a=p+hl,e=p+z;if(s_len()&&e>s_len())e=s_len();
            if(!have){md=a;me=e;if((r=s_open(p+z)))return r;continue;}
            if(!want&&m_co>a&&m_co<e)a=m_co;
            sp+=hl;if((r=pass(a-p-hl)))return r;
            m_pos=a;m_end=e;return 0;
        }
        if(t==0x6d6f6f76)moov=p+z;                         /* moov */
        if(t==0x7472616b)sel=0;                            /* trak */
        if(!want&&(t==0x6d6f6f76||t==0x7472616b||t==0x6d646961||t==0x6d696e66||t==0x7374626c)){sp+=hl;continue;}   /* moov trak mdia minf stbl: look inside */
        if(!want){
            if(t==0x6d766578)m_frag=1;                     /* mvex */
            if(t==0x6d646864&&z>=32){                      /* mdhd */
                if((r=need(40)))return r;
                if(sbuf[sp+8]==1){ts=be(28);du=be(36);}else{ts=be(20);du=be(24);}
            }
            if(t==0x73747364&&!have){                      /* stsd */
                if(z<60||z>4096||(r=need((u32)z))){if(z<60||z>4096){g_err=E_FORMAT;r=-1;}return r;}
                g_errarg=be(20);
                if(be(20)==0x6d703461){if(!config((const u8*)sbuf+sp,(u32)z)){g_err=E_FORMAT;return -1;}have=sel=1;m_ts=ts;m_dur=du;g_errarg=0;}
            }
            if(sel&&t==0x7374737a&&z>=20){if((r=need(20)))return r;m_fix=be(12);m_n=be(16);m_tab=p+20;}      /* stsz */
            if(sel&&(t==0x7374636f||t==0x636f3634)&&z>=20){if((r=need(24)))return r;if(be(12))m_co=t==0x7374636f?be(16):(u64)be(16)<<32|be(20);}   /* stco co64 */
        }
        if((r=pass(z)))return r;
    }
}
u32 m_rate(void){return SR[m_sri];}
u32 m_ms(void){return m_ts?(u32)((u64)m_dur*1000/m_ts):0;}
s32 m_head(void){                                          /* 0 = ok, the stream stands at the first block */
    s32 r;const u8*p=(const u8*)sbuf+sp;
    m_ts=m_dur=m_n=m_fix=m_frag=m_prime=0;m_co=m_tab=0;
    if(p[0]==0xff){m_kind=2;m_sri=p[2]>>2&15;if(p[2]>>6!=1||m_sri>12){g_err=E_FORMAT;return -1;}m_pos=at();m_end=s_len();return 0;}
    m_kind=1;if((r=boxes(0)))return r;
    if(m_n&&!m_tab)m_n=0;
    return 0;
}
/* 1 = a block of 1024 samples is decoded, 0 = end, -1 = connection broken, -2 = command, -3 = not AAC any more */
s32 m_next(void){
    u32 n,h=0,l=0,c,used,bad=0,end;s32 r;u64 p;
again:
    p=at();
    if(m_end&&p>=m_end){
        if(!m_frag||m_kind==2||(s_len()&&p>=s_len()))return 0;
        r=boxes(1);if(r==-2)return -2;
        if(r){r=s_len()&&s_pos()<s_len()?-1:0;g_err=0;g_errarg=0;return r;}
        goto again;
    }
    end=0;while(sn-sp<1600&&!(m_end&&p+(sn-sp)>=m_end)){r=more();if(r==-2)return -2;if(r<=0){if(r<0||m_end)return -1;end=1;break;}}
    n=sn-sp;if(m_end&&p+n>m_end)n=(u32)(m_end-p);
    if(!n)return 0;
    if(m_kind==2){
        const u8*q=(const u8*)sbuf+sp;
        if(n<9)return 0;
        l=(u32)(q[3]&3)<<11|(u32)q[4]<<3|q[5]>>5;h=q[1]&1?7:9;
        if(q[0]!=0xff||(q[1]&0xf6)!=0xf0||(q[2]>>2&15)!=m_sri||l<=h||l>1600+h||(q[6]&3)){sp++;if(++bad>20000)return -3;goto again;}
        if(l>n)return 0;
        n=l;
    }
    c=aac_block((const u8*)sbuf+sp+h,n-h,&used);
    if(!c){if(m_kind==2){sp++;if(++bad>20000)return -3;goto again;}return end||(m_end&&p+n>=m_end&&n<64)?0:-3;}
    sp+=m_kind==2?l:used;f_ch=c;f_bs=1024;f_bits=16;return 1;
}
/* to a time: 0 = the stream stands before the block; *ms = the time that it will be */
s32 m_seek(u32*ms){
    u64 a=0;u32 f=(u32)((u64)*ms*SR[m_sri]/1024000),i,g;s32 r;
    m_prime=0;
    if(m_kind==2||m_frag||!m_n||!f){*ms=0;if(m_frag)return -9;return s_open(m_pos);}
    if(f>=m_n)f=m_n-1;
    g=f?f-1:0;
    if(m_fix)a=(u64)g*m_fix;else{if((r=s_open(m_tab)))return r;for(i=0;i<g;i++){if((r=need(4)))return r;a+=be(0);sp+=4;}}
    if(m_pos+a>=m_end){g_err=E_FORMAT;return -1;}
    m_prime=f>0;*ms=(u32)((u64)f*1024000/SR[m_sri]);return s_open(m_pos+a);
}
