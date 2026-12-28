/* name -> address: small DNS client, so that a command or an unload never has to wait for Sony's blocking one */
#include "plat.h"
static u8 q[600];
static u32 ask_info(s32 code){                             /* dotted address from the PS3's network settings */
    static char t[540];const char*p;u32 ip=0,po,i;
    for(i=0;i<540;i++)t[i]=0;
    memcpy(t,"http://",7);if(netInfo(code,t+7))return 0;
    t[7+15]=0;return parse_url(t,&ip,&po,&p)?ip:0;
}
static u32 skip(u32 o,u32 n){while(o<n){u32 l=q[o];if(l>=0xc0)return o+2;o+=l+1;if(!l)return o;}return n+1;}
u32 dns(const char*h,u32 len){                             /* 0 = not found */
    u32 sv[3],k,t,id,n,o,i,j;SA a;s32 s,r;
    sv[0]=ask_info(19);sv[1]=ask_info(20);sv[2]=ask_info(18);
    if(!len||len>253)return 0;
    s=nSocket(2,2,0);if(s<0)return 0;
    n=1;nSetOpt(s,0xffff,0x1100,&n,4);
    for(k=0;k<6;k++){
        if(!sv[k%3])continue;
        id=((u32)timebase()^k*0x9e5)&0xffff;for(i=0;i<12;i++)q[i]=0;
        q[0]=(u8)(id>>8);q[1]=(u8)id;q[2]=1;q[5]=1;o=12;
        for(i=0;i<len;i=j+1){for(j=i;j<len&&h[j]!='.';j++);if(j==i||j-i>63){nClose(s);return 0;}q[o++]=(u8)(j-i);while(i<j)q[o++]=(u8)h[i++];}
        q[o++]=0;q[o++]=0;q[o++]=1;q[o++]=0;q[o++]=1;
        memset(&a,0,sizeof a);a.len=16;a.fam=2;a.port=53;a.ip=sv[k%3];nSendTo(s,q,o,DONTWAIT,&a,16);
        for(t=0;t<1500;t+=50){
            u32 l=16;if(g_stop||g_park||cmd==C_STOP){nClose(s);return 0;}
            r=wait_fd(s,POLLIN,50);if(r<0)break;
            if(!r)continue;
            r=nRecvFrom(s,q,sizeof q,DONTWAIT,&a,&l);if(r<12)continue;
            n=(u32)r;if(q[0]!=(u8)(id>>8)||q[1]!=(u8)id||!(q[2]&128)||a.ip!=sv[k%3])continue;
            if(q[3]&15)break;
            o=12;for(i=(u32)q[4]<<8|q[5];i&&o<n;i--)o=skip(o,n)+4;
            for(i=(u32)q[6]<<8|q[7];i;i--){
                u32 ty,dl;o=skip(o,n);if(o+10>n)break;
                ty=(u32)q[o]<<8|q[o+1];dl=(u32)q[o+8]<<8|q[o+9];o+=10;if(o+dl>n)break;
                if(ty==1&&dl==4){nClose(s);return(u32)q[o]<<24|(u32)q[o+1]<<16|(u32)q[o+2]<<8|q[o+3];}
                o+=dl;
            }
            break;
        }
    }
    nClose(s);return 0;
}
