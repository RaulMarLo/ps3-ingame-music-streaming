/* audio thread: the only part that runs above the game's own threads, so it only copies finished samples. No port, no work while nothing plays. */
#include "plat.h"
#ifdef MEASURE
#include "meas.h"
#endif
#ifdef AIRPLAY
extern volatile u32 ap_on;
#endif
#define ERR_NOT_INIT 0x80310703u
volatile u32 r_addr,r_cap,r_wr,r_rd,r_eof,r_hold=1,r_in,r_need=1;
volatile u32 a_pause,a_gain,a_state,a_err,a_late,a_gap,a_stall,a_under,a_long,a_blocks;volatile u64 a_busy;
#ifdef AIRPLAY
volatile u32 sw_done;
#define MOVED
#define HELD 1                                             /* also before the music memory is there: the port alone is 64 KB */
#define IDLELOW (a_mode&&a_free<256)
#define WAITS g_moved                                      /* also when nothing plays any more: the port stays open for 3 s after a song, a game start must not find it */
#else
#define MOVED g_moved=1;
#define HELD r_addr
#define IDLELOW 0
#define WAITS 0
#endif
volatile u32 g_park,
#ifndef AIRPLAY
g_moved,
#endif
sw_ms,a_mode=99,a_free,a_need,a_guard,r_bg;static u32 calm_ms,calm_kb,boost;
#ifdef AIRPLAY
#define LOWKB 192u
static u32 lead;
#else
#define LOWKB 128u
#endif
static u32 gain;
#ifdef ROOM
volatile u32 a_head=65536;
#endif
static s32 par[8] __attribute__((aligned(16)));static u32 tmp[512] __attribute__((aligned(16)));
static void feed(u32 addr,u32 ch){                         /* one block of 256 frames, all or nothing: the stream thread fills up the last one */
    u64*z=(u64*)P(addr);u32 i,ok=0,tg=0;
    r_in=1;hw_sync();
    if(!r_hold){
        u32 av=r_wr-r_rd;
        if(r_need&&(av>=r_cap>>1||r_eof))r_need=0;
        if(!r_need&&!(a_pause&&!gain)){
            if(av>=256){ok=1;tg=a_pause?0:a_gain;
#ifdef ROOM
                tg=(u32)((u64)tg*a_head>>16);
#endif
            }
            else if(!r_eof){r_need=1;a_under++;}
        }
        if(ok){
            hw_sync();for(i=0;i<4;i++){par[i]=(s32)gain;par[4+i]=(s32)tg-(s32)gain;}
            vmix(ch==2?addr:(u32)(u64)tmp,r_addr+(r_rd&(r_cap-1))*4,par);
#ifdef MEASURE
q_portpk(ch==2?(const u32*)z:tmp,2);
#endif
            if(ch!=2){const u64*t=(const u64*)tmp;for(i=0;i<256;i++){z[0]=t[i];z[1]=0;z[2]=0;z[3]=0;z+=4;}}
            hw_sync();r_rd+=256;
        }
    }
    gain=tg;                                               /* after a gap the sound fades in again */
    hw_sync();r_in=0;
    if(!ok)for(i=ch*128;i;i--)*z++=0;
}
static s32 port_open(u32*port,PortCfg*c,u32 ch,u32 blk){
    PortParam q;s32 r;q.ch=ch;q.blk=blk;q.attr=0;q.level=0;q.pad=0;
    r=aPortOpen(&q,port);if(r)return r;
    memset(c,0,sizeof*c);r=aGetPortConfig(*port,c);
    if(!r&&(!c->addr||!c->rd||c->ch!=ch||c->blk!=blk||c->size<ch*blk*1024||c->addr&15))r=-1;
    if(r)aPortClose(*port);
    return r;
}
static u32 active(void){u32 t=tstate;return t==T_TRANS||t==T_PLAY||t==T_PAUSE;}
static u32 wanted(void){return !g_park&&active();}
static void look(void){                                    /* XMB <-> game */
    u32 m=vshMode(),f[2],n=now_ms(),k;
    f[0]=f[1]=0;if(!lv2(352,(u64)f,0,0,0))a_free=f[1]>>10;
    k=a_free;if(k>calm_kb+16||k+16<calm_kb){calm_kb=k;calm_ms=n;}
    if(m!=a_mode){
        if(a_mode!=99){sw_ms=n;hw_sync();MOVED a_need=0;hw_sync();if(wanted())g_park=1;}
        a_mode=m;
#ifdef AIRPLAY
        lead=0;
    }
    /* a game that ends gives its memory back up to 1 s before vshMode() changes (seen: 1036 .. 1712 KB; while playing at most 1028): fade out already then. Once per game */
    else if(m==1&&!g_moved&&!a_need){
        if(!lead&&k<1100)lead=1;
        if(lead==1&&k>=1280&&wanted()){lead=2;sw_ms=n;hw_sync();g_park=1;}
    }
#else
    }
#endif
    /* memory guard: the XMB needs up to 700 KB for a moment. In a game only the audio port (64 KB) is taken from the common pool, or 128 KB if the background container was not free */
    if(HELD&&a_state&&wanted()&&k<(!m?320u:r_bg?LOWKB:256u)){a_need=!m?0:r_bg?320:640;a_guard++;hw_sync();g_park=1;}
    {u32 av=r_wr-r_rd,b=g_park==1;                         /* also when a busy game has let the buffer run low: the decoder may go first until it is refilled */
#ifdef AIRPLAY
    if(ap_on){if(!b&&m&&r_addr&&a_state==1&&!a_pause&&tstate!=T_PAUSE&&!g_park)b=av<(boost?r_cap*5/8:r_cap>>1);}   /* the phone sends in real time: nothing may be missed */
    else
#endif
    if(!b&&m&&r_addr&&a_state==1&&!r_need&&!r_eof&&!a_pause&&!g_park){u32 q=r_cap>0x2000;b=boost?av<(q?r_cap>>1:r_cap*3/4):av<(q?r_cap>>2:r_cap>>1);}
    if(b!=boost){boost=b;lv2(47,(u32)th_stream,boost?1000:1500,0,0);}}
}
/* go on playing: 30 s after a game start (15 s after a quit), and in a game when the memory is back and has been still for 2 s */
#ifdef AIRPLAY
u32 unsettled(void){                                       /* only looks: may be asked by every thread */
    /* measured at 6 game starts: the XMB's low point is over after 11 s, 796 KB or more free from then on. 20 s if that much is back and still for 3 s, otherwise 30 s */
    if(g_moved&&now_ms()-sw_ms<(!a_mode?QWAIT:a_free>=640&&now_ms()-calm_ms>=3000?GWAIT:30000u))return 1;
    return (a_mode&&(g_moved||a_need)&&now_ms()-calm_ms<2000)||a_free<a_need;
}
/* ends the wait, only the stream thread does it: 1 = go on. Every switch sets sw_ms first, then g_park: whichever moment it comes, it is seen here or by look() (t_order.py: all orders) */
u32 unpark(void){
    u32 w=sw_ms;hw_sync();
    if(unsettled())return 0;
    sw_done=w;a_need=0;hw_sync();g_park=0;hw_sync();
    if(sw_ms!=w){g_park=1;return 0;}
    return 1;
}
#else
u32 unsettled(void){
    if(g_moved&&now_ms()-sw_ms<(a_mode?30000u:15000u))return 1;
    if((a_mode&&(g_moved||a_need)&&now_ms()-calm_ms<2000)||a_free<a_need)return 1;
    g_moved=0;a_need=0;return 0;                           /* later tracks start at once */
}
#endif
#ifdef AIRPLAY
/* the last 170 ms are already in the port: fade 8 blocks (43 ms) of them out instead of cutting the wave off, silence behind. Whole numbers only: float bits -> 16 bit -> vmix */
static __attribute__((noinline)) void fade_out(PortCfg*c,u32 nb){
    u32 k,i,b=(u32)*(volatile u64*)P(c->rd)%nb+2;
    for(k=0;k<nb-3;k++,b++){
        volatile u32*z=(volatile u32*)P(c->addr+b%nb*2048);
        for(i=0;i<512;i++){
            u32 v=0,x;s32 e;
            if(k<8){x=z[i];e=135-(s32)(x>>23&255);v=e>23||e<0?0:((x&0x7fffff)|0x800000)>>e;if(v>32767)v=32767;if(x>>31)v=0u-v;}
            if(i&1)tmp[i>>1]|=v&0xffff;else tmp[i>>1]=v<<16;
        }
        for(i=0;i<4;i++){par[i]=k<8?(s32)(65536-k*8192):0;par[4+i]=k<8?-8192:0;}
        vmix((u32)(u64)z,(u32)(u64)tmp,par);
    }
    hw_sync();msleep(58);
}
#endif
void audio_main(u64 arg){
    static PortCfg c;u32 port=0,wr,rd,last,ch,nb,idle;s32 r;u64 t,seen,now;(void)arg;
    while(!g_stop){
        look();if(!wanted()||WAITS){a_state=0;msleep(50);continue;}
        r=port_open(&port,&c,2,32);
        if(r&&(u32)r!=ERR_NOT_INIT)r=port_open(&port,&c,8,8);
        if(r){a_err=(u32)r;a_state=2;for(wr=0;wr<10&&!g_stop&&!g_park;wr++){msleep(100);look();}continue;}
        ch=(u32)c.ch;nb=(u32)c.blk;
        {volatile u64*z=(volatile u64*)P(c.addr);u32 i;for(i=ch*nb*128;i;i--)*z++=0;}
        gain=0;hw_sync();
        r=aPortStart(port);
        if(r){a_err=(u32)r;aPortClose(port);a_state=2;
#ifdef AIRPLAY
            for(wr=0;wr<10&&!g_stop&&!g_park;wr++){msleep(100);look();}
#else
            msleep(1000);
#endif
            continue;}
        a_err=0;a_state=1;idle=0;wr=last=(u32)*(volatile u64*)P(c.rd)%nb;t=seen=timebase();
        while(!g_stop){
            msleep(nb>=32?20:8);look();if(g_park||WAITS)break;
            now=timebase();
            {u32 gap=(u32)((now-t)/TB_MS);if(gap>a_gap)a_gap=gap;if(gap*48>=(nb-2)*256)a_late++;}
            t=now;rd=(u32)*(volatile u64*)P(c.rd)%nb;
            if(rd!=last){last=rd;seen=now;}
            else if(now-seen>2000ull*TB_MS){a_stall++;break;}   /* a game start or quit killed the port: open it again */
            while(wr!=rd){feed(c.addr+wr*ch*1024,ch);wr=wr+1==nb?0:wr+1;a_blocks++;}
            {u32 d=(u32)(timebase()-now);a_busy+=d;if(d>a_long)a_long=d;}
            if(wanted())idle=0;else if(++idle>150||IDLELOW)break;       /* 3 s of nothing: give the port and its memory back */
        }
#ifdef AIRPLAY
        if(ch==2&&nb==32&&r_rd)fade_out(&c,nb);
#endif
        aPortStop(port);aPortClose(port);a_state=0;look();
    }
    thExit(0);
}
