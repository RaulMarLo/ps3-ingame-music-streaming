#define SB_N 8192
#define FL_MAX 8192u                                       /* largest FLAC block; two channels = 64 KB */
extern char sbuf[SB_N] __attribute__((aligned(8)));extern u32 sn,sp;
s32 more(void);s32 need(u32);
extern u32 f_st,f_bs,f_rate,f_ch,f_bits,f_max,f_pos;extern u64 f_total;
void flac_sync(void);u32 flac_ahead(void);s32 flac_head(void);s32 flac_frame(u32,u32);
void flpc(s32*,u32,const s32*,u32,u32);
u32 dns(const char*,u32);
/* m4a.c */
extern u32 m_kind,m_sri,m_prime;extern u64 m_pos,m_end;u32 m_rate(void);u32 m_ms(void);s32 m_head(void);s32 m_next(void);s32 m_seek(u32*);
s32 s_open(u64);u64 s_pos(void);u64 s_len(void);
