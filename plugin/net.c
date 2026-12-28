/* main / network thread: finds the phone (SSDP), answers its commands (UPnP AV over HTTP), sends events, writes the log */
#include "plat.h"
#ifdef MEASURE
#include "meas.h"
#endif
#define LOGFILE "/dev_hdd0/tmp/ps3dlna.txt"
#define RQ_N 16384
#define RS_N 14336
#define META_N 6144
#define MCAST 0xeffffffau                                  /* 239.255.255.250 */
static u64 th_main,th_audio;u64 th_stream;static u32 main_ok;
static char rq[RQ_N],rsb[RS_N],uesc[2048],meta[META_N],lb[1024],hd[320];
static SB L={0,0,0,0};
static u32 my_ip,port,vol=100,mute,gmode,t0,lines,uri_gen;static s32 ls=-1,us=-1;static u32 deaf;
#ifdef SYNC
#define VER "2.9"
#else
#define VER "1.0.0"
#endif
#ifdef AIRPLAY
#include "air.h"
static u32 ap_vol;
#define APART __attribute__((noinline))                    /* their stack space only while they run */
#else
#define APART
#endif
typedef struct{u32 used,svc,sid,ip,port,seq,until,dirty,bad;char path[160];}SUB;
static SUB subs[6];static u32 sidn=1;
/* ---- log */
#ifdef AIRPLAY
static u32 calm;                                           /* the first 15 s of a game: no disk, no messages, no announcements, no calls into the XMB; only the phone gets its answers */
#else
#define calm 0
#endif
static void lbegin(void){L.p=lb;L.cap=sizeof lb;L.n=0;L.over=0;ps(&L,"t=");pd(&L,(now_ms()-t0)/1000);pc(&L,' ');}
#ifdef AIRPLAY
static __attribute__((noinline)) void LOG(const char*s){lbegin();ps(&L,s);}
#else
#define LOG(s) lbegin();ps(&L,s)
#endif
static void lend(u32 first){
    s32 fd=-1;u64 w=0;pc(&L,'\n');
    if(calm||lines++>3000)return;
    (void)first;                                           /* always appended: a crash log survives the next load */
    if(!fsOpen(LOGFILE,0x441,&fd,0,0)){fsWrite(fd,lb,L.n,&w);fsClose(fd);}
}
static void kv(const char*k,u32 v){pc(&L,' ');ps(&L,k);pc(&L,'=');pd(&L,v);}
static void ipout(SB*b,u32 ip){u32 i;for(i=0;i<4;i++){if(i)pc(b,'.');pd(b,ip>>(24-8*i)&255);}}
#ifdef AIRPLAY
static APART void ap_count(void){kv("lost",ap_lost);kv("again",ap_back);kv("damaged",ap_bad);kv("skipped",ap_skip);}
#endif
static void stats(void){
    u32 m[2];static u32 last;static u64 bl;u32 n=now_ms(),d=n-last;u64 b=a_busy;
    lbegin();kv("mode",gmode);kv("state",tstate);kv("err",g_err);kv("port",a_state);kv("late",a_late);kv("maxgap_ms",a_gap);kv("stalls",a_stall);kv("underruns",a_under);kv("reconnects",g_reconn);kv("guards",a_guard);
    kv("buffer_ms",(r_wr-r_rd)/48);kv("feeder_us_per_s",d?(u32)((b-bl)*10/798*1000/d):0);kv("longest_us",(u32)((u64)a_long*10/798));
    m[0]=m[1]=0;if(!lv2(352,(u64)m,0,0,0))kv("mem_free_kb",m[1]>>10);
    if(tstate==T_PLAY){ps(&L," from=");ps(&L,g_host);}
#ifdef AIRPLAY
    if(ap_on){kv("airplay_packets",ap_rx);ap_count();kv("level_ms",ap_level/48);kv("adjust",(u32)(ap_adj+1));kv("minus_db_x100",ap_vol);}
    if(ap_peak){kv("peak",ap_peak);kv("cut",ap_cut);ap_peak=0;}
#endif
    if(a_err){ps(&L," audio_err=0x");px(&L,a_err);}
    lend(0);last=n;bl=b;a_gap=0;a_long=0;
}
/* ---- commands to the stream thread */
static void issue(u32 c,u32 a){
    u32 t=now_ms();
    while(cmd&&!g_stop&&now_ms()-t<8000)msleep(5);
    cmd_arg=a;hw_sync();cmd=c;
    while(cmd&&!g_stop&&now_ms()-t<8000)msleep(5);
}
static void halt(void){u32 t=now_ms();if(tstate>T_STOP){issue(C_STOP,0);while(tstate>T_STOP&&!g_stop&&now_ms()-t<8000)msleep(5);}}
#ifdef AIRPLAY
extern volatile u32 ap_on;static u32 ap_gain(void);
extern volatile u32 s_wait,g_len;
static u32 dst(void){return ap_on?uri[0]?T_STOP:T_NONE:tstate==T_TRANS&&s_wait?T_PAUSE:tstate;}   /* what DLNA controllers see: stopped while AirPlay plays, paused while a game starts or ends */
#else
#define dst() tstate
#endif
static void set_gain(void){
#ifdef AIRPLAY
    if(ap_on){a_gain=ap_gain();return;}
#endif
    u32 g=vol*vol*65536/10000;if(mute)g=0;a_gain=g;}  /* 100 = samples unchanged; same level in a game (user's wish, 1.6) */
/* ---- XML */
static const char*XH="<?xml version=\"1.0\" encoding=\"utf-8\"?>";
static const char SVC[3][20]={"AVTransport","RenderingControl","ConnectionManager"};
static const char URN[]="urn:schemas-upnp-org:";
static void esc(SB*b,const char*s){for(;*s;s++){if(*s=='&')ps(b,"&amp;");else if(*s=='<')ps(b,"&lt;");else if(*s=='>')ps(b,"&gt;");else if(*s=='"')ps(b,"&quot;");else pc(b,*s);}}
static void uuid(SB*b){ps(b,"uuid:50533344-4c4e-4100-8000-0000");px(b,my_ip);}
static void tag(SB*b,const char*n,const char*v){pc(b,'<');ps(b,n);pc(b,'>');ps(b,v);ps(b,"</");ps(b,n);pc(b,'>');}
static void hms(SB*b,u32 ms){u32 s=ms/1000,m=s/60%60;pd(b,s/3600);pc(b,':');if(m<10)pc(b,'0');pd(b,m);pc(b,':');if(s%60<10)pc(b,'0');pd(b,s%60);}
static u32 pos_ms(void){u32 t=dst();return t==T_PLAY||t==T_PAUSE?base_ms+(u32)((u64)r_rd*1000/48000):t==T_TRANS?base_ms:0;}
static const char*sname(void){u32 t=dst();return t==T_NONE?"NO_MEDIA_PRESENT":t==T_STOP?"STOPPED":t==T_TRANS?"TRANSITIONING":t==T_PLAY?"PLAYING":"PAUSED_PLAYBACK";}
#ifdef AIRPLAY
#include "packed.h"
#define ptext pz
static void pz(SB*b,const char*s){const char*d;u32 c;for(;(c=(u8)*s);s++){if(c<128){pc(b,(char)c);continue;}for(d=DIC;c>128;d++)if(!*d)c--;pz(b,d);}}
static APART const char*whole(char*d,const char*s){SB x;x.p=d;x.n=0;x.cap=4096;x.over=0;pz(&x,s);return d;}
#else
#define whole(d,s) (s)
#define ptext ps
#define XB ":1</serviceType><serviceId>urn:upnp-org:serviceId:"
#define XC "</AbsTime><RelCount>2147483647</RelCount><AbsCount>2147483647</AbsCount>"
#define XK "<NextURI></NextURI><NextURIMetaData></NextURIMetaData><PlayMedium>NETWORK</PlayMedium><RecordMedium>NOT_IMPLEMENTED</RecordMedium><WriteStatus>NOT_IMPLEMENTED</WriteStatus>"
#define XL "<RcsID>0</RcsID><AVTransportID>0</AVTransportID><ProtocolInfo></ProtocolInfo><PeerConnectionManager></PeerConnectionManager><PeerConnectionID>-1</PeerConnectionID><Direction>Input</Direction><Status>OK</Status>"
#define XM "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:"
#define XN "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><s:Fault><faultcode>s:Client</faultcode><faultstring>UPnPError</faultstring><detail><UPnPError xmlns=\"urn:schemas-upnp-org:control-1-0\"><errorCode>"
#define XO "</errorCode><errorDescription>Error</errorDescription></UPnPError></detail></s:Fault></s:Body></s:Envelope>"
#define XP "Response></s:Body></s:Envelope>"
#define XQ "<e:propertyset xmlns:e=\"urn:schemas-upnp-org:event-1-0\">"
#define XR "<allowedValueRange><minimum>0</minimum><maximum>100</maximum><step>1</step></allowedValueRange>"
#define XS "<scpd xmlns=\"urn:schemas-upnp-org:service-1-0\"><specVersion><major>1</major><minor>0</minor></specVersion><actionList>"
#define XD "<root xmlns=\"urn:schemas-upnp-org:device-1-0\"><specVersion><major>1</major><minor>0</minor></specVersion><device><deviceType>"
#define XU "</UDN><dlna:X_DLNADOC xmlns:dlna=\"urn:schemas-dlna-org:device-1-0\">DMR-1.50</dlna:X_DLNADOC><serviceList>"
#define XA "</relatedStateVariable></argument>"
#define XI "</name><argumentList>"
#define XE "</actionList><serviceStateTable>"
#define XV "</direction><relatedStateVariable>"
#define XF "<e:property><LastChange>&lt;Event xmlns=&quot;urn:schemas-upnp-org:metadata-1-0/"
#define XG "/&quot;&gt;&lt;InstanceID val=&quot;0&quot;&gt;"
#define XJ "&lt;Volume channel=&quot;Master&quot; val=&quot;"
#define XW "&lt;Mute channel=&quot;Master&quot; val=&quot;"
#define XY "&lt;/InstanceID&gt;&lt;/Event&gt;</LastChange></e:property>"
#define XZ "</controlURL><eventSubURL>/e"
#define XX ".xml</SCPDURL><controlURL>/c"
#define YA "</eventSubURL></service>"
#define YB "</serviceList></device></root>"
#define XT "<stateVariable sendEvents=\""
static const char SINK[]="http-get:*:audio/mp4:*,http-get:*:audio/x-m4a:*,http-get:*:audio/m4a:*,http-get:*:audio/aac:*,http-get:*:audio/flac:*,http-get:*:audio/x-flac:*,http-get:*:audio/wav:*,http-get:*:audio/x-wav:*,http-get:*:audio/wave:*,http-get:*:audio/vnd.wave:*,http-get:*:audio/L16;rate=44100;channels=2:DLNA.ORG_PN=LPCM,http-get:*:audio/L16;rate=48000;channels=2:DLNA.ORG_PN=LPCM,http-get:*:audio/L16:*";
/* service descriptions in short form: action|i or o + argument=state variable|...; then variables: name:type:e(vented):first,allowed,values */
static const char ACT0[]=
"SetAVTransportURI|iInstanceID=A_ARG_TYPE_InstanceID|iCurrentURI=AVTransportURI|iCurrentURIMetaData=AVTransportURIMetaData;"
"GetMediaInfo|iInstanceID=A_ARG_TYPE_InstanceID|oNrTracks=NumberOfTracks|oMediaDuration=CurrentMediaDuration|oCurrentURI=AVTransportURI|oCurrentURIMetaData=AVTransportURIMetaData|oNextURI=NextAVTransportURI|oNextURIMetaData=NextAVTransportURIMetaData|oPlayMedium=PlaybackStorageMedium|oRecordMedium=RecordStorageMedium|oWriteStatus=RecordMediumWriteStatus;"
"GetTransportInfo|iInstanceID=A_ARG_TYPE_InstanceID|oCurrentTransportState=TransportState|oCurrentTransportStatus=TransportStatus|oCurrentSpeed=TransportPlaySpeed;"
"GetPositionInfo|iInstanceID=A_ARG_TYPE_InstanceID|oTrack=CurrentTrack|oTrackDuration=CurrentTrackDuration|oTrackMetaData=CurrentTrackMetaData|oTrackURI=CurrentTrackURI|oRelTime=RelativeTimePosition|oAbsTime=AbsoluteTimePosition|oRelCount=RelativeCounterPosition|oAbsCount=AbsoluteCounterPosition;"
"GetDeviceCapabilities|iInstanceID=A_ARG_TYPE_InstanceID|oPlayMedia=PossiblePlaybackStorageMedia|oRecMedia=PossibleRecordStorageMedia|oRecQualityModes=PossibleRecordQualityModes;"
"GetTransportSettings|iInstanceID=A_ARG_TYPE_InstanceID|oPlayMode=CurrentPlayMode|oRecQualityMode=CurrentRecordQualityMode;"
"GetCurrentTransportActions|iInstanceID=A_ARG_TYPE_InstanceID|oActions=CurrentTransportActions;"
"Stop|iInstanceID=A_ARG_TYPE_InstanceID;Play|iInstanceID=A_ARG_TYPE_InstanceID|iSpeed=TransportPlaySpeed;Pause|iInstanceID=A_ARG_TYPE_InstanceID;"
"Seek|iInstanceID=A_ARG_TYPE_InstanceID|iUnit=A_ARG_TYPE_SeekMode|iTarget=A_ARG_TYPE_SeekTarget;Next|iInstanceID=A_ARG_TYPE_InstanceID;Previous|iInstanceID=A_ARG_TYPE_InstanceID;";
static const char VAR0[]=
"LastChange:string:e;TransportState:string::STOPPED,PLAYING,TRANSITIONING,PAUSED_PLAYBACK,NO_MEDIA_PRESENT;TransportStatus:string::OK,ERROR_OCCURRED;TransportPlaySpeed:string::1;"
"PlaybackStorageMedium:string:;RecordStorageMedium:string:;PossiblePlaybackStorageMedia:string:;PossibleRecordStorageMedia:string:;CurrentPlayMode:string::NORMAL;RecordMediumWriteStatus:string:;"
"CurrentRecordQualityMode:string:;PossibleRecordQualityModes:string:;NumberOfTracks:ui4:;CurrentTrack:ui4:;CurrentTrackDuration:string:;CurrentMediaDuration:string:;CurrentTrackMetaData:string:;"
"CurrentTrackURI:string:;AVTransportURI:string:;AVTransportURIMetaData:string:;NextAVTransportURI:string:;NextAVTransportURIMetaData:string:;RelativeTimePosition:string:;AbsoluteTimePosition:string:;"
"RelativeCounterPosition:i4:;AbsoluteCounterPosition:i4:;CurrentTransportActions:string:;A_ARG_TYPE_SeekMode:string::REL_TIME,ABS_TIME,TRACK_NR;A_ARG_TYPE_SeekTarget:string:;A_ARG_TYPE_InstanceID:ui4:;";
static const char ACT1[]=
"ListPresets|iInstanceID=A_ARG_TYPE_InstanceID|oCurrentPresetNameList=PresetNameList;SelectPreset|iInstanceID=A_ARG_TYPE_InstanceID|iPresetName=A_ARG_TYPE_PresetName;"
"GetMute|iInstanceID=A_ARG_TYPE_InstanceID|iChannel=A_ARG_TYPE_Channel|oCurrentMute=Mute;SetMute|iInstanceID=A_ARG_TYPE_InstanceID|iChannel=A_ARG_TYPE_Channel|iDesiredMute=Mute;"
"GetVolume|iInstanceID=A_ARG_TYPE_InstanceID|iChannel=A_ARG_TYPE_Channel|oCurrentVolume=Volume;SetVolume|iInstanceID=A_ARG_TYPE_InstanceID|iChannel=A_ARG_TYPE_Channel|iDesiredVolume=Volume;";
static const char VAR1[]="LastChange:string:e;PresetNameList:string:;Mute:boolean:;Volume:ui2:r;A_ARG_TYPE_Channel:string::Master;A_ARG_TYPE_PresetName:string::FactoryDefaults;A_ARG_TYPE_InstanceID:ui4:;";
static const char ACT2[]=
"GetProtocolInfo|oSource=SourceProtocolInfo|oSink=SinkProtocolInfo;GetCurrentConnectionIDs|oConnectionIDs=CurrentConnectionIDs;"
"GetCurrentConnectionInfo|iConnectionID=A_ARG_TYPE_ConnectionID|oRcsID=A_ARG_TYPE_RcsID|oAVTransportID=A_ARG_TYPE_AVTransportID|oProtocolInfo=A_ARG_TYPE_ProtocolInfo|oPeerConnectionManager=A_ARG_TYPE_ConnectionManager|oPeerConnectionID=A_ARG_TYPE_ConnectionID|oDirection=A_ARG_TYPE_Direction|oStatus=A_ARG_TYPE_ConnectionStatus;";
static const char VAR2[]="SourceProtocolInfo:string:e;SinkProtocolInfo:string:e;CurrentConnectionIDs:string:e;A_ARG_TYPE_ConnectionStatus:string::OK,ContentFormatMismatch,InsufficientBandwidth,UnreliableChannel,Unknown;A_ARG_TYPE_ConnectionManager:string:;"
"A_ARG_TYPE_Direction:string::Input,Output;A_ARG_TYPE_ProtocolInfo:string:;A_ARG_TYPE_ConnectionID:i4:;A_ARG_TYPE_AVTransportID:i4:;A_ARG_TYPE_RcsID:i4:;";
#endif
static void scpd(SB*b,u32 k){
    const char*s=whole(rq+8192,k==0?ACT0:k==1?ACT1:ACT2);
    ps(b,XH);ptext(b,XS);
    while(*s){
        ps(b,"<action><name>");while(*s!='|')pc(b,*s++);
        ptext(b,XI);
        while(*s=='|'){
            u32 in=s[1]=='i';s+=2;ps(b,"<argument><name>");while(*s!='=')pc(b,*s++);
            s++;ps(b,"</name><direction>");ps(b,in?"in":"out");ptext(b,XV);while(*s!='|'&&*s!=';')pc(b,*s++);
            ptext(b,XA);
        }
        s++;ps(b,"</argumentList></action>");
    }
    ptext(b,XE);s=whole(rq+8192,k==0?VAR0:k==1?VAR1:VAR2);
    while(*s){
        const char*n=s,*t;u32 e;while(*s!=':')s++;
        t=++s;while(*s!=':')s++;
        s++;e=*s;ptext(b,XT);ps(b,e=='e'?"yes":"no");ps(b,"\"><name>");while(*n!=':')pc(b,*n++);
        ps(b,"</name><dataType>");while(*t!=':')pc(b,*t++);
        ps(b,"</dataType>");
        if(e=='r')ptext(b,XR);
        if(e!=':'&&e!=';')s++;
        if(*s==':'){
            s++;ps(b,"<allowedValueList>");
            while(*s!=';'){ps(b,"<allowedValue>");while(*s!=','&&*s!=';')pc(b,*s++);ps(b,"</allowedValue>");if(*s==',')s++;}
            ps(b,"</allowedValueList>");
        }
        s++;ps(b,"</stateVariable>");
    }
    ps(b,"</serviceStateTable></scpd>");
}
#ifdef AIRPLAY
#define FNAME "PlayStation 3"
#else
#define FNAME "PS3 Speaker"
#endif
static void devdesc(SB*b){
    u32 k;ps(b,XH);ptext(b,XD);ps(b,URN);
    ps(b,"device:MediaRenderer:1</deviceType><friendlyName>" FNAME "</friendlyName><manufacturer>Homebrew</manufacturer><modelName>PS3 DLNA Speaker</modelName><modelNumber>1</modelNumber><UDN>");uuid(b);
    ptext(b,XU);
    for(k=0;k<3;k++){
        ps(b,"<service><serviceType>");ps(b,URN);ps(b,"service:");ps(b,SVC[k]);ptext(b,XB);ps(b,SVC[k]);
        ps(b,"</serviceId><SCPDURL>/s");pd(b,k);ptext(b,XX);pd(b,k);ptext(b,XZ);pd(b,k);ptext(b,YA);
    }
    ptext(b,YB);
}
/* ---- requests */
static char*arg(char*body,const char*name){                /* text between <name...> and </name>; cut out in place */
    char*p=body;u32 i,n=slen(name);
    while((p=(char*)find(p,name))){
        char*q=p+n;
        if(p>body&&p[-1]=='<'&&(*q=='>'||*q=='/'||*q==' ')){
            while(*q&&*q!='>')q++;
            if(!*q)return 0;
            if(q[-1]=='/'){q[0]=0;return q;}
            q++;for(i=0;q[i]&&q[i]!='<';i++);
            return q;                                      /* ends at '<' */
        }
        p+=n;
    }
    return 0;
}
static u32 copy(char*d,const char*s,u32 cap){u32 i=0;d[0]=0;if(!s)return 1;for(;s[i]&&s[i]!='<';i++){if(i+1>=cap){d[0]=0;return 0;}d[i]=s[i];}d[i]=0;return 1;}
static u32 unesc(char*d,const char*s,u32 cap){
    u32 n=0;
    while(*s){
        u32 c=(u8)*s;
        if(c=='&'){
            const char*e=s+1;c=0;
            if(*e=='#'){u32 h=e[1]=='x'||e[1]=='X';e+=h?2:1;while(*e&&*e!=';'){u32 x=(u8)*e++;c=h?c*16+(x>='a'?x-87:x>='A'?x-55:x-48):c*10+x-48;}}
            else if(e[0]=='a'&&e[1]=='m')c='&';else if(e[0]=='l')c='<';else if(e[0]=='g')c='>';else if(e[0]=='q')c='"';else if(e[0]=='a')c='\'';
            while(*e&&*e!=';')e++;
            if(!*e||c<32||c>126)return 0;
            s=e;
        }
        if(c<=32||n+3>=cap)return 0;                       /* no blanks or line ends may get into the request */
        if(c>126){d[n++]='%';d[n++]="0123456789ABCDEF"[c>>4];d[n++]="0123456789ABCDEF"[c&15];}   /* accents in file names */
        else d[n++]=(char)c;
        s++;
    }
    d[n]=0;return 1;
}
static void head(SB*b,const char*status,u32 len,const char*extra){
    ps(b,"HTTP/1.1 ");ps(b,status);ps(b,"\r\nContent-Type: text/xml; charset=\"utf-8\"\r\nContent-Length: ");pd(b,len);ps(b,"\r\nConnection: close\r\nEXT:\r\nServer: PS3/4 UPnP/1.0 DLNA-Speaker/1.0\r\n");ps(b,extra);ps(b,"\r\n");
}
static void reply(s32 s,const char*status,SB*body,const char*extra,u32 headonly){
    SB h;h.p=hd;h.n=0;h.cap=sizeof hd;h.over=0;head(&h,status,body?body->n:0,extra);
    if(!send_all(s,hd,h.n,2000,0)&&body&&!headonly)send_all(s,body->p,body->n,3000,0);
}
#ifdef SONG
static char song[200];static u32 song_new;                 /* "Now Playing:", new line, "track - artist"; shown once when the track has really started */
/* text up to '<' or the end: entities -> UTF-8, broken bytes -> '?', at most cap - 1 bytes and never half a character. Works in place. 1 = everything fitted */
static u32 plain(char*d,const char*s,u32 cap){
    u32 n=0,i;
    while(*s&&*s!='<'){
        u32 c=(u8)*s,k=1;char o[4];
        if(c=='&'){
            const char*e=s+1;u32 v=0;
            if(*e=='#'){u32 h=e[1]=='x'||e[1]=='X';e+=h?2:1;while(*e&&*e!=';'&&v<0x110000){u32 x=(u8)*e,y;if(x>='0'&&x<='9')y=x-48;else if(h&&(x|32)>='a'&&(x|32)<='f')y=(x|32)-87;else break;v=v*(h?16:10)+y;e++;}}
            else if(e[0]=='a'&&e[1]=='m'&&e[2]=='p'){v='&';e+=3;}else if(e[0]=='l'&&e[1]=='t'){v='<';e+=2;}else if(e[0]=='g'&&e[1]=='t'){v='>';e+=2;}
            else if(e[0]=='q'&&e[1]=='u'&&e[2]=='o'&&e[3]=='t'){v='"';e+=4;}else if(e[0]=='a'&&e[1]=='p'&&e[2]=='o'&&e[3]=='s'){v='\'';e+=4;}
            if(*e==';'&&v){s=e+1;c=v;}else s++;             /* a lone & stays what it is */
        }else if(c<128)s++;
        else{
            u32 m=c>=0xc2&&c<0xe0?1:c>=0xe0&&c<0xf0?2:c>=0xf0&&c<0xf5?3:0;s++;
            for(i=0;i<m&&((u8)s[i]&0xc0)==0x80;i++);
            if(!m||i<m)c='?';else{c&=0x3fu>>m;while(m--)c=c<<6|((u8)*s++&63);}
        }
        if(c<32||c==127)c=' ';
        if(c>0x10ffff||(c>=0xd800&&c<0xe000))c='?';
        if(c<128)o[0]=(char)c;
        else if(c<0x800){k=2;o[0]=(char)(0xc0|c>>6);o[1]=(char)(0x80|(c&63));}
        else if(c<0x10000){k=3;o[0]=(char)(0xe0|c>>12);o[1]=(char)(0x80|(c>>6&63));o[2]=(char)(0x80|(c&63));}
        else{k=4;o[0]=(char)(0xf0|c>>18);o[1]=(char)(0x80|(c>>12&63));o[2]=(char)(0x80|(c>>6&63));o[3]=(char)(0x80|(c&63));}
        if(n+k>=cap){d[n]=0;return 0;}
        for(i=0;i<k;i++)((volatile char*)d)[n++]=o[i];
    }
    d[n]=0;return 1;
}
static void part(SB*b,const char*s,u32 cap){static char t[100];u32 all;while(*s==' ')s++;all=plain(t,s,cap);ps(b,t);if(!all)ps(b,"...");}
static void song_name(char*m){                             /* the song's details as the phone sent them: XML inside XML */
    char*t,*a;SB b;song[0]=0;song_new=0;
    if(!m)return;
    plain(m,m,RQ_N);t=arg(m,"dc:title");a=arg(m,"upnp:artist");if(!a||!*a||*a=='<')a=arg(m,"dc:creator");
    if(!t||!*t||*t=='<')return;
    b.p=song;b.n=0;b.cap=sizeof song;b.over=0;
    ps(&b,"Now Playing:\n");part(&b,t,96);
    if(a&&*a&&*a!='<'){ps(&b," - ");part(&b,a,70);}
    song_new=1;
}
#endif
#ifdef AIRPLAY
#include "airnet.inc"
#endif
static u32 same(const char*a,const char*b){while(*b)if(*a++!=*b++)return 0;return !(*a>='A'&&*a<='Z')&&!(*a>='a'&&*a<='z');}
static u32 parse_time(const char*s,u32*ok){u32 v=0,p=0,f=0;*ok=0;for(;*s&&*s!='<'&&*s!='.';s++){if(*s==':'){v=v*60+p;p=0;f++;}else if(*s>='0'&&*s<='9')p=p*10+(u32)(*s-'0');else return 0;}if(f!=2)return 0;*ok=1;return(v*60+p)*1000;}
/* 0 = done, otherwise a UPnP error number; output arguments go to b */
static u32 action(SB*b,u32 svc,const char*a,char*body){
    if(svc==0){
        u32 t=dst();
#ifdef AIRPLAY
        if(same(a,"SetAVTransportURI")||same(a,"Play")){ra_on=0;if(ap_own<2)ap_end(1);}
#endif
        if(same(a,"SetAVTransportURI")){
            char*u=arg(body,"CurrentURI"),*m=arg(body,"CurrentURIMetaData");
            halt();
            if(!u||!copy(uesc,u,sizeof uesc)||!unesc(uri,uesc,sizeof uri)){uesc[0]=0;uri[0]=0;tstate=T_NONE;uri_gen++;return 716;}
            {SB q;q.p=uesc;q.n=0;q.cap=sizeof uesc;q.over=0;uesc[0]=0;esc(&q,uri);if(q.over){uesc[0]=0;uri[0]=0;tstate=T_NONE;uri_gen++;return 716;}}   /* always well-formed again */
            copy(meta,m,sizeof meta);                      /* kept in its escaped form; too long = left out */
            dur_ms=0;base_ms=0;tstate=uri[0]?T_STOP:T_NONE;uri_gen++;
#ifdef AIRPLAY
            {const char*d=find(meta,"duration=");g_len=0;if(d)for(d+=9;*d&&*d!='.'&&*d!=' '&&*d!='>';d++)if(*d>='1'&&*d<='9')g_len=1;}   /* 0:00:00 or nothing: maybe live */
#endif
#ifdef SONG
            song_name(m);
#endif
            LOG("uri ");ps(&L,uri);lend(0);return 0;
        }
        if(same(a,"Play")){if(!uri[0])return 701;issue(C_PLAY,0);return 0;}
        if(same(a,"Pause")){if(t!=T_PLAY&&t!=T_TRANS&&t!=T_PAUSE)return 701;issue(C_PAUSE,0);return 0;}
        if(same(a,"Stop")){halt();return 0;}
        if(same(a,"Seek")){
            char*u=arg(body,"Unit"),*g=arg(body,"Target");u32 ok=0,v=0;
            if(!u||!g)return 402;
            if(same(u,"TRACK_NR"))ok=1;
            else if(same(u,"REL_TIME")||same(u,"ABS_TIME")){v=parse_time(g,&ok);if(!ok)return 711;}
            if(!ok)return 710;
            if(t<=T_STOP)return 701;
            issue(C_SEEK,v);return 0;
        }
        if(same(a,"Next")||same(a,"Previous"))return 711;
        if(same(a,"GetTransportInfo")){tag(b,"CurrentTransportState",sname());tag(b,"CurrentTransportStatus",g_err?"ERROR_OCCURRED":"OK");tag(b,"CurrentSpeed","1");return 0;}
        if(same(a,"GetPositionInfo")){
            ps(b,"<Track>");pd(b,uri[0]!=0);ps(b,"</Track><TrackDuration>");hms(b,dur_ms);ps(b,"</TrackDuration>");tag(b,"TrackMetaData",meta);tag(b,"TrackURI",uesc);
            ps(b,"<RelTime>");hms(b,pos_ms());ps(b,"</RelTime><AbsTime>");hms(b,pos_ms());ptext(b,XC);return 0;
        }
        if(same(a,"GetMediaInfo")){
            ps(b,"<NrTracks>");pd(b,uri[0]!=0);ps(b,"</NrTracks><MediaDuration>");hms(b,dur_ms);ps(b,"</MediaDuration>");tag(b,"CurrentURI",uesc);tag(b,"CurrentURIMetaData",meta);
            ptext(b,XK);return 0;
        }
        if(same(a,"GetDeviceCapabilities")){tag(b,"PlayMedia","NETWORK");tag(b,"RecMedia","NOT_IMPLEMENTED");tag(b,"RecQualityModes","NOT_IMPLEMENTED");return 0;}
        if(same(a,"GetTransportSettings")){tag(b,"PlayMode","NORMAL");tag(b,"RecQualityMode","NOT_IMPLEMENTED");return 0;}
        if(same(a,"GetCurrentTransportActions")){tag(b,"Actions",t==T_PLAY||t==T_TRANS?"Pause,Stop,Seek":t==T_PAUSE?"Play,Stop,Seek":t==T_STOP?"Play,Stop":"");return 0;}
    }else if(svc==1){
        if(same(a,"GetVolume")){ps(b,"<CurrentVolume>");pd(b,vol);ps(b,"</CurrentVolume>");return 0;}
        if(same(a,"SetVolume")){char*v=arg(body,"DesiredVolume");if(!v||*v<'0'||*v>'9')return 402;vol=num(v);if(vol>100)vol=100;set_gain();return 0;}
        if(same(a,"GetMute")){tag(b,"CurrentMute",mute?"1":"0");return 0;}
        if(same(a,"SetMute")){char*v=arg(body,"DesiredMute");if(!v)return 402;mute=*v=='1'||*v=='t'||*v=='T'||*v=='y'||*v=='Y';set_gain();return 0;}
        if(same(a,"ListPresets")){tag(b,"CurrentPresetNameList","FactoryDefaults");return 0;}
        if(same(a,"SelectPreset"))return 0;
    }else{
        if(same(a,"GetProtocolInfo")){tag(b,"Source","");tag(b,"Sink",whole(lb,SINK));return 0;}
        if(same(a,"GetCurrentConnectionIDs")){tag(b,"ConnectionIDs","0");return 0;}
        if(same(a,"GetCurrentConnectionInfo")){ptext(b,XL);return 0;}
    }
    return 401;
}
static void soap(s32 s,u32 svc,char*body){
    SB b;const char*a=hdr(rq,"soapaction:");char name[40];u32 i,e;
    b.p=rsb;b.n=0;b.cap=RS_N;b.over=0;
    while(a&&*a&&*a!='#'&&*a!='\r')a++;
    if(!a||*a!='#'){reply(s,"400 Bad Request",0,"",0);return;}
    a++;for(i=0;i<39&&((a[i]>='A'&&a[i]<='Z')||(a[i]>='a'&&a[i]<='z'));i++)name[i]=a[i];
    name[i]=0;
    ps(&b,XH);ptext(&b,XM);ps(&b,name);ps(&b,"Response xmlns:u=\"");ps(&b,URN);ps(&b,"service:");ps(&b,SVC[svc]);ps(&b,":1\">");
    e=action(&b,svc,name,body);
    if(e||!(name[0]=='G')){lbegin();ps(&L,name);if(e)kv("refused",e);if(svc==1)kv("volume",vol);kv("state",tstate);lend(0);}
    if(!e){ps(&b,"</u:");ps(&b,name);ptext(&b,XP);if(b.over)e=501;}
    if(e){
        b.n=0;b.over=0;ps(&b,XH);ptext(&b,XN);
        pd(&b,e);ptext(&b,XO);reply(s,"500 Internal Server Error",&b,"",0);return;
    }
    reply(s,"200 OK",&b,"",0);
}
static void sid_out(SB*b,u32 sid){uuid(b);ps(b,"-e");px(b,sid);}
static void subscribe(s32 s,u32 svc,u32 un){
    const char*sid=hdr(rq,"sid:"),*cb=hdr(rq,"callback:"),*to=hdr(rq,"timeout:"),*path;char x[128];SB b;SUB*q=0;u32 i,sec=1800,ip,pt;
    if(sid){
        const char*e=find(sid,"-e");u32 v=0;
        if(e)for(i=2;i<10;i++){u32 c=(u8)e[i];v=v<<4|(c>='a'?c-87:c-48);}
        for(i=0;i<6;i++)if(e&&subs[i].used&&subs[i].sid==v)q=&subs[i];
        if(!q){reply(s,"412 Precondition Failed",0,"",0);return;}
        if(un){q->used=0;reply(s,"200 OK",0,"",0);return;}
    }else{
        char u[200];if(un||!cb||*cb!='<'){reply(s,"412 Precondition Failed",0,"",0);return;}
        for(i=0;i<199&&cb[i+1]&&cb[i+1]!='>'&&cb[i+1]!='\r';i++)u[i]=cb[i+1];
        u[i]=0;if(!parse_url(u,&ip,&pt,&path)||slen(path)>=160){reply(s,"412 Precondition Failed",0,"",0);return;}
        for(i=0;i<6;i++)if(!subs[i].used||(subs[i].svc==svc&&subs[i].ip==ip&&subs[i].port==pt&&same(subs[i].path,path)&&slen(subs[i].path)==slen(path))){q=&subs[i];break;}
        if(!q){q=&subs[0];for(i=1;i<6;i++)if((s32)(subs[i].until-q->until)<0)q=&subs[i];}
        q->svc=svc;q->sid=sidn++;q->ip=ip;q->port=pt;q->seq=0;q->dirty=1;q->bad=0;q->used=1;for(i=0;path[i];i++)q->path[i]=path[i];
        q->path[i]=0;
    }
    if(to){const char*d=find(to,"-");u32 v=d&&d-to<10?num(d+1):0;if(v>=60&&v<1800)sec=v;}
    q->until=now_ms()+sec*1000+30000;
    b.p=x;b.n=0;b.cap=sizeof x;b.over=0;ps(&b,"SID: ");sid_out(&b,q->sid);ps(&b,"\r\nTIMEOUT: Second-");pd(&b,sec);ps(&b,"\r\n");reply(s,"200 OK",0,x,0);
}
/* one request per connection */
static APART void serve(s32 s){
    u32 n=0,t=now_ms(),need=0,cont=0,k,hl=0;char*e=0,*p;SB b;const char*v;u32 one=1;
    nSetOpt(s,0xffff,0x1100,&one,4);
    for(;;){
        s32 r=wait_fd(s,POLLIN,50);
        if(r<0||g_stop||now_ms()-t>3000)return;
        if(!r)continue;
        r=nRecv(s,rq+n,RQ_N-1-n,DONTWAIT);if(r<=0)return;
        n+=(u32)r;rq[n]=0;
        if(!e){
            e=(char*)find(rq,"\r\n\r\n");
            if(e){hl=(u32)(e-rq)+4;v=hdr(rq,"content-length:");need=v?num(v):0;if(need>RQ_N-1-hl){reply(s,"413 Request Entity Too Large",0,"",0);return;}}
        }
        if(e&&n>=hl+need)break;
        if(e&&!cont&&hdr(rq,"expect:")){cont=1;send_all(s,"HTTP/1.1 100 Continue\r\n\r\n",25,1000,0);}
        if(n>=RQ_N-1){reply(s,"413 Request Entity Too Large",0,"",0);return;}
    }
    p=rq;while(*p&&*p!=' '&&*p!='\r')p++;
    if(*p!=' '){reply(s,"400 Bad Request",0,"",0);return;}
    p++;if(has(p,"http://")==1&&p[0]=='h'){p+=7;while(*p&&*p!='/'&&*p!=' ')p++;}
    b.p=rsb;b.n=0;b.cap=RS_N;b.over=0;k=(u32)(u8)p[2]-'0';
    if(rq[0]=='G'||rq[0]=='H'){
        if(p[1]=='d'&&p[2]=='.')devdesc(&b);
        else if(p[1]=='s'&&k<3)scpd(&b,k);
        else{reply(s,"404 Not Found",0,"",0);return;}
        reply(s,b.over?"500 Internal Server Error":"200 OK",&b,"",rq[0]=='H');return;
    }
    if(rq[0]=='P'&&p[1]=='c'&&k<3){soap(s,k,rq+hl);return;}
    if((rq[0]=='S'||rq[0]=='U')&&p[1]=='e'&&k<3){subscribe(s,k,rq[0]=='U');return;}
    reply(s,"405 Method Not Allowed",0,"",0);
}
/* ---- events */
static void prop(SB*b,const char*n,const char*v){ps(b,"<e:property>");tag(b,n,v);ps(b,"</e:property>");}
static void ev(SB*b,const char*n){ps(b,"&lt;");ps(b,n);ps(b," val=&quot;");}
#define EVE ps(b,"&quot;/&gt;")
static APART void notify(SUB*q){
    SB x,*b=&x,h;s32 s;u32 i,ok=0;
    q->dirty=0;x.p=rsb;x.n=0;x.cap=RS_N;x.over=0;
    ps(b,XH);ptext(b,XQ);
    if(q->svc==2){prop(b,"SourceProtocolInfo","");prop(b,"SinkProtocolInfo",whole(lb,SINK));prop(b,"CurrentConnectionIDs","0");}
    else{
        ptext(b,XF);ps(b,q->svc?"RCS":"AVT");ptext(b,XG);
        if(q->svc){ptext(b,XJ);pd(b,vol);EVE;ptext(b,XW);pd(b,mute);EVE;}
        else{
            ev(b,"TransportState");ps(b,sname());EVE;ev(b,"TransportStatus");ps(b,g_err?"ERROR_OCCURRED":"OK");EVE;
            ev(b,"CurrentTrackDuration");hms(b,dur_ms);EVE;ev(b,"CurrentMediaDuration");hms(b,dur_ms);EVE;ev(b,"NumberOfTracks");pd(b,uri[0]!=0);EVE;ev(b,"CurrentTrack");pd(b,uri[0]!=0);EVE;
            ev(b,"AVTransportURI");esc(b,uesc);EVE;ev(b,"CurrentTrackURI");esc(b,uesc);EVE;
            ev(b,"CurrentTransportActions");ps(b,dst()==T_PLAY||dst()==T_TRANS?"Pause,Stop,Seek":dst()==T_PAUSE?"Play,Stop,Seek":"Play,Stop");EVE;
        }
        ptext(b,XY);
    }
    ps(b,"</e:propertyset>");
    if(!x.over&&(s=tcp_open(q->ip,q->port,500,0))>=0){
        h.p=rq;h.n=0;h.cap=RQ_N;h.over=0;ps(&h,"NOTIFY ");if(q->path[0]!='/')pc(&h,'/');ps(&h,q->path);ps(&h," HTTP/1.1\r\nHOST: ");ipout(&h,q->ip);pc(&h,':');pd(&h,q->port);
        ps(&h,"\r\nCONTENT-TYPE: text/xml; charset=\"utf-8\"\r\nCONTENT-LENGTH: ");pd(&h,x.n);ps(&h,"\r\nNT: upnp:event\r\nNTS: upnp:propchange\r\nSID: ");sid_out(&h,q->sid);ps(&h,"\r\nSEQ: ");pd(&h,q->seq);ps(&h,"\r\nConnection: close\r\n\r\n");
        if(!send_all(s,rq,h.n,1000,0)&&!send_all(s,rsb,x.n,1000,0)){ok=1;q->seq=q->seq==0xffffffffu?1:q->seq+1;for(i=0;i<10&&wait_fd(s,POLLIN,50)==0;i++);}
        nClose(s);
    }
    if(ok)q->bad=0;else if(++q->bad>=3)q->used=0;
}
static void events(void){
    static u32 s0,v0,m0,d0,u0,e0;u32 i,a=0,r=0;
    if(s0!=dst()||d0!=dur_ms||u0!=uri_gen||e0!=g_err){a=1;s0=dst();d0=dur_ms;u0=uri_gen;e0=g_err;}
    if(v0!=vol||m0!=mute){r=1;v0=vol;m0=mute;}
    for(i=0;i<6;i++)if(subs[i].used){
        if((s32)(now_ms()-subs[i].until)>0){subs[i].used=0;continue;}
        if((a&&subs[i].svc==0)||(r&&subs[i].svc==1))subs[i].dirty=1;
    }
    for(i=0;i<6;i++)if(subs[i].used&&subs[i].dirty){notify(&subs[i]);if(subs[i].used&&subs[i].bad)subs[i].dirty=1;return;}
}
/* ---- SSDP */
static void target(SB*b,u32 k){                            /* 0 root, 1 uuid, 2 device, 3..5 services */
    if(k==0)ps(b,"upnp:rootdevice");else if(k==1)uuid(b);
    else{ps(b,URN);if(k==2)ps(b,"device:MediaRenderer:1");else{ps(b,"service:");ps(b,SVC[k-3]);ps(b,":1");}}
}
static void ssdp_send(u32 k,u32 kind,SA*to){               /* kind 0 = answer, 1 = alive, 2 = byebye */
    SB b;b.p=rsb;b.n=0;b.cap=1024;b.over=0;
    if(kind)ps(&b,"NOTIFY * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\n");else ps(&b,"HTTP/1.1 200 OK\r\nEXT:\r\n");
    if(kind!=2){ps(&b,"CACHE-CONTROL: max-age=1800\r\nLOCATION: http://");ipout(&b,my_ip);pc(&b,':');pd(&b,port);ps(&b,"/d.xml\r\nSERVER: PS3/4 UPnP/1.0 DLNA-Speaker/1.0\r\n");}
    if(kind)ps(&b,kind==1?"NTS: ssdp:alive\r\n":"NTS: ssdp:byebye\r\n");
    ps(&b,kind?"NT: ":"ST: ");target(&b,k);ps(&b,"\r\nUSN: ");uuid(&b);if(k!=1){ps(&b,"::");target(&b,k);}
    ps(&b,"\r\n\r\n");nSendTo(us,rsb,b.n,DONTWAIT,to,16);
}
static void ssdp_all(u32 kind){SA a;u32 k;memset(&a,0,sizeof a);a.len=16;a.fam=2;a.port=1900;a.ip=MCAST;for(k=0;k<6;k++)ssdp_send(k,kind,&a);}
static APART void ssdp_in(void){
    SA a;u32 l=16,k,m=0;s32 r=nRecvFrom(us,rq,1500,DONTWAIT,&a,&l);const char*st;char t[80];SB b;
    if(r<=0)return;
    rq[r]=0;if(rq[0]!='M'||rq[1]!='-'||!has(rq,"ssdp:discover"))return;
    st=hdr(rq,"st:");if(!st)return;
    if(same(st,"ssdp:all"))m=63;
    else for(k=0;k<6;k++){b.p=t;b.n=0;b.cap=sizeof t;b.over=0;t[0]=0;target(&b,k);for(r=0;t[r]&&st[r]==t[r];r++);if(!t[r]&&(st[r]=='\r'||st[r]=='\n'||st[r]==' '))m|=1u<<k;}
    a.len=16;a.fam=2;for(k=0;k<6;k++)if(m>>k&1)ssdp_send(k,0,&a);
}
/* ---- network up / down */
static u32 find_ip(void){                                  /* as webMAN does; second way: a connected UDP socket knows the local address, nothing is sent */
    SA a;u32 l=16,ip=0,i;s32 s;static char t[528];
    memcpy(t,"http://",8);for(i=7;i<528;i++)t[i]=0;
    if(!netInfo(16,rq)){const char*p;for(i=0;i<15&&rq[i]>='0'-2&&rq[i]<='9';i++)t[7+i]=rq[i];if(parse_url(t,&ip,&l,&p)&&ip)return ip;}
    l=16;ip=0;s=nSocket(2,2,0);
    if(s<0)return 0;
    memset(&a,0,sizeof a);a.len=16;a.fam=2;a.port=1900;a.ip=MCAST;
    if(nConnect(s,&a,16)>=0){memset(&a,0,sizeof a);if(nSockName(s,&a,&l)>=0)ip=a.ip;}
    nClose(s);return ip;
}
static void net_down(void){
#ifdef AIRPLAY
    ap_down();
#endif
    if(us>=0){nClose(us);us=-1;}if(ls>=0){nClose(ls);ls=-1;}}
static u32 net_up(void){                                   /* 0 = ok, else the step that failed */
    SA a;u32 one=1,ttl=4,mr[2],i;s32 r=-1;
    ls=nSocket(2,1,0);if(ls<0)return 1;
    nSetOpt(ls,0xffff,4,&one,4);memset(&a,0,sizeof a);a.len=16;a.fam=2;
    for(i=0;i<10&&r<0;i++){port=49494+i;a.port=(u16)port;r=nBind(ls,&a,16);}
    if(r<0)return 2;
    if(nListen(ls,5)<0)return 3;
    nSetOpt(ls,0xffff,0x1100,&one,4);
    us=nSocket(2,2,0);if(us<0)return 4;
    nSetOpt(us,0xffff,4,&one,4);nSetOpt(us,0xffff,0x200,&one,4);nSetOpt(us,0xffff,0x1100,&one,4);
    a.port=1900;deaf=0;if(nBind(us,&a,16)<0)deaf=1;            /* taken: still visible through announcements */
    mr[0]=MCAST;mr[1]=my_ip;if(!deaf&&nSetOpt(us,0,12,mr,8)<0){mr[1]=0;if(nSetOpt(us,0,12,mr,8)<0)return 6;}
    nSetOpt(us,0,9,&my_ip,4);nSetOpt(us,0,10,&ttl,4);
    return 0;
}
#ifdef MUTE
/* Variant: tells the game that XMB music is playing (0x141) / has stopped (0x142), as the XMB does for its own player; games that support it silence their own music.
   Only while the game allows music (counter 0). The flag is what the game's status query returns; its address is read from the XMB's own getter, so no firmware is hard-coded.
   Last argument 0: never wait for a game that does not listen. */
static volatile u8*bgm_flag;static u32 bgm_on,bgm_t,bgm_was=99;
static __attribute__((noinline)) void say(const char*t){LOG("game music: ");ps(&L,t);lend(0);}
static void bgm_init(void){
    const u32*w=(const u32*)P(vshBgmPlaying()>1?0:bgm_code());
    if(w&&w[0]>>16==0x3d20&&w[1]>>16==0x8869&&w[2]==0x4e800020)bgm_flag=(volatile u8*)P((w[0]<<16)+(u32)(s32)(s16)w[1]);
    say(bgm_flag?"ready":"not possible");
}
static void bgm(u32 end){
    u32 now=now_ms(),ok,t=tstate;
    if(!bgm_flag)return;
    ok=gmode==1&&!end&&!vshBgmDisabled();
    if(gmode==1&&ok!=bgm_was&&!end){bgm_was=ok;say(ok?"allowed by the game":"not allowed by the game");}
    if(!bgm_on){
#ifdef AIRPLAY
        if(g_park)return;                                  /* silent itself while a game starts */
#endif
        if(!ok||t!=T_PLAY||*bgm_flag)return;               /* flag already set: the XMB's own player, not ours */
        *bgm_flag=1;hw_sync();
        if(vshSendEvent(0x100,0x141,0,0)){*bgm_flag=0;return;}  /* the game's queue is full: again in 0.2 s */
        bgm_on=1;bgm_t=now;
        say("off");return;
    }
    if(t==T_PLAY||t==T_TRANS)bgm_t=now;                    /* track change, short pause: 3 s before the game's music comes back */
    if(ok&&now-bgm_t<3000)return;
    *bgm_flag=0;hw_sync();if(gmode==1&&vshSendEvent(0x100,0x142,0,0)&&end<9)return;
    bgm_on=0;
    say("on");
}
#endif
static void main_thread(u64 arg){
    u32 r,t_ip=0,t_al=0,t_st=0,last_st=99,told=0,e0=0,m,t_w=0,t_l=0,low=~0u;u64 rc;s32 ra,rs;(void)arg;
    msleep(1000);t0=now_ms();gmode=vshMode();set_gain();
    lbegin();ps(&L,
#if defined(ROOM)&&!defined(MEASURE)

#ifdef AIRPLAY
"======== In-Game Music Streaming " VER " (WAV"
#else
"======== PS3 DLNA speaker 2.0 (WAV"
#endif
" / L16 / FLAC / AAC, -1.5 dB"
#ifdef SONG
", song messages"
#endif
#ifdef AIRPLAY
", AirPlay"
#ifdef SYNC
", in sync"
#endif
#if GWAIT==15000
", wait 15 s"
#elif GWAIT==10000
", wait 10 s"
#endif
#endif
")"
#else
"======== PS3 DLNA speaker 1.9 (WAV / L16 / FLAC / AAC)"
#endif

#ifdef MEASURE
" MEASURING"
#ifdef ROOM
" ROOM 1.5 dB"
#endif

#endif
);kv("mode",gmode);lend(1);
#ifdef MUTE
    bgm_init();
#endif
    ra=thCreate(&th_audio,audio_main,0,1000,0x2000,1,"ps3dlna_audio");
    rs=thCreate(&th_stream,stream_main,0,1500,0x2000,1,"ps3dlna_stream");
    if(ra||rs){LOG("thread failed");lend(0);}
    while(!g_stop){
        u32 now=now_ms();
        m=vshMode();if(m!=gmode){gmode=m;set_gain();stats();t_w=now;t_l=now-1000;
#ifdef AIRPLAY
            calm=m==1;
#endif
        }
#ifdef AIRPLAY
#if GWAIT<15000
        if(calm&&now-t_w>=GWAIT&&(!unsettled()||now-t_w>=30000)){calm=0;t_l=now-1000;}   /* the memory may still be low: stay still until it is back */
#else
        if(calm&&now-t_w>=15000){calm=0;t_l=now-1000;}
#endif
#endif
#ifdef MUTE
        if(gmode!=1)bgm_was=99;
        if(!calm)bgm(0);
#endif
        {u32 f[2];f[0]=f[1]=0;
         if(!lv2(352,(u64)f,0,0,0)){f[1]>>=10;if(f[1]<low)low=f[1];
            if(t_w&&!calm&&now-t_l>=1000){LOG("watch");kv("mode",gmode);kv("free",f[1]);kv("lowest",low);kv("port",a_state);kv("state",tstate);kv("hold",g_park);
#ifndef AIRPLAY
{u32 i,c[2];for(i=3;i<5;i++){c[0]=c[1]=0;lv2(343,(u64)c,vshContainer(i),0,0);kv(i<4?"c3":"c4",c[1]>>10);}}
#endif
kv("guards",a_guard);kv("empty",a_under);lend(0);t_l=now;low=f[1];if(now-t_w>120000)t_w=0;}
         }}
        if(!calm&&(!my_ip||now-t_ip>30000)){
            u32 ip=find_ip();t_ip=now;
            if(ip!=my_ip){
                net_down();my_ip=ip;
                if(ip){
                    r=net_up();LOG("network ");ipout(&L,ip);kv("port",port);if(r)kv("failed_step",r);if(deaf)kv("port_1900_taken",1);lend(0);
                    if(r){net_down();my_ip=0;}
                    else{ssdp_all(1);msleep(100);ssdp_all(1);t_al=now;
#ifdef AIRPLAY
                        r=ap_up();LOG("airplay ready");kv("port",ap_port);if(r)kv("failed_step",r);lend(0);if(r)ap_down();
#endif
                        if(!told){told=1;vshNotify(0,"In-Game Music Streaming ready"
#ifdef MEASURE
" (measuring"
#ifdef ROOM
", 1.5 dB room"
#endif
")"
#endif

#ifdef AIRPLAY
                        " (AirPlay + DLNA)"
#else
                        " (DLNA)"
#endif
                        );}}
                }
            }
            if(!my_ip){for(r=0;r<20&&!g_stop;r++)msleep(250);continue;}
        }
        if(!calm&&now-t_al>(deaf?20000u:600000u)){t_al=now;ssdp_all(1);
#ifdef AIRPLAY
            if(ap_ms>=0)mdns_send(0);
#endif
        }
#ifdef AIRPLAY
        {PFD f[6];s32 q[6];u32 i,n=0;q[0]=ls;q[1]=us;q[2]=ap_ls;q[3]=ap_ms;q[4]=ap_c[0];q[5]=ap_c[1];
         for(i=0;i<6;i++)if(q[i]>=0){f[n].fd=q[i];f[n].ev=POLLIN;f[n].re=0;q[i]=(s32)n++;}
         if(nPoll(f,(s32)n,200)<0)msleep(200);
         #define RE(i) (q[i]>=0?f[q[i]].re&(POLLIN|POLLBAD):0)
         for(i=0;i<2;i++)if(RE(4+i)&&ap_c[i]>=0)ap_read(i);
         if(RE(2))ap_accept();
         if(RE(3))mdns_in();
         if(RE(1))ssdp_in();
         if(RE(0)){SA a;u32 l=16;s32 s=nAccept(ls,&a,&l);if(s>=0){serve(s);nClose(s);}}
         ap_tick(now_ms());}
#else
        {PFD f[2];f[0].fd=ls;f[1].fd=us;f[0].ev=f[1].ev=POLLIN;f[0].re=f[1].re=0;
         if(nPoll(f,2,200)<0)msleep(200);
         if(f[1].re&POLLIN)ssdp_in();
         if(f[0].re&POLLIN){SA a;u32 l=16;s32 s=nAccept(ls,&a,&l);if(s>=0){serve(s);nClose(s);}}}
#endif
        events();
#ifdef SONG
#ifdef AIRPLAY
        if(!ap_on||now_ms()-ap_t>=1000)
#endif
        if(song_new&&tstate==T_PLAY&&r_rd>=24000){song_new=0;vshNotify(0,song);LOG("song ");ps(&L,song+13);lend(0);}   /* heard for half a second: quick skipping shows nothing */
#endif
#ifdef MEASURE
        {
            u32 k,o[4];MSUM*m;
            if(q_f[2]){q_f[2]=0;s_format(o);LOG("measure: track ");ps(&L,o[0]==1?"FLAC":o[0]==2?"AAC":"WAV");kv("rate",o[1]);kv("bits",o[2]);kv("channels",o[3]);ps(&L," from=");ps(&L,g_host);lend(0);}
            for(k=0;k<2;k++)if(q_f[k]){
                q_f[k]=0;hw_sync();m=&q_snap[k];lbegin();ps(&L,k?"measure: whole":"measure: 10s");kv("volume",vol);kv("s",(u32)(m->n/48000));kv("peak",m->peak);kv("rms",q_rms(m));kv("at_limit",m->lim);
                kv("cut_decoder",m->dec);kv("highest",m->dpk);kv("cut_48k",m->conv);kv("highest",m->cpk);
                {u32 f=q_port;q_port=0;kv("port_peak",q_int(f));}
                if(k){ps(&L," flac_check=");ps(&L,q_md5==1?"same":q_md5==2?"DIFFERENT":q_md5==3?"none_in_file":q_md5==4?"not_in_one_piece":"not_finished");}
                lend(0);
            }
        }
#endif
        if(g_err&&g_err!=e0){LOG("playback failed");kv("error",g_err);ps(&L," detail=0x");px(&L,g_errarg);ps(&L," host=");ps(&L,g_host);lend(0);
            vshNotify(0,g_err==E_FORMAT?"Music Streaming: only AAC, FLAC and WAV for now":"Music Streaming: could not play this track");}
        e0=g_err;
        if(tstate!=last_st||(tstate>T_STOP&&now-t_st>60000)){last_st=tstate;t_st=now;stats();}
    }
#ifdef MUTE
    for(r=1;r<10;r++){bgm(r);msleep(20);}
#endif
    if(!ra)lv2(44,(u32)th_audio,(u64)&rc,0,0);
    if(!rs)lv2(44,(u32)th_stream,(u64)&rc,0,0);
    if(us>=0)ssdp_all(2);
#ifdef AIRPLAY
    mdns_send(1);
#endif
    net_down();LOG("unloaded");lend(0);thExit(0);
}
s32 plugin_start(void){
    if(thCreate(&th_main,main_thread,0,1500,0x2000,1,"ps3dlna_main"))return 1;
    main_ok=1;return 0;
}
s32 plugin_stop(void){
    u64 rc;if(main_ok){g_stop=1;lv2(44,(u32)th_main,(u64)&rc,0,0);main_ok=0;}return 0;
}
