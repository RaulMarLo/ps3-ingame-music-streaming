/* AirPlay, control side (net thread): makes the speaker visible (mDNS), talks to the phone (RTSP) */
#include "air.h"
#ifdef SYNC
#define WHY(s) " No"                                       /* phones read only the number; saves room */
#else
#define WHY(s) s
#endif
#define MDNS 0xe00000fbu                                   /* 224.0.0.251, port 5353 */
static s32 ap_ls=-1,ap_ms=-1,ap_c[2]={-1,-1};static u32 ap_port,ap_own=9,ap_seen,ap_seenrx,ap_vol=2000,ap_ann,ap_t,ap_ts,ap_tq,ap_peer[2];
static const u32 GDB[32]={65536,58409,52057,46396,41350,36854,32846,29274,26090,23253,20724,18471,16462,14672,13076,11654,10387,9257,8250,7353,6554,5841,5206,4640,4135,3685,3285,2927,2609,2325,2072,1847};
static u32 ap_gain(void){u32 i=ap_vol/100,f=ap_vol%100;return ap_vol>3000?0:GDB[i]-(GDB[i]-GDB[i+1])*f/100;}   /* the phone's volume in dB; 0 = samples unchanged */
/* ---- base64 */
static u32 b64d(u8*d,const char*s,u32 cap){
    u32 n=0,v=0,k=0;
    for(;;s++){u32 c=(u8)*s,x;if(c>='A'&&c<='Z')x=c-65;else if(c>='a'&&c<='z')x=c-71;else if(c>='0'&&c<='9')x=c+4;else if(c=='+')x=62;else if(c=='/')x=63;else break;
        v=v<<6|x;k+=6;if(k>=8){k-=8;if(n>=cap)return cap+1;((volatile u8*)d)[n++]=(u8)(v>>k);}}
    return n;
}
static void b64e(SB*b,const u8*s,u32 n){u32 v=0,k=0;while(n--){v=v<<8|*s++;k+=8;while(k>=6){k-=6;pc(b,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"[v>>k&63]);}}if(k)pc(b,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"[v<<(6-k)&63]);}
/* ---- being found */
static void mtext(SB*b,u32 k){                             /* 0 service, 1 list of services, 2 this speaker, 3 this console */
    u32 i;
    if(k==1){ps(b,"_services._dns-sd._udp.local");return;}
    if(k==3){ps(b,"ps3-");px(b,my_ip);ps(b,".local");return;}
    if(k==2){ps(b,"0250");for(i=0;i<8;i++)pc(b,"0123456789ABCDEF"[my_ip>>(28-4*i)&15]);ps(b,"@PlayStation 3.");}
    ps(b,"_raop._tcp.local");
}
static void m16(SB*b,u32 v){pc(b,(char)(v>>8));pc(b,(char)v);}
static void mname(SB*b,u32 k){char t[80];SB x;u32 i,j;x.p=t;x.n=0;x.cap=80;x.over=0;mtext(&x,k);for(i=0;i<x.n;i=j+1){for(j=i;j<x.n&&t[j]!='.';j++);pc(b,(char)(j-i));for(;i<j;i++)pc(b,t[i]);}pc(b,0);}
static u32 mhead(SB*b,u32 name,u32 type,u32 cls,u32 ttl){mname(b,name);m16(b,type);m16(b,cls);m16(b,ttl>>16);m16(b,ttl);m16(b,0);return b->n;}
static void mend(SB*b,u32 o){u32 n=b->n-o;b->p[o-2]=(char)(n>>8);b->p[o-1]=(char)n;}
static APART void mout(u32 n){SA a;memset(&a,0,sizeof a);a.len=16;a.fam=2;a.port=5353;a.ip=MDNS;nSendTo(ap_ms,rsb,n,DONTWAIT,&a,16);}
static APART void mdns_send(u32 bye){                            /* everything about this speaker in one packet */
    static const char TXT[]="sf=0x4;fv=76400.10;am=ShairportSync;vs=105.1;tp=TCP,UDP;vn=65537;md=0,2;ss=16;sr=44100;da=true;sv=false;et=0,1;ek=1;cn=0,1;ch=2;txtvers=1;pw=false;";
    SB x,*b=&x;u32 o;const char*s=TXT;
    if(ap_ms<0||!ap_port)return;
    x.p=rsb;x.n=0;x.cap=1400;x.over=0;m16(b,0);m16(b,0x8400);m16(b,0);m16(b,5);m16(b,0);m16(b,0);
    o=mhead(b,0,12,1,bye?0:4500);mname(b,2);mend(b,o);
    o=mhead(b,2,33,0x8001,bye?0:120);m16(b,0);m16(b,0);m16(b,ap_port);mname(b,3);mend(b,o);
    o=mhead(b,2,16,0x8001,bye?0:4500);while(*s){u32 n=0;while(s[n]!=';')n++;pc(b,(char)n);while(*s!=';')pc(b,*s++);s++;}mend(b,o);
    o=mhead(b,3,1,0x8001,bye?0:120);m16(b,my_ip>>16);m16(b,my_ip);mend(b,o);
    o=mhead(b,1,12,1,bye?0:4500);mname(b,0);mend(b,o);
    mout(x.n);ap_tq=now_ms();
}
/* ---- the phone's remote control (DACP): pause while a game starts or ends, then play. Only for tracks with a length: something live goes on by itself, at "now" */
static char ra_id[20];static u32 ra_key,ra_len,ra_port,ra_on,ra_try,ra_t,ra_sw,ra_pt,ra_n,ra_say,ra_h,ra_good,ra_ip;   /* ra_on: 1 = paused by us, play is still owed */
static APART void ra_ask(void){                            /* where does it listen? */
    SB x,*b=&x;const char*s=ra_id;u32 i;
    if(ra_try++&1)while(*s=='0')s++;                       /* some phones leave the zeros out */
    for(i=0;s[i];i++);
    x.p=rsb;x.n=0;x.cap=200;x.over=0;m16(b,0);m16(b,0);m16(b,1);m16(b,0);m16(b,0);m16(b,0);
    pc(b,(char)(12+i));ps(b,"iTunes_Ctrl_");ps(b,s);ps(b,"\5_dacp\4_tcp\5local");pc(b,0);m16(b,33);m16(b,1);
    mout(x.n);
}
static APART void ra_answer(const u8*d,u32 n){             /* first SRV record that belongs to a remote control */
    u32 o=12,k=((u32)d[6]<<8|d[7])+((u32)d[8]<<8|d[9])+((u32)d[10]<<8|d[11]),q=(u32)d[4]<<8|d[5];
    for(k+=q;k--;){
        u32 s=o,i;
        while(o<n&&d[o]&&d[o]<0xc0)o+=d[o]+1u;
        o+=o<n&&d[o]?2:1;
        if(q){q--;o+=4;continue;}
        if(o+18>n)return;
        if(d[s]>=0xc0)s=(d[s]&63u)<<8|d[s+1];
        if(d[o+1]==33&&s+13<n){for(i=0;i<12&&d[s+1+i]==(u8)"iTunes_Ctrl_"[i];i++);if(i==12){ra_port=(u32)d[o+14]<<8|d[o+15];return;}}
        o+=10+((u32)d[o+8]<<8|d[o+9]);
    }
}
static APART u32 ra_press(const char*what){                /* 1 = the phone took it */
    SB x;u32 i,ok=0;s32 s=tcp_open(ap_ip,ra_port,1000,0),r;
    x.p=rsb;x.n=0;x.cap=400;x.over=0;ps(&x,"GET /ctrl-int/1/");ps(&x,what);ps(&x," HTTP/1.1\r\nHost: ");ipout(&x,ap_ip);pc(&x,':');pd(&x,ra_port);ps(&x,"\r\nActive-Remote: ");pd(&x,ra_key);ps(&x,"\r\n\r\n");
    if(s>=0){
        if(!send_all(s,rsb,x.n,1000,0)){
            for(i=0;i<20&&!(r=wait_fd(s,POLLIN,50));i++);
            r=nRecv(s,rsb,64,DONTWAIT);ok=r>9&&rsb[9]=='2';
        }
        nClose(s);
    }
    LOG("remote ");ps(&L,what);kv("ok",ok);lend(0);return ok;
}
static APART void ra_tick(u32 now){
    if(g_park&&g_moved&&ap_on&&!ra_on&&ra_sw!=sw_ms){
        if(tstate!=T_PLAY&&tstate!=T_TRANS)ra_sw=sw_ms;
        else if(ra_port&&ra_len&&ra_press("pause")){ra_on=1;ra_sw=sw_ms;ra_n=0;}
        else{                                              /* did not answer: up to 6 tries; no length = live: left alone */
            ra_say=1+(ra_port>0)+2*ra_len;
            if(ra_len)ra_ask();
            if(!ra_len||++ra_n>5||now_ms()-sw_ms>2500){ra_sw=sw_ms;ra_n=0;}
        }
        ra_try=0;return;
    }
    if(ra_say&&!calm){LOG(ra_on?"pause late":"no pause");kv("found",(ra_say-1)&1);kv("length",ra_say>2);lend(0);ra_say=0;}
    if(calm||now-ra_t<1000)return;
    if(ra_on&&!unsettled()){                               /* the phone may be asleep, or listen somewhere else by now: about a minute of tries */
        if((ra_port&&ra_press("play"))||ra_try>25)ra_on=0;
        else ra_ask();
        ra_t=now_ms();
    }else if(!ra_port&&ra_key&&ap_on&&(ra_try<10||now-ra_t>=10000)){ra_t=now;ra_ask();}
}
static APART void mdns_in(void){
    SA a;u32 l=16,n,o=12,k,q,hit=0;s32 r=nRecvFrom(ap_ms,rq,1500,DONTWAIT,&a,&l);const u8*d=(const u8*)rq;
    if(r<17)return;
    n=(u32)r;
    if(d[2]&0x80){if(a.ip==ap_ip)ra_answer(d,n);return;}
    q=(u32)d[4]<<8|d[5];if(q>40)q=40;
    while(q--&&!hit){
        char t[80],w[80];u32 m=0,p=o,j=0,ty;SB x;
        for(;;){                                           /* name, with references to earlier ones */
            u32 c;if(p>=n)return;
            c=d[p++];
            if(!c){if(!j)o=p;break;}
            if(c>=0xc0){if(p>=n||++j>8)return;if(j==1)o=p+1;p=(c&63)<<8|d[p];continue;}
            if(c>63||p+c>n)return;
            if(m&&m<79)t[m++]='.';
            while(c--){char z=(char)d[p++];if(z>='A'&&z<='Z')z+=32;if(m<79)t[m++]=z;}
        }
        t[m]=0;if(o+4>n)return;
        ty=(u32)d[o]<<8|d[o+1];o+=4;
        for(k=0;k<4&&!hit;k++){
            if(ty!=255&&(k<2?ty!=12:k==2?ty!=33&&ty!=16:ty!=1))continue;
            x.p=w;x.n=0;x.cap=80;x.over=0;w[0]=0;mtext(&x,k);
            for(p=0;w[p];p++){char z=w[p];if(z>='A'&&z<='Z')z+=32;if(z!=t[p])break;}
            if(!w[p]&&!t[p])hit=1;
        }
    }
    if(hit&&!calm&&now_ms()-ap_tq>=800)mdns_send(0);
}
/* ---- session */
static void ap_shut(u32 i){if(ap_c[i]>=0){nClose(ap_c[i]);ap_c[i]=-1;}}
static void ap_end(u32 shut){                              /* sound off, sockets closed; shut: also hang up */
    u32 t=now_ms(),i;
    if(ap_on){ap_quit=1;hw_sync();while(ap_on&&now_ms()-t<8000)msleep(5);LOG("airplay end");kv("packets",ap_rx);ap_count();lend(0);}
    for(i=0;i<3;i++)if(ap_s[i]>=0){nClose(ap_s[i]);ap_s[i]=-1;}
    if(ap_own<2){i=ap_own;ap_own=9;if(shut)ap_shut(i);}
    song[0]=0;song_new=0;set_gain();
}
static void ap_down(void){ap_end(1);ap_shut(0);ap_shut(1);if(ap_ls>=0){nClose(ap_ls);ap_ls=-1;}if(ap_ms>=0){nClose(ap_ms);ap_ms=-1;}ap_port=0;}
static APART u32 ap_up(void){                                    /* 0 = ok, else the step that failed */
    SA a;u32 one=1,ttl=255,mr[2],i;s32 r=-1;
    ap_ls=nSocket(2,1,0);if(ap_ls<0)return 1;
    nSetOpt(ap_ls,0xffff,4,&one,4);memset(&a,0,sizeof a);a.len=16;a.fam=2;
    for(i=0;i<10&&r<0;i++){a.port=(u16)(5000+i);r=nBind(ap_ls,&a,16);}
    if(r<0||nListen(ap_ls,5)<0)return 2;
    nSetOpt(ap_ls,0xffff,0x1100,&one,4);ap_port=a.port;
    ap_ms=nSocket(2,2,0);if(ap_ms<0)return 3;
    nSetOpt(ap_ms,0xffff,4,&one,4);nSetOpt(ap_ms,0xffff,0x200,&one,4);nSetOpt(ap_ms,0xffff,0x1100,&one,4);
    a.port=5353;if(nBind(ap_ms,&a,16)<0)return 4;
    mr[0]=MDNS;mr[1]=my_ip;if(nSetOpt(ap_ms,0,12,mr,8)<0){mr[1]=0;if(nSetOpt(ap_ms,0,12,mr,8)<0)return 5;}
    nSetOpt(ap_ms,0,9,&my_ip,4);nSetOpt(ap_ms,0,10,&ttl,4);
    ap_ann=3;return 0;
}
static APART u32 ap_sdp(const char*s){                           /* what will be sent; 0 = ok */
    const char*p;u32 i,n;u8*w=(u8*)rsb;
    ap_pcm=0;ap_enc=0;p=find(s,"a=fmtp:");
    if(has(s,"AppleLossless")&&p){
        u32 v[7];p+=7;for(i=0;i<7;i++){while(*p==' ')p++;v[i]=num(p);while(*p>='0'&&*p<='9')p++;}
        if(v[1]!=352||v[3]!=16||v[4]>255||v[5]>255||!v[6]||v[6]>15)return 2;   /* type, samples, version, bits, then history, start, limit */
        ap_fmt[0]=v[5];ap_fmt[1]=v[4];ap_fmt[2]=v[6];
        while(*p==' ')p++;
        if(num(p)!=2)return 2;
    }else if(has(s,"L16/44100/2"))ap_pcm=1;
    else return 1;
    p=find(s,"a=rsaaeskey:");
    if(p){
        n=b64d(w,p+12,256);p=find(s,"a=aesiv:");
        if(n!=256||!p||b64d((u8*)ap_iv,p+8,16)!=16)return 3;
        if(!air_key(w,ap_k,w+512))return 4;
        ap_enc=1;
    }else if(has(s,"aeskey:"))return 5;
    return 0;
}
static APART u32 ap_open(const char*t){                          /* three datagram sockets */
    const char*c=t?find(t,"control_port="):0,*k=t?find(t,"timing_port="):0;u32 i,j,one=1,sz;SA a;
    if(!c||!k)return 1;
    ap_cport=num(c+13);ap_tport=num(k+12);if(!ap_cport||ap_cport>65535||!ap_tport||ap_tport>65535)return 1;
    memset(&a,0,sizeof a);a.len=16;a.fam=2;
    for(i=0;i<3;i++){
        s32 r=-1;if((ap_s[i]=nSocket(2,2,0))<0)return 2;
        nSetOpt(ap_s[i],0xffff,0x1100,&one,4);
        if(!i){sz=0x18000;if(nSetOpt(ap_s[0],0xffff,0x1002,&sz,4)<0){sz=0x10000;nSetOpt(ap_s[0],0xffff,0x1002,&sz,4);}}   /* half a second while a game keeps the processor busy */
        for(j=0;j<20&&r<0;j++){a.port=(u16)(6001+i+3*j);r=nBind(ap_s[i],&a,16);}
        if(r<0)return 3;
        ap_ts=i?ap_ts:0;ap_ts|=(j-1)<<(8*i);
    }
    return 0;
}
static APART void ap_name(const char*d,u32 n){                   /* title and artist out of the phone's list */
    const char*t=0,*a=0;u32 i=0,tn=0,an=0,k;SB x,y;char o[200];
    while(i+8<=n){
        const u8*p=(const u8*)d+i;u32 z=(u32)p[4]<<24|(u32)p[5]<<16|(u32)p[6]<<8|p[7];const char*q=d+i;i+=8;
        if(q[0]=='m'&&q[1]=='l'&&q[2]=='i'&&q[3]=='t')continue;   /* container: look inside */
        if(z>n-i)break;
        if(q[0]=='m'&&q[1]=='i'&&q[2]=='n'&&q[3]=='m'){t=d+i;tn=z;}
        if(q[0]=='a'&&q[1]=='s'&&q[2]=='a'&&q[3]=='r'){a=d+i;an=z;}
        i+=z;
    }
    while(tn&&*t==' '){t++;tn--;}
    if(!tn)return;
    y.p=o;y.n=0;y.cap=sizeof o;y.over=0;ps(&y,"Now Playing:\n");
    for(k=0;k<2;k++){                                      /* through the same clean-up as over DLNA */
        const char*s=k?a:t;u32 m=k?an:tn;if(m>500)m=500;
        if(!m)continue;
        x.p=rsb;x.n=0;x.cap=4096;x.over=0;rsb[0]=0;
        for(i=0;i<m&&s[i];i++){if(s[i]=='<')ps(&x,"&lt;");else if(s[i]=='&')ps(&x,"&amp;");else pc(&x,s[i]);}
        if(k)ps(&y," - ");
        part(&y,rsb,k?70:96);
    }
    for(i=0;o[i]&&o[i]==song[i];i++);
    if(o[i]==song[i])return;                               /* sent several times per song */
    ra_h=1;for(i=0;i<sizeof song;i++){((volatile char*)song)[i]=i<=y.n?o[i]:0;if(i<y.n)ra_h=ra_h*31+(u8)o[i];}
    song_new=1;ap_t=now_ms();if(!ra_len||ap_t-ra_pt>2000)ra_len=ra_h==ra_good;   /* after a pause some apps do not send the length again: same title = as before */
    if(ra_len)ra_good=ra_h;
}
static u32 ap_seq(void){const char*v=hdr(rq,"rtp-info:");v=v?find(v,"seq="):0;return v?num(v+4)&0xffff:0x10000;}
static u32 is(const char*m){u32 i;for(i=0;m[i];i++)if(rq[i]!=m[i])return 0;return rq[i]==' ';}
/* one message is complete in rq: header, body of n bytes. 0 = hang up */
static u32 ap_msg(u32 c,char*body,u32 n){
    SB x,h;char ex[160];const char*v,*st="200 OK",*ty=hdr(rq,"content-type:");u32 i,bye=0,sg=0,e=0;s32 r;u8*w=(u8*)rsb+8192;
    h.p=ex;h.n=0;h.cap=sizeof ex;h.over=0;ex[0]=0;
    if(is("OPTIONS"))ps(&h,"Public: ANNOUNCE, SETUP, RECORD, PAUSE, FLUSH, TEARDOWN, OPTIONS, GET_PARAMETER, SET_PARAMETER\r\n");
    else if(is("ANNOUNCE")){
        ra_on=ra_len=0;ap_end(ap_own!=c);halt();                          /* the last one to start wins, over AirPlay and over DLNA */
        e=ap_sdp(body);LOG("airplay announce");kv("compressed",!ap_pcm);kv("encrypted",ap_enc);if(e)kv("refused",e);lend(0);
        if(e)st="415" WHY(" Unsupported Media Type");else{
            const char*q=hdr(rq,"dacp-id:"),*k=hdr(rq,"active-remote:");
            ap_own=c;ap_ip=ap_peer[c];ra_try=0;ra_h=0;ra_key=q&&k?num(k):0;
            e=ap_ip;if(q)for(i=0;i<19&&q[i]>' ';i++){e=e*31+(u8)q[i];((volatile char*)ra_id)[i]=q[i],((volatile char*)ra_id)[i+1]=0;}
            if(e!=ra_ip){ra_ip=e;ra_port=0;}e=0;           /* the same phone again: its port stays known until it does not answer there */
        }
    }else if(is("SETUP")){
        if(ap_own!=c||ap_on)st="455" WHY(" Method Not Valid In This State");
        else{
            for(i=0;i<3;i++)if(ap_s[i]>=0){nClose(ap_s[i]);ap_s[i]=-1;}
            e=ap_open(hdr(rq,"transport:"));
            if(e){st="451" WHY(" Parameter Not Understood");LOG("airplay setup");kv("refused",e);lend(0);}
            else{ps(&h,"Transport: RTP/AVP/UDP;unicast;mode=record;control_port=");pd(&h,6002+3*(ap_ts>>8&255));ps(&h,";timing_port=");pd(&h,6003+3*(ap_ts>>16&255));ps(&h,";server_port=");pd(&h,6001+3*(ap_ts&255));ps(&h,"\r\nSession: 1\r\n");}
        }
    }else if(is("RECORD")){
        if(ap_own!=c||ap_s[2]<0)st="455" WHY(" Method Not Valid In This State");
        else{
            if(!ap_on){ap_quit=0;ap_flush=0;hw_sync();ap_on=1;set_gain();issue(C_AIR,0);ap_seen=now_ms();ap_seenrx=0;}
            ap_fseq=ap_seq();hw_sync();ap_flush=1;ps(&h,"Audio-Latency: 11025\r\n");
        }
    }else if(is("FLUSH")||is("PAUSE")){if(ap_own==c&&ap_on){ap_fseq=ap_seq();hw_sync();ap_flush=1;}}
    else if(is("TEARDOWN")){if(ap_own==c)ap_end(0);bye=1;}
    else if(is("SET_PARAMETER")){
        if(ty&&has(ty,"text/parameters")&&(v=find(body,"volume:"))){
            u32 neg=0,q;v+=7;while(*v==' ')v++;
            if(*v=='-'){neg=1;v++;}
            q=num(v);if(q>1000)q=1000;
            q*=100;while(*v>='0'&&*v<='9')v++;
            if(v[0]=='.'&&v[1]>='0'&&v[1]<='9'){q+=(u32)(v[1]-'0')*10;if(v[2]>='0'&&v[2]<='9')q+=(u32)(v[2]-'0');}
            if(ap_own==c||ap_own==9){ap_vol=neg?q>3000&&q<10000?3000:q:0;set_gain();}
        }else if(ap_own==c&&(v=find(body,"progress:"))){   /* start / now / end in samples; nothing or 0 = live */
            u32 q;v+=9;while(*v==' ')v++;
            q=num(v);while(*v>='0'&&*v<='9')v++;
            if(*v=='/')v=find(v+1,"/");
            q=v?num(v+1)-q:0;ra_len=q>44100&&q<44100u*43200;ra_pt=now_ms();if(ra_len)ra_good=ra_h;else if(ra_good==ra_h)ra_good=0;
        }else if(ty&&ty[0]=='a'&&has(ty,"x-dmap-tagged")&&ap_own==c)ap_name(body,n);
    }else if(is("GET_PARAMETER"))sg=n&&has(body,"volume");
    else if(!is("POST")||!has(rq,"/feedback"))st="501" WHY(" Not Implemented");
    v=hdr(rq,"apple-challenge:");
    if(v){
        for(i=0;i<32;i++)((volatile u8*)w)[224+i]=0;
        i=b64d(w+224,v,16);
        if(i&&i<=16){for(e=0;e<4;e++){w[224+i+e]=(u8)(my_ip>>(24-8*e));w[230+i+e]=(u8)(my_ip>>(24-8*e));}w[228+i]=2;w[229+i]=0x50;air_sign(w);}else v=0;
    }
    x.p=rsb;x.n=0;x.cap=8000;x.over=0;ps(&x,"RTSP/1.0 ");ps(&x,st);ps(&x,"\r\nCSeq: ");
    {const char*q=hdr(rq,"cseq:");pd(&x,q?num(q):0);}
    ps(&x,"\r\nServer: AirTunes/105.1\r\n");
    if(v){ps(&x,"Apple-Response: ");b64e(&x,w,256);ps(&x,"\r\n");}
    ps(&x,ex);
    if(sg){
        SB z;char t[40];z.p=t;z.n=0;z.cap=40;z.over=0;ps(&z,ap_vol?"volume: -":"volume: ");pd(&z,ap_vol/100);pc(&z,'.');pd(&z,ap_vol/10%10);pd(&z,ap_vol%10);ps(&z,"0000\r\n");
        ps(&x,"Content-Type: text/parameters\r\nContent-Length: ");pd(&x,z.n);ps(&x,"\r\n\r\n");ps(&x,t);
    }else ps(&x,"\r\n");
    r=send_all(ap_c[c],rsb,x.n,2000,0);
    if(ap_own==c)ap_seen=now_ms();
    return !r&&!bye;
}
/* reads all that is there; big bodies (pictures) are thrown away */
static APART void ap_read(u32 c){
    u32 n=0,hl=0,need=0,got=0,t=now_ms();char*e=0;s32 r;
    for(;;){
        if(n&&!e&&(e=(char*)find(rq,"\r\n\r\n"))){const char*v=hdr(rq,"content-length:");hl=(u32)(e-rq)+4;need=v?num(v):0;got=n-hl;if(need>8000000)break;}
        if(e&&need>RQ_N-1-hl){
            if(got>=need){rq[hl]=0;if(!ap_msg(c,rq+hl,0))break;return;}
            r=wait_fd(ap_c[c],POLLIN,50);if(r<0||g_stop||now_ms()-t>8000)break;
            if(!r)continue;
            {u32 m=need-got;if(m>RQ_N-1-hl)m=RQ_N-1-hl;r=nRecv(ap_c[c],rq+hl,m,DONTWAIT);if(r<=0)break;got+=(u32)r;}
            continue;
        }
        if(e&&n>=hl+need){
            char z=rq[hl+need];u32 i;rq[hl+need]=0;if(!ap_msg(c,rq+hl,need))break;
            rq[hl+need]=z;n-=hl+need;for(i=0;i<n;i++)((volatile char*)rq)[i]=rq[hl+need+i];
            rq[n]=0;e=0;if(!n)return;
            continue;
        }
        if(n>=RQ_N-1)break;
        r=wait_fd(ap_c[c],POLLIN,50);if(r<0||g_stop||now_ms()-t>3000)break;
        if(!r)continue;
        r=nRecv(ap_c[c],rq+n,RQ_N-1-n,DONTWAIT);if(r<=0)break;
        n+=(u32)r;rq[n]=0;
    }
    if(ap_own==c)ap_end(1);else ap_shut(c);
}
static void ap_accept(void){
    SA a;u32 l=16,i,one=1;s32 s=nAccept(ap_ls,&a,&l);
    if(s<0)return;
    i=ap_c[0]<0?0:ap_c[1]<0?1:ap_own==0;ap_shut(i);nSetOpt(s,0xffff,0x1100,&one,4);ap_c[i]=s;ap_peer[i]=a.ip;
}
static void ap_tick(u32 now){
    ra_tick(now);
    if(ap_ann&&!calm&&now-ap_tq>=1000){ap_ann--;mdns_send(0);}
    if(ap_on){
        if(ap_rx!=ap_seenrx){ap_seenrx=ap_rx;ap_seen=now;}
        if((s32)(now-ap_seen)>40000){LOG("airplay: the phone is gone");lend(0);ap_end(1);}
    }
}
