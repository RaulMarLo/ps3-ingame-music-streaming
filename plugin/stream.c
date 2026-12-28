/* stream thread (below the game's threads): fetches the track over HTTP, unpacks WAV / L16, converts to 48 kHz, fills the ring */
#include "plat.h"
#include "stream.h"
#include "aac.h"
#ifdef AIRPLAY
#include "rsr32.h"
#define NT 32u
const u8 FP[64] __attribute__((aligned(16)))={0,1,4,5,8,9,12,13,16,17,20,21,24,25,28,29,2,3,6,7,10,11,14,15,18,19,22,23,26,27,30,31,
    0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,14,15,12,13,10,11,8,9,6,7,4,5,2,3,0,1};   /* left / right samples; coefficients forwards / backwards */
u32 FM[8] __attribute__((aligned(16)));                   /* highest (8 x) and lowest sample since the last look */
u64 fir(u32,const u32*,const s16*,u32,u32);
#elif defined(ROOM)
#define NT 16u
#include "rsr.h"
#else
#define NT 16u
#include "rs.h"
#endif
#ifdef MEASURE
#include "meas.h"
#endif
#define WN 1040
#ifdef AIRPLAY
extern volatile s32 ap_adj;volatile u32 ap_cut,ap_peak;     /* conversion: runs with a sample at the limit, loudest sample */
#endif
volatile u32 g_stop,tstate,cmd,cmd_arg,g_err,g_errarg,base_ms,dur_ms,g_reconn,s_ended;
char uri[1024],g_host[64];
char sbuf[SB_N] __attribute__((aligned(8)));u32 sn,sp;static u32 chunk;
static char loc[2048],lasth[128];static u32 have_loc,lastip;   /* where the server sent us (301, 302 ..) */
static u32 W[WN],wn,ipos,ph,skipf,headok;                               /* input frames, left << 16 | right */
static s32 sock=-1;static u64 fpos,flen,dpos,dend;         /* file position of the next recv; data range of the samples */
static u32 fmt_be,bits,chans,rate,fb,raw,flac,aac,bl_i,bl_n;    /* bl: decoded FLAC block, next and number of samples */
static char req[2560];
#ifdef AIRPLAY
volatile u32 s_wait;                                      /* a game starts or ends, the track goes on by itself: controllers see "paused" */
#define SWAIT(x) (s_wait=(x))
volatile u32 g_len;static u32 live,adts;                  /* g_len: the phone named a length; live: a stream without length or end, there is only "now" */
#else
#define SWAIT(x) ((void)0)
#define live 0u
#endif
static u32 p_go;                                           /* was playing when it had to stop: goes on by itself */
static u32 mem_free(void){u32 m[2];m[0]=m[1]=0;return lv2(352,(u64)m,0,0,0)?0:m[1];}
static void ring_free(void){
    r_hold=1;hw_sync();while(r_in)msleep(1);
    if(r_addr){lv2(349,r_addr,0,0,0);r_addr=0;}
}
static void ring_flush(void){r_hold=1;hw_sync();while(r_in)msleep(1);r_wr=r_rd=0;r_eof=0;r_need=1;hw_sync();if(r_addr)r_hold=0;}
#ifdef SYNC
extern volatile u32 ap_on;static u32 av_an=38;                                      /* AirPlay packets that can wait: 168 = enough to play when the phone wants it */
#endif
static s32 ring_get(void){                                 /* 128 KB = 0.7 s; less when the XMB is short of memory: 400 KB always stay free */
    u32 n,f=mem_free(),w=flac||aac?FL_MAX*8:0;            /* FLAC, AAC: 64 KB work area behind the ring */
    if(r_addr)return 0;
#ifdef SYNC
    av_an=38;
    if(ap_on){                                             /* 128 KB ring + 256 KB: in a game only from the XMB's background container, in the XMB only if 640 KB stay free; otherwise as without SYNC */
        u32 a=0,m[2];s32 id=(s32)vshContainer(4);m[0]=m[1]=0;
        if(a_mode?id>0&&!lv2(343,(u64)m,(u32)id,0,0)&&m[1]>=0x260000&&!lv2(350,0x60000,(u32)id,0x200,(u64)&a):f>=0x100000&&!lv2(348,0x60000,0x200,(u64)&a,0))
            if(a){r_cap=0x8000;r_addr=a;r_bg=a_mode!=0;av_an=168;return 0;}
    }
#endif
    if(a_mode){                                            /* in a game: 64 KB, and only if 448 KB stay free next to the port */
        u32 a=0,c=0x4000;
        s32 id=(s32)vshContainer(4);u32 m[2];              /* the XMB's background container: 3 MB, normally empty; nothing of ours in the small common pool */
        m[0]=m[1]=0;f_st=aac?1024:FL_MAX;
        if(id>0&&!lv2(343,(u64)m,(u32)id,0,0)&&m[1]>=0x20000+w+0x200000&&!lv2(350,0x20000+w,(u32)id,0x200,(u64)&a)&&a){r_cap=0x8000;r_addr=a;r_bg=1;return 0;}
        a=0;f_st=FL_MAX;if(aac||(flac&&f_max<=4096)){f_st=aac?1024:4096;c=0x2000;w=0;}   /* AAC, usual FLAC: 32 KB ring + 32 KB work */
        if(f<(64+64+448)*1024+w||lv2(348,0x10000+w,0x200,(u64)&a,0)||!a)return -1;
        r_cap=c;r_addr=a;r_bg=0;return 0;
    }
    f_st=aac?1024:FL_MAX;
    for(n=0x20000;n>=0x10000;n>>=1){
        u32 a=0;if(f<n+w+400*1024)continue;
        if(!lv2(348,n+w,0x200,(u64)&a,0)&&a){r_cap=n>>2;r_addr=a;r_bg=0;return 0;}
    }
    return -1;
}
/* commands: 0 = go on, 1 = leave the track (the command is still set) */
static s32 poll_cmd(void){
    u32 c=cmd;
    if(g_stop||g_park)return 1;
    if(!c)return 0;
    if(c==C_PAUSE){if(tstate==T_PLAY||tstate==T_TRANS){a_pause=1;tstate=T_PAUSE;}hw_sync();cmd=0;return 0;}
#ifdef AIRPLAY
    if(c==C_PLAY&&a_pause&&live){a_pause=0;cmd_arg=0;hw_sync();cmd=C_SEEK;return 1;}   /* after a pause: go on with what is on air now */
#endif
    if(c==C_PLAY){if(a_pause){a_pause=0;tstate=T_PLAY;}hw_sync();cmd=0;return 0;}
    return 1;
}
static s32 nap(u32 ms){msleep(ms);return poll_cmd();}
static void hang_up(void){if(sock>=0){nClose(sock);sock=-1;}}
static u32 in_n(void){return sn-sp;}
/* 1 = got bytes, 0 = end of the stream, -1 = broken, -2 = command */
s32 more(void){
    u32 t=0;s32 r;
    if(sock<0)return -1;
    if(sp){u32 i,n=sn-sp;for(i=0;i<n;i++)((volatile char*)sbuf)[i]=sbuf[sp+i];sn=n;sp=0;}
    if(sn>=SB_N-1)return 1;
    for(;;){
        if(poll_cmd())return -2;
        r=wait_fd(sock,POLLIN,50);
        if(r<0)return -1;
        if(r)break;
        if((t+=50)>=8000&&!a_pause)return -1;
    }
    r=nRecv(sock,sbuf+sn,SB_N-1-sn,DONTWAIT);
    if(r<0)return -1;
    sn+=(u32)r;fpos+=(u32)r;return r>0;
}
/* host name or address, port and path of an http address; 0 = ok */
static s32 where(const char*u,const char**host,u32*hl,u32*ip,u32*port,const char**path){
    u32 i;const char*p=u;
    for(i=0;i<8;i++){char c=u[i];if(c>='A'&&c<='Z')c+=32;if(c!="https://"[i])break;}
    if(i==8){g_err=E_HTTPS;return -1;}
    if(i<4||u[4]!=':'||u[5]!='/'||u[6]!='/'){g_err=E_URL;return -1;}
    p+=7;*host=p;while(*p&&*p!=':'&&*p!='/'&&*p!='?')p++;
    *hl=(u32)(p-*host);for(i=0;i<63&&i<*hl;i++)g_host[i]=(*host)[i];
    g_host[i]=0;
    if(parse_url(u,ip,port,path))return 0;
    *port=80;if(*p==':'){*port=num(++p);while(*p>='0'&&*p<='9')p++;}
    if(!*hl||*hl>127||!*port||*port>65535||(*p&&*p!='/'&&*p!='?')){g_err=E_URL;return -1;}
    *path=p;
    for(i=0;i<*hl&&lasth[i]==(*host)[i];i++);
    if(i==*hl&&!lasth[i]&&lastip){*ip=lastip;return 0;}
    lastip=0;*ip=dns(*host,*hl);if(poll_cmd())return -2;
    if(!*ip){g_err=E_DNS;return -1;}
    for(i=0;i<*hl;i++)lasth[i]=(*host)[i];
    lasth[i]=0;lastip=*ip;return 0;
}
/* 0 = the new address is in loc */
static s32 redirect(const char*host,u32 hl,u32 port){
    const char*v=hdr(sbuf,"location:");SB b;static char t[160];u32 i;
    if(!v)return -1;
    t[0]=0;
    if(v[0]=='/'){b.p=t;b.n=0;b.cap=sizeof t;b.over=0;ps(&b,v[1]=='/'?"http:":"http://");if(v[1]!='/'){for(i=0;i<hl;i++)pc(&b,host[i]);pc(&b,':');pd(&b,port);}}   /* host may point into loc: copy first */
    b.p=loc;b.n=0;b.cap=sizeof loc;b.over=0;loc[0]=0;ps(&b,t);
    for(;*v&&*v!='\r'&&*v!='\n'&&*v!='#';v++){if((u8)*v<=32)return -1;pc(&b,*v);}
    return b.over?-1:0;
}
/* opens the file at a byte position. 0 = ok, -1 = failed (g_err), -2 = command */
static s32 http_open(u64 off){
    u32 ip,port,i,st,cl,hl,hops=0;const char*path,*h,*host;SB b;s32 r;u64 skip=0;
hop:
    hang_up();sn=sp=0;fpos=0;flen=0;
    if((r=where(have_loc?loc:uri,&host,&hl,&ip,&port,&path)))return r;
    sock=tcp_open(ip,port,5000,&g_park);
    if(sock<0){lastip=0;g_err=E_CONNECT;return -1;}
    b.p=req;b.n=0;b.cap=sizeof req;b.over=0;
    ps(&b,"GET ");if(*path!='/')pc(&b,'/');ps(&b,path);ps(&b," HTTP/1.0\r\nHost: ");
    for(i=0;i<hl;i++)pc(&b,host[i]);
    if(port!=80){pc(&b,':');pd(&b,port);}
    ps(&b,"\r\nUser-Agent: PS3-DLNA-Speaker/1.0\r\nConnection: close\r\ntransferMode.dlna.org: Streaming\r\n");
    if(off&&!live){ps(&b,"Range: bytes=");pd(&b,(u32)off);ps(&b,"-\r\n");}
    ps(&b,"\r\n");
    if(b.over){g_err=E_URL;return -1;}
    if(send_all(sock,req,b.n,5000,&g_park)){g_err=E_CONNECT;return -1;}
    for(;;){                                               /* header */
        r=more();if(r==-2)return -2;
        sbuf[sn]=0;h=find(sbuf,"\r\n\r\n");
        if(h)break;
        if(r<=0||sn>=SB_N-1){g_err=E_HTTP;g_errarg=0;return -1;}
    }
#ifdef AIRPLAY
    st=sn>12?num(sbuf+(sbuf[0]=='I'?4:9)):0;               /* old radio servers answer "ICY 200 OK" */
    adts=0;
#else
    st=sn>12?num(sbuf+9):0;
#endif
    if(st>=300&&st<400&&st!=304&&hops<6){hops++;if(redirect(host,hl,port)){g_err=E_HTTP;g_errarg=st;return -1;}have_loc=1;goto hop;}
    if(st>=400&&have_loc&&!hops){hops=1;have_loc=0;goto hop;}   /* the forwarded address has expired: ask the first server again */
    if(st!=200&&st!=206){g_err=E_HTTP;g_errarg=st;return -1;}
    {const char*v=hdr(sbuf,"transfer-encoding:");if(v&&(*v=='c'||*v=='C')){g_err=E_CHUNKED;return -1;}}
    {const char*v=hdr(sbuf,"content-length:");cl=v?num(v):0;}
    raw=0;
    {const char*v=hdr(sbuf,"content-type:");
     if(v){char t[96];for(i=0;i<95&&v[i]&&v[i]!='\r';i++)t[i]=v[i]>='A'&&v[i]<='Z'?(char)(v[i]+32):v[i];t[i]=0;
#ifdef AIRPLAY
        adts=has(t,"audio/aac");
#endif
        if(has(t,"audio/l16")){const char*q;raw=1;rate=44100;chans=2;q=find(t,"rate=");if(q)rate=num(q+5);q=find(t,"channels=");if(q)chans=num(q+9);}}}
    sp=(u32)(h-sbuf)+4;
    if(off&&st==200)skip=off;                              /* the server ignored the range: read up to it */
    fpos=(st==206?off:0)+in_n();flen=cl?(st==206?off:0)+cl:0;
    while(skip){
        u32 n=in_n();if(n>skip)n=(u32)skip;sp+=n;skip-=n;
        if(skip&&(r=more())<=0){if(r!=-2)g_err=E_LOST;return r==-2?-2:-1;}
    }
    return 0;
}
s32 s_open(u64 p){return http_open(p);}
u64 s_pos(void){return fpos;}
u64 s_len(void){return flen;}
s32 need(u32 n){while(in_n()<n){s32 r=more();if(r<=0){if(r==0||r==-1)g_err=E_FORMAT;return r==-2?-2:-1;}}return 0;}
static u32 le(u32 o,u32 n){u32 v=0;while(n--)v=v<<8|(u8)sbuf[sp+o+n];return v;}
static u32 tag(const char*t){return sbuf[sp]==t[0]&&sbuf[sp+1]==t[1]&&sbuf[sp+2]==t[2]&&sbuf[sp+3]==t[3];}
static s32 parse_head(void){                               /* 0 ok, sets the format and dpos / dend */
    s32 r;u32 have=0;
    flac=aac=0;bl_i=bl_n=0;
    if(raw){fmt_be=1;bits=16;}
    else{
        fmt_be=0;if((r=need(12)))return r;
#ifdef AIRPLAY
        if(adts&&!flen&&sbuf[sp+4]!='f')for(;;){            /* radio: we come in somewhere in a block; go to the next one that is followed by another */
            const u8*q;u32 l;
            if((r=need(1700)))return r;
            q=(const u8*)sbuf+sp;l=((u32)q[3]<<16|(u32)q[4]<<8|q[5])>>5&8191;
            if(q[0]==0xff&&l-8<1600&&q[l]==0xff&&q[l+2]==q[2])break;
            sp++;if(fpos>40000){g_err=E_FORMAT;return -1;}
        }
#endif
        if(tag("fLaC")){
            sp+=4;r=flac_head();if(r==-3)g_err=E_FORMAT;
            if(r)return r==-2?-2:-1;
            flac=1;rate=f_rate;chans=f_ch;bits=16;fb=1;dpos=fpos-in_n();dend=flen;dur_ms=(u32)(f_total*1000/rate);return 0;
        }
        if((sbuf[sp+4]=='f'&&sbuf[sp+5]=='t'&&sbuf[sp+6]=='y'&&sbuf[sp+7]=='p')||((u8)sbuf[sp]==0xff&&((u8)sbuf[sp+1]&0xf6)==0xf0)){
            if((r=m_head()))return r;
            aac=1;rate=m_rate();chans=2;bits=16;fb=1;dpos=m_pos;dend=flen;dur_ms=m_ms();return 0;
        }
        if(!tag("RIFF")||le(8,4)!=0x45564157u){g_err=E_FORMAT;g_errarg=(u32)(u8)sbuf[sp]<<24|(u32)(u8)sbuf[sp+1]<<16|(u32)(u8)sbuf[sp+2]<<8|(u8)sbuf[sp+3];return -1;}
        sp+=12;
        for(;;){
            u32 z,fm;if((r=need(8)))return r;
            z=le(4,4);
            if(tag("data")){sp+=8;if(!have){g_err=E_FORMAT;return -1;}chunk=z;break;}
            if(tag("fmt ")){
                if(z<16||z>64||(r=need(8+z))){if(z<16||z>64){g_err=E_FORMAT;r=-1;}return r;}
                fm=le(8,2);chans=le(10,2);rate=le(12,4);bits=le(22,2);have=1;
                if(fm==0xfffe&&z>=40)fm=le(32,2);
                if(fm!=1){g_err=E_FORMAT;g_errarg=fm;return -1;}
            }
            if(z>0x1000000u){g_err=E_FORMAT;return -1;}
            z=8+z+(z&1);
            while(z){u32 n=in_n();if(n>z)n=z;sp+=n;z-=n;if(z&&(r=more())<=0){g_err=E_FORMAT;return r==-2?-2:-1;}}
        }
    }
    if((bits!=16&&bits!=24&&bits!=32)||chans<1||chans>8||rate<8000||rate>192000){g_err=E_FORMAT;g_errarg=rate;return -1;}
    fb=bits/8*chans;dpos=fpos-in_n();dend=0;
    if(!raw&&chunk&&chunk<0xfffffff0u-(u32)dpos)dend=dpos+chunk;
    if(flen&&(!dend||dend>flen))dend=flen;
    dur_ms=dend?(u32)((dend-dpos)/fb*1000/rate):0;
    return 0;
}
static void conv_reset(void){u32 i;ph=0;ipos=0;skipf=0;wn=rate==44100?NT/2-1:0;for(i=0;i<wn;i++)W[i]=0;}
/* W -> ring, as much as fits */
static void convert(void){
    u32*q=(u32*)P(r_addr);u32 m=r_cap-1,w=r_wr,room=r_cap-(w-r_rd),t;
    if(rate==48000){for(;room&&ipos<wn;room--)q[w++&m]=W[ipos++];}
    else if(rate==44100){
#ifdef AIRPLAY
        while(room&&ipos+NT<=wn){                          /* in runs: up to the end of the ring, of the input, or 32 while the clocks are being matched */
            u32 n=(160*(wn-ipos-NT+1)-ph+146)/147,e=r_cap-(w&m);s32 adj=ap_adj;u64 z;
            if(n>room)n=room;
            if(n>e)n=e;
            if(adj){e=32-(w&31);if(n>e)n=e;}
            z=fir(r_addr+(w&m)*4,W+ipos,RS[0],ph,n);w+=n;room-=n;
            {   /* loudest sample of this run; words instead of halfwords because lha is microcode */
                s32 hi=(s32)FM[0]>>16,h2=(s32)(FM[0]<<16)>>16,lo=(s32)FM[4]>>16,l2=(s32)(FM[4]<<16)>>16;
                if(h2>hi)hi=h2;
                if(l2<lo)lo=l2;
                if(hi==32767||lo==-32768)ap_cut++;
                if(-lo>hi)hi=-lo;
                if((u32)hi>ap_peak)ap_peak=(u32)hi;
                FM[0]=FM[1]=FM[2]=FM[3]=0;FM[4]=FM[5]=FM[6]=FM[7]=0;
            }
            ipos=((u32)(z>>32)-(u32)(u64)W)>>2;ph=(u32)z;
            if(adj&&!(w&31)){if(adj>0){if(++ph==160){ph=0;ipos++;}}else if(ph)ph--;}
        }
#else
        while(room&&ipos+16<=wn){
            vrs(r_addr+(w++&m)*4,W+ipos,RS[ph]);room--;
#ifdef MEASURE
{u32 o=q[(w-1)&m];s32 a=(s32)o>>16,b=(s16)o;if(a>=32767||a==-32768||b>=32767||b==-32768)q_conv(W+ipos,RS[ph]);}
#endif
            ph+=147;if(ph>=160){ph-=160;ipos++;}
        }
#endif
    }else{                                                 /* other rates: straight line between two samples */
        if(skipf){t=wn-ipos;if(t>skipf)t=skipf;ipos+=t;skipf-=t;}
        while(room&&!skipf&&ipos+2<=wn){
            u32 a=W[ipos],b=W[ipos+1];s32 f=(s32)(ph*22370>>16),l,r;
            l=(s32)(s16)(a>>16);l+=((s32)(s16)(b>>16)-l)*f>>14;r=(s32)(s16)a;r+=((s32)(s16)b-r)*f>>14;
            q[w++&m]=(u32)l<<16|((u32)r&0xffff);room--;
            ph+=rate;while(ph>=48000){ph-=48000;ipos++;}if(ipos>wn){skipf=ipos-wn;ipos=wn;}
        }
    }
#ifdef MEASURE
q_out(q,m,r_wr,w);
#endif
    hw_sync();r_wr=w;
    if(ipos){u32 i,n=wn-ipos;for(i=0;i<n;i++)((volatile u32*)W)[i]=W[ipos+i];wn=n;ipos=0;}
}
static u32 take(u32 max){                                  /* sbuf -> W */
    u32 n=in_n()/fb,i,o1=bits/8;const u8*s=(const u8*)sbuf+sp;
    if(n>WN-wn)n=WN-wn;
    if(n>max)n=max;
    for(i=0;i<n;i++){
        u32 l,r;const u8*x=s,*y=chans>1?s+o1:s;
        if(fmt_be){l=(u32)x[0]<<8|x[1];r=(u32)y[0]<<8|y[1];}
        else{x+=o1-2;y+=o1-2;l=(u32)x[1]<<8|x[0];r=(u32)y[1]<<8|y[0];}
#ifdef AIRPLAY
        if(o1>2){if(l!=0x7fff)l=(l+(x[-1]>>7))&0xffff;if(r!=0x7fff)r=(r+(y[-1]>>7))&0xffff;}   /* 24, 32 bit: rounded, not cut off */
#endif
        W[wn+i]=l<<16|r;s+=fb;
    }
    wn+=n;sp+=n*fb;return n;
}
static void emit(void){                                   /* decoded block -> W, 16 bit */
    const u32*l=(const u32*)P(r_addr+r_cap*4)+bl_i,*r=f_ch>1?l+f_st:l;u32 n=bl_n-bl_i,i,dn=f_bits>16?f_bits-16:0,up=f_bits<16?16-f_bits:0;
    if(n>WN-wn)n=WN-wn;
#ifdef AIRPLAY
    if(dn){                                                /* 24 bit: rounded, not cut off */
        s32 h=1<<(dn-1);
        for(i=0;i<n;i++){s32 a=((s32)l[i]+h)>>dn,b=((s32)r[i]+h)>>dn;if(a>32767)a=32767;if(b>32767)b=32767;W[wn+i]=(u32)a<<16|((u32)b&0xffff);}
    }else
#endif
    for(i=0;i<n;i++)W[wn+i]=(u32)((s32)l[i]>>dn)<<up<<16|((u32)((s32)r[i]>>dn)<<up&0xffff);
    wn+=n;bl_i+=n;
}
static u64 here(void){return fpos-in_n()-(flac?flac_ahead():0);}
/* connection lost: go on at the same place. 0 = try to read again, -1 = give up, -2 = command */
static s32 again_at(u64 pos,u32*tries){
    s32 r;if(++*tries>5){g_err=E_LOST;return -1;}
    g_reconn++;if(nap(300))return -2;
    r=http_open(live?dpos:pos);flac_sync();if(r==-2)return -2;
    if(r){sn=sp=0;hang_up();if(nap(700))return -2;}
    return 0;
}
/* FLAC: guess the byte position, look which sample is there, correct the guess. 0 = the first block is decoded */
static s32 flac_seek(u32 ms,u64*pos){
    u64 want=(u64)ms*rate/1000,len=dend-dpos,at=dpos+len*want/f_total;u32 k;s32 r;
    for(k=0;;k++){
        if(at<dpos+f_max)at=dpos;
        if(at>dend-(len>>7))at=dend-(len>>7);
        if((r=http_open(at)))return r;
        flac_sync();r=flac_frame(r_addr+r_cap*4,1);
        if(r!=1){if(r==-3)g_err=E_FORMAT;else if(r!=-2)g_err=E_LOST;return r==-2?-2:-1;}
        if(k>=4||(at==dpos&&f_pos>=want))break;
        if(f_pos>want+rate/8)at-=len*(f_pos-want+rate/4)/f_total<at-dpos?len*(f_pos-want+rate/4)/f_total:at-dpos;
        else if(want>f_pos+rate)at+=len*(want-f_pos-rate/2)/f_total;
        else break;
    }
    bl_i=0;bl_n=f_bs;*pos=here();base_ms=(u32)((u64)f_pos*1000/rate);return 0;
}
#ifdef MEASURE
void s_format(u32*o){o[0]=flac?1:aac?2:0;o[1]=rate;o[2]=flac?f_bits:bits;o[3]=chans;}
#endif
static void play_track(u32 start){
    s32 r;u32 tries=0,tail,i;u64 pos;
    tstate=T_TRANS;g_err=0;g_errarg=0;a_pause=0;base_ms=0;dur_ms=0;have_loc=0;
#ifdef AIRPLAY
    live=0;
#endif
begin:
    ring_flush();headok=0;
    if((r=http_open(0))||(r=parse_head()))goto out;
#ifdef AIRPLAY
    if(!flen&&!g_len&&(!dur_ms||dur_ms>7200000)){live=1;dend=0;dur_ms=0;}   /* some servers write "2 GB" where they do not know the length */
#endif
    if(ring_get()){g_err=E_MEM;r=-1;goto out;}
    ring_flush();headok=1;
#ifdef ROOM
    a_head=aac?(rate==44100?92575:77890):rate==44100?65536:55142;   /* the sum is always -1.5 dB: table -1.5, AAC decoder -3 */
#endif
#ifdef MEASURE
q_begin();
#endif
again:                                                     /* start = position in ms */
    if(dur_ms&&start>dur_ms)start=dur_ms;
    if(live)start=0;                                       /* no old position to go back to */
    pos=dpos;conv_reset();bl_i=bl_n=0;base_ms=start;
    if(aac){
        aac_init(P(r_addr+r_cap*4),m_sri);
        if(start||here()!=dpos){
            r=m_seek(&start);
            if(r==-9){start=0;if((r=http_open(0))||(r=m_head()))goto out;}   /* in parts, without a table: from the beginning */
            if(r)goto out;
        }
        base_ms=start;pos=here();
    }else if(flac){if(!f_total||!dend)start=base_ms=0;if(start||here()!=dpos){if(start)r=flac_seek(start,&pos);else{r=http_open(dpos);flac_sync();}if(r)goto out;}}
    else if(start||here()!=dpos){pos=dpos+(u64)start*rate/1000*fb;if((r=http_open(pos)))goto out;}
    tail=rate==44100?NT/2:rate==48000?0:1;
    if(!a_pause)tstate=T_PLAY;
    for(;;){
        if(poll_cmd()){r=-2;break;}
        convert();
        if(r_cap-(r_wr-r_rd)<r_cap>>3){if(nap(r_cap<0x8000?12:40)){r=-2;break;}continue;}
        if(aac){
            if(bl_i<bl_n){emit();continue;}
            r=m_next();
            if(r==1){bl_i=m_prime?1024:0;m_prime=0;bl_n=1024;pos=here();tries=0;continue;}
            if(!r)goto eof;
            if(r==-2)break;
            if(r==-3){g_err=E_FORMAT;r=-1;break;}
            if((r=again_at(pos,&tries)))break;
            continue;
        }
        if(flac){
            if(bl_i<bl_n){emit();continue;}
            if((f_total&&bl_n&&(u64)f_pos+bl_n>=f_total)||(dend&&pos>=dend))goto eof;
            r=flac_frame(r_addr+r_cap*4,0);
            if(r==1){bl_i=0;bl_n=f_bs;pos=here();tries=0;
#ifdef MEASURE
q_flac((const s32*)P(r_addr+r_cap*4),(const s32*)P(r_addr+r_cap*4)+f_st);
#endif
continue;}
            if(r==-2)break;
            if(r==-3){g_err=E_FORMAT;r=-1;break;}
            if(!r&&!dend)goto eof;
            if((r=again_at(pos,&tries)))break;
            continue;
        }
        if(dend&&pos>=dend)goto eof;
        if(in_n()<fb){
            r=more();if(r==-2)break;
            if(r<=0){
                if(!r&&(!dend||pos+fb>dend))goto eof;
                if((r=again_at(pos,&tries)))break;
                continue;
            }
        }
        {u64 left=dend?(dend-pos)/fb:WN;u32 n;
         if(!left)goto eof;
         n=take(left>WN?WN:(u32)left);pos+=n*fb;if(n)tries=0;}
        continue;
eof:
        if(tail){for(i=0;i<tail&&wn<WN;i++)W[wn++]=0;tail-=i;convert();if(tail)continue;}
        if((rate==44100&&wn>=NT)||(rate==48000&&wn)||(rate!=44100&&rate!=48000&&wn>=2)){convert();if(nap(20)){r=-2;break;}continue;}
        if(r_wr&255){                                      /* the audio thread takes whole blocks */
            u32 w=r_wr;while(w&255&&w-r_rd<r_cap)((volatile u32*)P(r_addr))[w++&(r_cap-1)]=0;
            hw_sync();r_wr=w;if(w&255){if(nap(20)){r=-2;break;}continue;}
        }
        r_eof=1;
        if(r_wr!=r_rd){if(nap(30)){r=-2;break;}continue;}
        if(nap(200))r=-2;else{r=0;s_ended++;}              /* the port still holds 170 ms */
        break;
    }
out:
#ifdef MEASURE
if(headok&&!(r==-2&&cmd==C_SEEK&&!g_park))q_end();
#endif
    if(g_park&&r&&!g_stop){                                /* a game starts or ends: hold nothing, stay at the position */
        u32 p=headok?base_ms+(u32)((u64)r_rd*1000/48000):start;
#ifdef AIRPLAY
        if(headok&&p>base_ms+160)p-=160;                   /* that much was still in the audio port: go on where the fade began */
#endif
        if(cmd==C_SEEK){p=cmd_arg;hw_sync();cmd=0;}
        p_go=!a_pause;SWAIT(p_go&&g_moved);hang_up();ring_free();r_wr=r_rd=0;base_ms=p;g_err=0;a_pause=0;tstate=p_go?T_TRANS:T_PAUSE;hw_sync();g_park=2;return;
    }
    if(r==-2&&cmd==C_SEEK&&!g_stop){                       /* stay in the track */
        start=cmd_arg;
        ring_flush();base_ms=start;tstate=a_pause?T_PAUSE:T_TRANS;hw_sync();cmd=0;
        if(headok)goto again;
        goto begin;
    }
    if(r!=-1)g_err=0;
    hang_up();ring_free();a_pause=0;r_wr=r_rd=0;tstate=T_STOP;hw_sync();g_park=0;
}
#ifdef AIRPLAY
#include "airstr.inc"
#endif
void stream_main(u64 arg){
    u32 go=0;(void)arg;
    while(!g_stop){
        u32 c=cmd;
        if(c&&c!=C_SEEK)SWAIT(0);
        if(c==C_PLAY){if(!g_park)base_ms=cmd_arg;a_need=0;g_park=2;go=1;tstate=T_TRANS;}
        else if(c==C_PAUSE){if(g_park){go=0;tstate=T_PAUSE;}}
        else if(c==C_SEEK){if(g_park)base_ms=cmd_arg;}
        else if(c==C_STOP){go=0;if(tstate>T_STOP)tstate=T_STOP;base_ms=0;hw_sync();g_park=0;}
#ifdef AIRPLAY
        else if(c==C_AIR){go=0;g_park=2;hw_sync();cmd=0;air_run();continue;}
#endif
        if(c){hw_sync();cmd=0;continue;}
#ifdef AIRPLAY
        if(go&&unpark()){u32 a=base_ms;SWAIT(0);go=0;hw_sync();
#else
        if(go&&!unsettled()){u32 a=base_ms;SWAIT(0);go=0;g_park=0;hw_sync();
#endif
            p_go=0;play_track(a);if(g_park)go=p_go;continue;}
        msleep(30);
    }
    ring_free();hang_up();thExit(0);
}
