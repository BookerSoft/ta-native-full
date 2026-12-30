// Out-of-line x87 helpers.
#include "cpu.h"
#include <stdlib.h>
double x87_scale(double a,double b){b=trunc(b);if(b>4000)b=4000;if(b<-4000)b=-4000;return ldexp(a,(int)b);}
void x87_xam(CPU*c){double v=ST(0);u32 f=signbit(v)?0x200:0;
    if(isnan(v))f|=0x100;else if(isinf(v))f|=0x500;else if(v==0)f|=0x4000;else f|=0x400;   // empty slots are not tracked
    c->fsw=(c->fsw&~0x4700u)|f;}
void x87_prem(CPU*c,int ieee){double a=ST(0),b=ST(1),r;int q=0;
    if(ieee)r=remquo(a,b,&q);else{r=fmod(a,b);double t=fmod(fabs(a),fabs(b)*8);q=isfinite(t)?(int)(t/fabs(b)):0;}
    q=abs(q);ST(0)=r;TAGCLR();c->fsw=(c->fsw&~0x4700u)|((q&1)?0x200:0)|((q&2)?0x4000:0)|((q&4)?0x100:0);}
void x87_ld80(CPU*c,u32 a){u64 m=R64(g_mem,a);u32 se=R16(g_mem,a+8);int e=se&0x7fff;double v;
    if(!m)v=0;else if(e==0x7fff)v=(m<<1)?NAN:INFINITY;else v=ldexp((double)m,e-16383-63);
    if(se&0x8000)v=-v;FPUSH(v);}
void x87_st80(CPU*c,u32 a){double v=ST(0);u64 m;u32 e;
    if(c->stt[c->ftop]){s64 i=c->sti[c->ftop];u64 u=i<0?0-(u64)i:(u64)i;if(u){int z=__builtin_clzll(u);m=u<<z;e=16383+63-z;}else m=e=0;if(i<0)e|=0x8000;}
    else{int x;if(v==0)m=0,e=0;else if(isnan(v))m=0xC000000000000000ull,e=0x7fff;else if(isinf(v))m=0x8000000000000000ull,e=0x7fff;
        else{double f=frexp(fabs(v),&x);m=(u64)ldexp(f,64);e=(u32)(x+16382);} if(signbit(v))e|=0x8000;}
    W64(g_mem,a,m);W16(g_mem,a+8,(u16)e);}
void x87_stenv(CPU*c,u32 a){u8*M=g_mem;memset(M+a,0,28);W32(M,a,0xffff0000u|c->fcw);W32(M,a+4,0xffff0000u|x87_sw(c));}
void x87_ldenv(CPU*c,u32 a){u8*M=g_mem;c->fcw=R16(M,a);u16 s=R16(M,a+4);c->ftop=(s>>11)&7;c->fsw=s&~0x3800u;}
void x87_save(CPU*c,u32 a){x87_stenv(c,a);u32 t=c->ftop;for(int i=0;i<8;i++){x87_st80(c,a+28+10*i);FPOP();}c->ftop=0;c->fsw=0;c->fcw=0x37f;(void)t;}
void x87_rstor(CPU*c,u32 a){for(int i=7;i>=0;i--)x87_ld80(c,a+28+10*i);x87_ldenv(c,a);}
