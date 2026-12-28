/* shared by all parts of the DLNA renderer plugin */
typedef unsigned char u8; typedef unsigned short u16; typedef short s16; typedef unsigned int u32; typedef int s32; typedef unsigned long long u64; typedef long long s64;
#define P(a) ((void*)(u64)(a))
typedef struct{u64 ch,blk,attr;u32 level,pad;}PortParam;
typedef struct{u32 rd,status;u64 ch,blk;u32 size,addr;}PortCfg;
typedef struct{u8 len,fam;u16 port;u32 ip;u32 z0,z1;}SA;
typedef struct{s32 fd;s16 ev,re;}PFD;
s32 aPortOpen(PortParam*,u32*);s32 aPortStart(u32);s32 aPortStop(u32);s32 aPortClose(u32);s32 aGetPortConfig(u32,PortCfg*);
s32 fsOpen(const char*,s32,s32*,u64,u64);s32 fsClose(s32);s32 fsWrite(s32,const void*,u64,u64*);
s32 thCreate(u64*,void(*)(u64),u64,s32,u64,u64,const char*);void thExit(u64);
#ifdef MUTE
s32 vshSendEvent(u64,u64,u64,u64);u32 vshBgmPlaying(void);s32 vshBgmDisabled(void);u32 bgm_code(void);
#endif
u32 vshContainer(u32);u32 vshMode(void);s32 vshNotify(s32,const char*);
s32 nSocket(s32,s32,s32);s32 nBind(s32,SA*,u32);s32 nConnect(s32,SA*,u32);s32 nListen(s32,s32);s32 nAccept(s32,SA*,u32*);s32 nSockName(s32,SA*,u32*);
s32 nSetOpt(s32,s32,s32,const void*,u32);s32 nGetOpt(s32,s32,s32,void*,u32*);s32 nRecv(s32,void*,u32,s32);s32 nRecvFrom(s32,void*,u32,s32,SA*,u32*);
s32 nSend(s32,const void*,u32,s32);s32 nSendTo(s32,const void*,u32,s32,SA*,u32);s32 nPoll(PFD*,s32,s32);s32 nClose(s32);s32 netInfo(s32,void*);
void hw_sync(void);u64 lv2(u64,u64,u64,u64,u64);u64 timebase(void);void*memset(void*,int,unsigned long);void*memcpy(void*,const void*,unsigned long);
#define TB_MS 79800u
#define POLLIN 1
#define POLLOUT 4
#define POLLBAD 0x38
#define DONTWAIT 0x80
typedef struct{char*p;u32 n,cap,over;}SB;
enum{T_NONE,T_STOP,T_TRANS,T_PLAY,T_PAUSE};
enum{C_NONE,C_STOP,C_PLAY,C_PAUSE,C_SEEK,C_AIR};
enum{E_OK,E_URL,E_CONNECT,E_HTTP,E_FORMAT,E_MEM,E_LOST,E_CHUNKED,E_HTTPS,E_DNS};
/* transport, owned by the stream thread; the net thread only sends commands */
extern volatile u32 g_stop,tstate,cmd,cmd_arg,g_err,g_errarg,base_ms,dur_ms,g_reconn,s_ended;
/* ring of 48 kHz stereo frames: stream thread writes, audio thread reads */
extern volatile u32 r_addr,r_cap,r_wr,r_rd,r_eof,r_hold,r_in,r_need;
/* audio thread */
#ifdef ROOM
extern volatile u32 a_head;
#endif
extern volatile u32 a_pause,a_gain,a_state,a_err,a_late,a_gap,a_stall,a_under,a_long,a_blocks;extern volatile u64 a_busy;
/* game start / quit: the audio thread sees the switch and sets g_park = 1; the stream thread gives everything back, remembers the position and sets 2 */
#ifdef AIRPLAY
extern volatile u32 sw_done;                               /* sw_ms: last game start / quit, written only by the audio thread; sw_done: the last one whose wait is over, written only by the stream thread */
#define g_moved (sw_ms!=sw_done)
#else
extern volatile u32 g_moved;
#endif
extern volatile u32 g_park,sw_ms,a_mode,a_free,a_need,a_guard,r_bg;extern u64 th_stream;u32 unsettled(void),unpark(void);
#ifndef GWAIT
#define GWAIT 20000u                                      /* ms of silence after a game start, at least; variants: 15000, 10000 */
#endif
#define QWAIT (GWAIT<15000u?GWAIT:15000u)                  /* after a quit */
extern char uri[1024],g_host[64];
void vmix(u32,u32,const s32*);void vrs(u32,const u32*,const s16*);
void ps(SB*,const char*);void pd(SB*,u32);void px(SB*,u32);void pc(SB*,char);
void msleep(u32);u32 now_ms(void);u32 slen(const char*);u32 has(const char*,const char*);const char*find(const char*,const char*);
const char*hdr(const char*,const char*);u32 num(const char*);
s32 tcp_open(u32,u32,u32,volatile u32*);s32 send_all(s32,const char*,u32,u32,volatile u32*);s32 wait_fd(s32,s32,u32);u32 parse_url(const char*,u32*,u32*,const char**);
void audio_main(u64);void stream_main(u64);
