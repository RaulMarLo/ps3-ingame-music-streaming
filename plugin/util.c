#include "plat.h"
void msleep(u32 ms){lv2(141,(u64)ms*1000,0,0,0);}
u32 now_ms(void){return (u32)(timebase()/TB_MS);}
u32 slen(const char*s){u32 n=0;while(s[n])n++;return n;}
void pc(SB*b,char c){if(b->n+1<b->cap){b->p[b->n++]=c;b->p[b->n]=0;}else b->over=1;}
void ps(SB*b,const char*s){while(*s)pc(b,*s++);}
void pd(SB*b,u32 v){char t[12];u32 n=0;do t[n++]=(char)('0'+v%10);while(v/=10);while(n)pc(b,t[--n]);}
void px(SB*b,u32 v){s32 i;for(i=28;i>=0;i-=4)pc(b,"0123456789abcdef"[v>>i&15]);}
static char low(char c){return c>='A'&&c<='Z'?(char)(c+32):c;}
const char*find(const char*h,const char*n){
    for(;*h;h++){u32 i=0;while(n[i]&&h[i]==n[i])i++;if(!n[i])return h;}
    return 0;
}
u32 has(const char*h,const char*n){return find(h,n)!=0;}
/* value of an HTTP header line ("name:" in lower case); stops at the empty line */
const char*hdr(const char*h,const char*name){
    while(*h){
        u32 i=0;while(*h&&*h!='\n')h++;
        if(!*h)return 0;
        h++;if(*h=='\r'||*h=='\n')return 0;
        while(name[i]&&low(h[i])==name[i])i++;
        if(!name[i]){h+=i;while(*h==' '||*h=='\t')h++;return h;}
    }
    return 0;
}
u32 num(const char*s){u32 v=0;while(*s==' ')s++;while(*s>='0'&&*s<='9'){if(v>429496728u)return 0xffffffffu;v=v*10+(u32)(*s++-'0');}return v;}
s32 wait_fd(s32 fd,s32 ev,u32 ms){                        /* >0 ready, 0 time over, <0 broken */
    PFD p;s32 r;p.fd=fd;p.ev=(s16)ev;p.re=0;r=nPoll(&p,1,(s32)ms);
    if(r<0)return r;
    if(!r)return 0;
    if(p.re&ev)return 1;
    return p.re&POLLBAD?-1:0;
}
/* http://a.b.c.d[:port][/path] */
u32 parse_url(const char*u,u32*ip,u32*port,const char**path){
    u32 i,v=0;const char*h="http://";
    for(i=0;h[i];i++)if(low(u[i])!=h[i])return 0;
    u+=i;
    for(i=0;i<4;i++){u32 k=0,n=0;while(*u>='0'&&*u<='9'&&n<4){k=k*10+(u32)(*u++-'0');n++;}if(!n||k>255||(i<3&&*u!='.'))return 0;if(i<3)u++;v=v<<8|k;}
    *ip=v;*port=80;
    if(*u==':'){*port=num(++u);while(*u>='0'&&*u<='9')u++;}
    if(!*port||*port>65535||(*u&&*u!='/'&&*u!='?'))return 0;
    *path=u;return 1;
}
/* every wait is cut into 50 ms pieces so that a command or an unload gets through (brk = watched word) */
s32 tcp_open(u32 ip,u32 port,u32 ms,volatile u32*brk){
    SA a;s32 s=nSocket(2,1,0),r;u32 t=0,one=1,e=0,l=4;
    if(s<0)return -1;
    if(nSetOpt(s,0xffff,0x1100,&one,4)<0){nClose(s);return -1;}
    memset(&a,0,sizeof a);a.len=16;a.fam=2;a.port=(u16)port;a.ip=ip;
    r=nConnect(s,&a,16);
    if(r<0){
        while((r=wait_fd(s,POLLOUT,50))==0&&(t+=50)<ms&&!g_stop&&!(brk&&*brk));
        if(r<=0||nGetOpt(s,0xffff,0x1007,&e,&l)<0||e){nClose(s);return -1;}
    }
    return s;
}
s32 send_all(s32 s,const char*p,u32 n,u32 ms,volatile u32*brk){
    u32 t=0;
    while(n){
        s32 r=wait_fd(s,POLLOUT,50);
        if(r<0||g_stop||(brk&&*brk))return -1;
        if(!r){if((t+=50)>=ms)return -1;continue;}
        r=nSend(s,p,n,DONTWAIT);
        if(r<=0){if((t+=10)>=ms)return -1;msleep(10);continue;}
        p+=r;n-=(u32)r;
    }
    return 0;
}
