void rsa(u8*);u32 air_key(u8*,u8*,u8*);void air_sign(u8*);void aes_key(u32*,const u8*);void aes_cbc(const u32*,const u32*,u32*,u32);u32 alac(const u8*,u32,const u32*,s32*,u32*);
/* AirPlay session. Net thread: connection and commands; stream thread: sound. Everything but the counters is set by the net thread while ap_on = 0, except quit / flush */
extern volatile u32 ap_on,ap_quit,ap_flush,ap_fseq;extern u32 ap_ip,ap_cport,ap_tport,ap_enc,ap_pcm,ap_fmt[3],ap_iv[4];extern u8 ap_k[16];extern s32 ap_s[3];   /* sockets: sound, control, clock */
extern volatile u32 ap_rx,ap_lost,ap_back,ap_bad,ap_skip,ap_level,ap_cut,ap_peak;extern volatile s32 ap_adj;
