typedef struct{u64 n,sum;u32 peak,lim,dec,dpk,conv,cpk;}MSUM;   /* frames, sum of squares; peak, samples at the limit; cut off in the decoder / converter and how high they were */
extern MSUM q_all,q_win,q_snap[2];extern volatile u32 q_f[3],q_port,q_md5;extern u32 q_ref[4];
void q_flac(const s32*,const s32*);void q_begin(void);void q_end(void);void q_dec(s32);void q_conv(const u32*,const s16*);void q_out(const u32*,u32,u32,u32);void q_portpk(const u32*,u32);u32 q_int(u32);u32 q_rms(const MSUM*);
void s_format(u32*);
