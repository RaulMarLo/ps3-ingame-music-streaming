typedef long long s64;
#define AAC_Q 13
#ifdef HOST
#define LD32(p) __builtin_bswap32(*(const u32*)(p))
#else
#define LD32(p) (*(const u32*)(p))
#endif
u32 aac_size(void);void aac_init(void*,u32);void aac_reset(void);u32 aac_block(const u8*,u32,u32*);
