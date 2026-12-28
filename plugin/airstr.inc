/* AirPlay, sound side (stream thread): packets -> right order -> decrypted -> decoded -> 48 kHz -> ring. The phone sends in real time, so the buffer holds what the network may be late */
#include "air.h"
volatile u32 ap_on,ap_quit,ap_flush,ap_fseq,ap_rx,ap_lost,ap_back,ap_bad,ap_skip,ap_level;volatile s32 ap_adj;
u32 ap_ip,ap_cport,ap_tport,ap_enc,ap_pcm,ap_fmt[3],ap_iv[4];u8 ap_k[16];s32 ap_s[3]={-1,-1,-1};
#ifdef SYNC
#define AN av_an
#define ABASE 6656
#define AT(i) AW(3264+672*(i))
#define SYNCT 88000                                        /* the phone wants every sample heard 88200 / 44100 = 2.0 s after it has sent it (1.75 s in its sync packets + 0.25 s Audio-Latency); less what is on its way in the audio port */
#else
#define AN 39u                                             /* packets that can wait; one more buffer is free for the next */
#define ABASE 4096
#define AT(i) AW(3264+156*(i))
#endif
#define ABUF 1504u
/* 64 KB work area behind the ring: 768 words for the decoder, key, then per packet: number, bytes, start, buffer, last request; buffers from 4096 on */
#define AW(o) ((u32*)P(r_addr+r_cap*4+(o)))
#define ASEQ AT(0)
#define ALEN AT(1)
#define AOFF AT(2)
#define ABF AT(3)
#define AASK AT(4)
static u32 av_nx,av_hi,av_have,av_free,av_hold,av_lim,av_lt,av_fix,av_rx;
static void air_clear(void){                               /* silence at once, wait for new sound */
    u32 i;r_hold=1;hw_sync();while(r_in)msleep(1);
    r_wr=r_rd=0;r_eof=0;r_need=1;hw_sync();av_have=0;av_hold=1;av_fix=0;ap_adj=0;conv_reset();
    if(r_addr)for(i=0;i<AN;i++){ASEQ[i]=~0u;ABF[i]=i;AASK[i]=0;}
    av_free=AN;
}
static u32 air_mem(void){
    static u32 t;if(t&&(s32)(now_ms()-t)<2000)return 0;
    t=0;rate=44100;aac=0;flac=1;f_max=FL_MAX;if(ring_get())t=now_ms()|1;
    flac=0;if(t){g_err=E_MEM;return 0;}
    g_err=0;air_clear();aes_key(AW(3072),ap_k);return 1;
}
/* one datagram of n bytes at p: 1 = kept, the buffer is in use */
static u32 air_got(const u8*p,u32 n){
    u32 o=0,q,i,f,x;s32 d;
    if(n<20)return 0;
    if((p[1]&0x7f)==0x56)o=4;                              /* sent again: the packet behind 4 bytes */
    if((p[o+1]&0x7f)!=0x60||n<o+20)return 0;
    q=(u32)p[o+2]<<8|p[o+3];
    if(av_lim<0x10000&&now_ms()-av_lt<3000&&(s16)(q-av_lim)<0)return 0;   /* from before the pause or the skip */
    av_rx=now_ms();ap_rx++;
    if(!r_addr)return 0;
    if(!av_have){if(o)return 0;av_have=1;av_nx=av_hi=0x10000+q;}
    d=(s16)(q-av_nx);
    if(d<-1000||d>2000){if(o)return 0;av_nx=av_hi=0x10000+q;for(i=0;i<AN;i++)ASEQ[i]=~0u;av_fix=1;d=0;}   /* counted anew */
    if(d<0)return 0;
    if(d>=(s32)AN){ap_skip++;av_nx+=(u32)d-AN/2;d=AN/2;av_fix=1;}         /* far too much: go on closer to the newest */
    f=av_nx+(u32)d;i=f%AN;if(ASEQ[i]==f)return 0;
    if(o)ap_back++;
    ASEQ[i]=f;ALEN[i]=n-o-12;AOFF[i]=o+12;x=ABF[i];ABF[i]=av_free;av_free=x;
    if((s32)(f+1-av_hi)>0)av_hi=f+1;
    return 1;
}
static void air_send(u32 k,u32 port,const u32*w,u32 n){SA a;a.len=16;a.fam=2;a.port=(u16)port;a.ip=ap_ip;a.z0=a.z1=0;nSendTo(ap_s[k],w,n,DONTWAIT,&a,16);}
static void air_ask(void){                                 /* missing packets: ask for them again, each at most every 80 ms */
    u32 f=av_nx,now=now_ms()|1,runs=0;
    while(f!=av_hi&&runs<4){
        u32 a=f,i,w[2];
        while(f!=av_hi){i=f%AN;if(ASEQ[i]==f||(AASK[i]&&(s32)(now-AASK[i])<80))break;AASK[i]=now;f++;}
        if(f==a){f++;continue;}
        w[0]=0x80d50001u;w[1]=a<<16|(f-a);air_send(1,ap_cport,w,8);runs++;
    }
}
static void air_gap(void){                                 /* nothing to play for one packet: fade out from the last sample */
    u32 i,o=wn?W[wn-1]:0;s32 l=(s32)o>>16,r=(s16)o;
    for(i=0;i<352;i++){s32 k=i<64?63-(s32)i:0;W[wn++]=(u32)(l*k>>6)<<16|((u32)(r*k>>6)&0xffff);}
    av_fix=1;
}
static void air_one(void){                                 /* next packet -> W */
    u32 i=av_nx%AN,n=ALEN[i],k,*o=W+wn;u8*d=(u8*)AW(ABASE+ABF[i]*ABUF+AOFF[i]);
    if(ap_enc)aes_cbc(AW(3072),ap_iv,(u32*)(void*)d,n>>4);
    if(ap_pcm){const u32*s=(const u32*)(const void*)d;k=n>>2;if(k>352)k=352;for(i=0;i<k;i++)o[i]=s[i];}
    else k=alac(d,n,ap_fmt,(s32*)AW(0),o);
    if(!k){ap_bad++;air_gap();return;}
    if(av_fix){av_fix=0;for(i=0;i<64&&i<k;i++){s32 l=(s32)o[i]>>16,r=(s16)o[i];o[i]=(u32)(l*(s32)i>>6)<<16|((u32)(r*(s32)i>>6)&0xffff);}}
    wn+=k;
}
static void air_run(void){
    u32 now,under=a_under,t_clk=0,t_miss=0,k,n,goal,full;s32 r,lv=0;SA a;
#ifdef SYNC
    u32 want=0;s32 edge=0;
#define FED (now-av_rx<300)                                 /* the phone has stopped sending: the buffer runs empty, that is no clock difference */
#else
#define want goal
#define edge 4800
#define FED 1
#endif
    ap_rx=ap_lost=ap_back=ap_bad=ap_skip=0;av_lim=0x10000;av_rx=now_ms();a_pause=0;g_err=0;rate=44100;air_clear();tstate=T_TRANS;
#ifdef ROOM
    a_head=65536;
#endif
    for(k=0;k<8;k++)g_host[k]="AirPlay"[k];
    while(!g_stop&&!ap_quit){
        now=now_ms();
        if(cmd){hw_sync();cmd=0;}
        if(g_park==1){ring_free();r_wr=r_rd=0;air_clear();hw_sync();g_park=2;}   /* a game starts or ends: hold nothing; the connection stays */
        if(g_park)unpark();
        if(ap_flush){ap_flush=0;hw_sync();av_lim=ap_fseq;av_lt=now;air_clear();if(tstate>T_STOP)tstate=T_PAUSE;}
        if(!r_addr&&!g_park&&wait_fd(ap_s[0],POLLIN,0)>0&&!unsettled()&&!air_mem())tstate=T_STOP;   /* buffer first: the first packets wait in the socket */
        n=ap_rx;full=0;
        for(k=0;k<192;k++){                                /* 0 .. 63 sound, 64 .. control (sent again), 128 .. clock answers */
            u32 l=16;u8*p;
            if(k<64&&av_have&&av_hi-av_nx>AN-3){full=1;k=63;continue;}   /* a burst after a pause: unpack first, the rest waits in the socket */
            p=r_addr?(u8*)AW(ABASE+av_free*ABUF):(u8*)sbuf;
            r=nRecvFrom(ap_s[k>>6],p,ABUF-12,DONTWAIT,&a,&l);
            if(r<=0){k|=63;continue;}
            if(a.ip==ap_ip&&k<128)air_got(p,(u32)r);
        }
        if(now-t_clk>=3000){u32 w[8];for(k=0;k<8;k++)((volatile u32*)w)[k]=k?0:0x80d20007u;t_clk=now;air_send(2,ap_tport,w,32);}
        if(ap_rx!=n&&!g_park&&r_addr&&tstate!=T_PLAY)tstate=T_TRANS;   /* sound arrives */
        if(!g_park){
            now=now_ms();
            if(now-av_rx>1000&&(av_hold||r_wr-r_rd<512)&&tstate>T_STOP&&tstate!=T_PAUSE){air_clear();tstate=T_PAUSE;}
            if(now-av_rx>20000&&tstate!=T_STOP){ring_free();r_wr=r_rd=0;air_clear();tstate=T_STOP;}   /* long pause: give the memory and the audio port back */
        }
        if(!r_addr){msleep(50);continue;}
        if(a_under!=under){under=a_under;if(!av_hold){r_hold=1;hw_sync();av_hold=1;tstate=T_TRANS;}}
        goal=r_cap/16*13;
#ifdef SYNC
        want=AN>99?SYNCT:goal;edge=AN>99?1200:4800;
#endif
        if(av_have)air_ask();
        for(;;){
            u32 fill;convert();fill=r_wr-r_rd;
#ifdef SYNC
            if(av_hold&&av_have&&fill>=goal&&fill+(av_hi-av_nx)*383>=want){av_hold=0;hw_sync();r_hold=0;tstate=T_PLAY;lv=(s32)want<<4;}
#else
            if(av_hold&&av_have&&fill>=goal){av_hold=0;hw_sync();r_hold=0;tstate=T_PLAY;lv=(s32)goal<<4;}
#endif
            if(!av_have||av_nx==av_hi||r_cap-fill<800||wn>WN-352)break;
            if(ASEQ[av_nx%AN]!=av_nx){
                if(!t_miss)t_miss=now|1;
                if((av_hold||fill>6000)&&(s32)(now-t_miss)<400&&av_hi-av_nx<AN-4)break;   /* it may still come */
                ap_lost++;air_gap();
            }else air_one();
            t_miss=0;av_nx++;
        }
        if(!av_hold&&FED){                                 /* phone and console clocks differ a little: 0.02 % faster or slower until the buffer is back in the middle */
            u32 x=r_wr-r_rd+(av_hi-av_nx)*383;s32 d;
            lv+=((s32)(x<<4)-lv)>>8;d=(lv>>4)-(s32)want;ap_level=(u32)lv>>4;
            if(d>edge)ap_adj=1;else if(d<-edge)ap_adj=-1;else if((ap_adj>0&&d<=0)||(ap_adj<0&&d>=0))ap_adj=0;
        }
        if(full&&av_hi-av_nx<AN/2)continue;
        msleep(av_hold||r_cap<0x8000?20:40);
    }
    ring_free();r_wr=r_rd=0;ap_adj=0;g_err=0;tstate=uri[0]?T_STOP:T_NONE;hw_sync();g_park=0;hw_sync();ap_on=0;
}
