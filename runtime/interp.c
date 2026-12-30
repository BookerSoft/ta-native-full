// x86 interpreter for the code that cannot be compiled ahead of time: functions patched while running, and the
// stubs that hooking code builds in memory. Everything it calls that is unpatched still runs as compiled code.
// Frames of interpreted functions live on the guest stack only; the loop ends when the return address that was on
// top of the stack at entry (slot S) is popped.
#include "rt.h"
Fn mod_variant(u32 a);void code_seen(u32 a);GuestModule*mod_find(u32 a); bool mod_native(GuestModule*m,u32 a,Fn*f);
_Thread_local u32 itrace[64],itpos; // recent transfers (from, to), for crash reports
#define EA32 (seg+ea)
static u32 modrm(CPU*c,const u8*M,const u32*r,u32*ip,u32*reg,u32*rm,u32*ea){(void)c;u32 b=R8(M,(*ip)++),md=b>>6,m=b&7,a;*reg=(b>>3)&7;*rm=m;if(md==3)return 1;
    if(m==4){u32 s=R8(M,(*ip)++),bs=s&7,ix=(s>>3)&7;if(bs==5&&md==0){a=R32(M,*ip);*ip+=4;}else a=r[bs];if(ix!=4)a+=r[ix]<<(s>>6);}
    else if(m==5&&md==0){a=R32(M,*ip);*ip+=4;}else a=r[m];
    if(md==1)a+=(u32)(s8)R8(M,(*ip)++);else if(md==2){a+=R32(M,*ip);*ip+=4;}*ea=a;return 0;}
#define r8get(i) ((i)<4?(u8)r[i]:(u8)(r[(i)-4]>>8))
static void r8set(u32*r,u32 i,u8 v){if(i<4)r[i]=(r[i]&~0xffu)|v;else r[i-4]=(r[i-4]&~0xff00u)|((u32)v<<8);}
#define SZ (op8?1:o16?2:4)
#define RMGET(sz) (isr?(sz==1?r8get(rm):sz==2?(u16)r[rm]:r[rm]):(sz==1?R8(M,EA32):sz==2?R16(M,EA32):R32(M,EA32)))
#define RMSET(sz,v) do{u32 v__=(v);if(isr){if(sz==1)r8set(r,rm,(u8)v__);else if(sz==2)SET16(r[rm],v__);else r[rm]=v__;}else if(sz==1)W8(M,EA32,(u8)v__);else if(sz==2)W16(M,EA32,(u16)v__);else W32(M,EA32,v__);}while(0)
#define RGET(sz) (sz==1?r8get(reg):sz==2?(u16)r[reg]:r[reg])
#define RSET(sz,v) do{u32 w__=(v);if(sz==1)r8set(r,reg,(u8)w__);else if(sz==2)SET16(r[reg],w__);else r[reg]=w__;}while(0)
#define ALU1(n,A,B) {u##n a=(u##n)(A),b=(u##n)(B),r;switch(k){case 0:F_ADD(n);break;case 1:F_OR(n);break;case 2:F_ADC(n);break;case 3:F_SBB(n);break;case 4:F_AND(n);break;case 6:F_XOR(n);break;default:F_SUB(n);}res=r;}
#define ALU(sz,A,B) do{u32 A_=(A),B_=(B);if(sz==1)ALU1(8,A_,B_)else if(sz==2)ALU1(16,A_,B_)else ALU1(32,A_,B_)}while(0)
#define SH1(N,A) {u##N a=(u##N)(A),r=a;switch(k){case 0:F_ROL(N)break;case 1:F_ROR(N)break;case 2:F_RCL(N)break;case 3:F_RCR(N)break;case 5:F_SHR(N)break;case 7:F_SAR(N)break;default:F_SHL(N)}res=r;}
// SSE/SSE2, enough to finish a function after an exception or to run a patched one. pfx: 0 none, 1 f3, 2 f2, 3 66
static bool sse(CPU*c,u32*r,u32 op,int p,u32 reg,u32 rm,bool isr,u32 a,u32*ip,u32*cf,u32*zf,u8*pr,u32*so){u8*const M=g_mem;V*d=&c->x[reg],s={{0}};
#define LD(n) do{if(isr)s=c->x[rm];else memcpy(&s,M+a,n);}while(0)
    u32 el=p==0?4:p==1?1:p==2?1:2;bool f64=p>=2;
    switch(op){
    case 0x10:if(p==0||p==3){LD(16);*d=s;}else if(isr)memcpy(d,&c->x[rm],p==1?4:8);else{LD(p==1?4:8);*d=s;}return true;
    case 0x11:if(p==0||p==3){if(isr)c->x[rm]=*d;else memcpy(M+a,d,16);}else if(isr)memcpy(&c->x[rm],d,p==1?4:8);else memcpy(M+a,d,p==1?4:8);return true;
    case 0x12:case 0x16:if(p==1||p==2)return false;{int h=op==0x16;if(isr)d->q[h]=c->x[rm].q[!h];else d->q[h]=R64(M,a);}return true;
    case 0x13:case 0x17:if(isr||p==1||p==2)return false;W64(M,a,d->q[op==0x17]);return true;
    case 0x14:case 0x15:{if(p==1||p==2)return false;LD(16);V x=*d;int h=op==0x15;if(p==3){d->q[0]=x.q[h];d->q[1]=s.q[h];}else for(int i=0;i<2;i++){d->d[2*i]=x.d[i+2*h];d->d[2*i+1]=s.d[i+2*h];}return true;}
    case 0x28:LD(16);*d=s;return true; case 0x29:if(isr)c->x[rm]=*d;else memcpy(M+a,d,16);return true; case 0x2b:if(isr)return false;memcpy(M+a,d,16);return true;
    case 0x2a:{if(p==0||p==3)return false;s32 v=(s32)(isr?r[rm]:R32(M,a));if(p==1)d->f[0]=(float)v;else d->g[0]=v;return true;}
    case 0x2c:case 0x2d:{if(p==0||p==3)return false;LD(p==1?4:8);double v=p==1?s.f[0]:s.g[0];r[reg]=(u32)x_i32(op==0x2c?trunc(v):nearbyint(v));return true;}
    case 0x2e:case 0x2f:{if(p==1||p==2)return false;LD(p?8:4);double x=p?d->g[0]:d->f[0],y=p?s.g[0]:s.f[0];*so=0;if(x!=x||y!=y){*zf=*cf=1;*pr=0;}else{*zf=x==y;*cf=x<y;*pr=1;}return true;}
    case 0x54:case 0x55:case 0x56:case 0x57:case 0xdb:case 0xdf:case 0xeb:case 0xef:LD(16);for(int i=0;i<2;i++)d->q[i]=op==0x54||op==0xdb?d->q[i]&s.q[i]:op==0x55||op==0xdf?~d->q[i]&s.q[i]:op==0x56||op==0xeb?d->q[i]|s.q[i]:d->q[i]^s.q[i];return true;
    case 0x51:case 0x58:case 0x59:case 0x5c:case 0x5d:case 0x5e:case 0x5f:LD(el*(f64?8:4));for(u32 i=0;i<el;i++){
        #define FO(m,sq) {__typeof__(d->m[0]) x=d->m[i],y=s.m[i];d->m[i]=op==0x51?sq(y):op==0x58?x+y:op==0x59?x*y:op==0x5c?x-y:op==0x5d?(x<y?x:y):op==0x5e?x/y:(x>y?x:y);}
        if(f64)FO(g,sqrt)else FO(f,sqrtf)}return true;
    case 0x5a:if(p==0){LD(8);double x=s.f[0],y=s.f[1];d->g[0]=x;d->g[1]=y;}else if(p==1){LD(4);d->g[0]=s.f[0];}else if(p==2){LD(8);d->f[0]=(float)s.g[0];}else{LD(16);float x=(float)s.g[0],y=(float)s.g[1];d->q[1]=0;d->f[0]=x;d->f[1]=y;}return true;
    case 0x5b:LD(16);if(p==2)return false;for(int i=0;i<4;i++)if(p==0)d->f[i]=(float)(s32)s.d[i];else d->d[i]=(u32)x_i32(p==1?truncf(s.f[i]):nearbyintf(s.f[i]));return true;
    case 0xe6:{if(p==0)return false;LD(p==1?8:16);if(p==1){double x=(s32)s.d[0],y=(s32)s.d[1];d->g[0]=x;d->g[1]=y;}else{u32 x=(u32)x_i32(p==3?trunc(s.g[0]):nearbyint(s.g[0])),y=(u32)x_i32(p==3?trunc(s.g[1]):nearbyint(s.g[1]));d->d[0]=x;d->d[1]=y;d->q[1]=0;}return true;}
    case 0x6e:if(p!=3)return false;s.d[0]=isr?r[rm]:R32(M,a);*d=s;return true;
    case 0x7e:if(p==3){if(isr)r[rm]=d->d[0];else W32(M,a,d->d[0]);return true;}if(p==1){LD(8);s.q[1]=0;*d=s;return true;}return false;
    case 0xd6:if(p!=3)return false;if(isr){c->x[rm].q[0]=d->q[0];c->x[rm].q[1]=0;}else W64(M,a,d->q[0]);return true;
    case 0x6f:if(p!=1&&p!=3)return false;LD(16);*d=s;return true; case 0x7f:if(p!=1&&p!=3)return false;if(isr)c->x[rm]=*d;else memcpy(M+a,d,16);return true; case 0xe7:if(p!=3||isr)return false;memcpy(M+a,d,16);return true;
    case 0x60:case 0x61:case 0x62:case 0x6c:case 0x68:case 0x69:case 0x6a:case 0x6d:{if(p!=3)return false;LD(16);V x=*d;u32 w=op==0x60||op==0x68?1:op==0x61||op==0x69?2:op==0x62||op==0x6a?4:8,h=op==0x68||op==0x69||op==0x6a||op==0x6d?8:0;for(u32 i=0;i<8/w;i++){memcpy(d->b+2*i*w,x.b+h+i*w,w);memcpy(d->b+(2*i+1)*w,s.b+h+i*w,w);}return true;}
    case 0x70:{LD(16);u32 k=R8(M,(*ip)++);V x=s;if(p==0)return false;for(u32 i=0;i<4;i++)if(p==3)x.d[i]=s.d[(k>>2*i)&3];else if(p==2)x.w[i]=s.w[(k>>2*i)&3];else x.w[4+i]=s.w[4+((k>>2*i)&3)];*d=x;return true;}
    case 0xc6:{if(p==1||p==2)return false;LD(16);u32 k=R8(M,(*ip)++);V x=*d;if(p==3){d->q[0]=x.q[k&1];d->q[1]=s.q[k>>1&1];}else for(u32 i=0;i<4;i++)d->d[i]=(i<2?x:s).d[(k>>2*i)&3];return true;}
    case 0x72:case 0x73:{if(p!=3||!isr)return false;u32 k=R8(M,(*ip)++);V*x=&c->x[rm];if(op==0x73&&(reg==3||reg==7)){V t={{0}};if(k>16)k=16;if(reg==3)memcpy(t.b,x->b+k,16-k);else memcpy(t.b+k,x->b,16-k);*x=t;return true;}
        if(op==0x72)for(int i=0;i<4;i++)x->d[i]=reg==4?(u32)((s32)x->d[i]>>(k>31?31:k)):k>31?0:reg==2?x->d[i]>>k:x->d[i]<<k;else for(int i=0;i<2;i++)x->q[i]=k>63?0:reg==2?x->q[i]>>k:x->q[i]<<k;return true;}
    case 0x64:case 0x65:case 0x66:if(p!=3)return false;LD(16);if(op==0x64)for(int i=0;i<16;i++)d->b[i]=(s8)d->b[i]>(s8)s.b[i]?255:0;else if(op==0x65)for(int i=0;i<8;i++)d->w[i]=(s16)d->w[i]>(s16)s.w[i]?0xffff:0;else for(int i=0;i<4;i++)d->d[i]=(s32)d->d[i]>(s32)s.d[i]?~0u:0;return true;
    case 0x67:{if(p!=3)return false;LD(16);V x=*d;for(int i=0;i<16;i++){s16 v=(s16)(i<8?x:s).w[i&7];d->b[i]=v<0?0:v>255?255:(u8)v;}return true;}
    case 0x6b:{if(p!=3)return false;LD(16);V x=*d;for(int i=0;i<8;i++){s32 v=(s32)(i<4?x:s).d[i&3];d->w[i]=(u16)(v<-32768?-32768:v>32767?32767:v);}return true;}
    case 0x71:{if(p!=3||!isr)return false;u32 k=R8(M,(*ip)++);V*x=&c->x[rm];for(int i=0;i<8;i++)x->w[i]=reg==4?(u16)((s16)x->w[i]>>(k>15?15:k)):k>15?0:reg==2?(u16)(x->w[i]>>k):(u16)(x->w[i]<<k);return true;}
    case 0xd1:case 0xd2:case 0xd3:case 0xe1:case 0xe2:case 0xf1:case 0xf2:case 0xf3:{if(p!=3)return false;LD(16);u64 n=s.q[0];u32 w=op&3,h=op>>4;
        if(w==1)for(int i=0;i<8;i++)d->w[i]=h==14?(u16)((s16)d->w[i]>>(n>15?15:n)):n>15?0:h==13?(u16)(d->w[i]>>n):(u16)(d->w[i]<<n);
        else if(w==2)for(int i=0;i<4;i++)d->d[i]=h==14?(u32)((s32)d->d[i]>>(n>31?31:n)):n>31?0:h==13?d->d[i]>>n:d->d[i]<<n;
        else for(int i=0;i<2;i++)d->q[i]=n>63?0:h==13?d->q[i]>>n:d->q[i]<<n;return true;}
    case 0xd5:if(p!=3)return false;LD(16);for(int i=0;i<8;i++)d->w[i]=(u16)((u32)d->w[i]*s.w[i]);return true;
    case 0xf4:if(p!=3)return false;LD(16);for(int i=0;i<2;i++)d->q[i]=(u64)d->d[2*i]*s.d[2*i];return true;
    case 0xf5:{if(p!=3)return false;LD(16);V x=*d;for(int i=0;i<4;i++)d->d[i]=(u32)((s16)x.w[2*i]*(s16)s.w[2*i])+(u32)((s16)x.w[2*i+1]*(s16)s.w[2*i+1]);return true;}
    case 0xc5:if(p!=3||!isr)return false;r[reg]=c->x[rm].w[R8(M,(*ip)++)&7];return true;
    case 0xc4:if(p!=3)return false;{u32 v=isr?r[rm]:R16(M,a);d->w[R8(M,(*ip)++)&7]=(u16)v;}return true;
    case 0xc2:{LD(f64?(el==2?16:8):(el==4?16:4));u32 k=R8(M,(*ip)++)&7,n=p==0?4:p==3?2:1;bool g=p>=2;for(u32 i=0;i<n;i++){double x=g?d->g[i]:d->f[i],y=g?s.g[i]:s.f[i];bool u=x!=x||y!=y,t;switch(k&3){case 0:t=x==y;break;case 1:t=x<y;break;case 2:t=x<=y;break;default:t=u;}if(k&4)t=!t;if(g)d->q[i]=t?~0ull:0;else d->d[i]=t?~0u:0;}return true;}
    case 0x74:case 0x75:case 0x76:if(p!=3)return false;LD(16);if(op==0x74)for(int i=0;i<16;i++)d->b[i]=d->b[i]==s.b[i]?255:0;else if(op==0x75)for(int i=0;i<8;i++)d->w[i]=d->w[i]==s.w[i]?0xffff:0;else for(int i=0;i<4;i++)d->d[i]=d->d[i]==s.d[i]?~0u:0;return true;
    case 0xfc:case 0xf8:if(p!=3)return false;LD(16);for(int i=0;i<16;i++)d->b[i]=(u8)(op==0xfc?d->b[i]+s.b[i]:d->b[i]-s.b[i]);return true;
    case 0xfd:case 0xf9:if(p!=3)return false;LD(16);for(int i=0;i<8;i++)d->w[i]=(u16)(op==0xfd?d->w[i]+s.w[i]:d->w[i]-s.w[i]);return true;
    case 0xfe:case 0xfa:if(p!=3)return false;LD(16);for(int i=0;i<4;i++)d->d[i]=op==0xfe?d->d[i]+s.d[i]:d->d[i]-s.d[i];return true;
    case 0xd4:case 0xfb:if(p!=3)return false;LD(16);for(int i=0;i<2;i++)d->q[i]=op==0xd4?d->q[i]+s.q[i]:d->q[i]-s.q[i];return true;
    case 0xd7:{if(p!=3||!isr)return false;u32 t=0;for(int i=0;i<16;i++)t|=(u32)(c->x[rm].b[i]>>7)<<i;r[reg]=t;return true;}
    case 0x50:{if(!isr)return false;u32 t=0;if(p==3)for(int i=0;i<2;i++)t|=(u32)(c->x[rm].q[i]>>63)<<i;else for(int i=0;i<4;i++)t|=(c->x[rm].d[i]>>31)<<i;r[reg]=t;return true;}
    }return false;}
static bool cc(u32 k,u32 cf,u32 zf,u32 sf,u32 of,u8 pr){bool v;switch(k>>1){case 0:v=of;break;case 1:v=cf;break;case 2:v=zf;break;case 3:v=cf||zf;break;case 4:v=sf;break;case 5:v=PAR(pr);break;case 6:v=sf!=of;break;default:v=zf||sf!=of;}return v!=(k&1);}
static bool x87(CPU*c,u32 op,u32 reg,u32 rm,bool isr,u32 a,u32*eax){u8*const M=g_mem;
#define AR(d,x,y,k) switch(k){case 0:d=x87_pc(c,x+y);break;case 1:d=x87_pc(c,x*y);break;case 4:d=x87_pc(c,x-y);break;case 5:d=x87_pc(c,y-x);break;case 6:d=x87_pc(c,x/y);break;default:d=x87_pc(c,y/x);}TAGCLR();
    if(!isr){double v;switch(op){
        case 0xd8:case 0xda:case 0xdc:case 0xde:v=op==0xd8?RF32(M,a):op==0xdc?RF64(M,a):op==0xda?(double)(s32)R32(M,a):(double)(s16)R16(M,a);if(reg==2||reg==3){x87_cmp(c,ST(0),v);if(reg==3)FPOP();}else{AR(ST(0),ST(0),v,reg)}return true;
        case 0xd9:switch(reg){case 0:FPUSH((double)RF32(M,a));return true;case 2:WF32(M,a,ST(0));return true;case 3:WF32(M,a,ST(0));FPOP();return true;case 4:x87_ldenv(c,a);return true;case 5:c->fcw=R16(M,a);return true;case 6:x87_stenv(c,a);return true;case 7:W16(M,a,c->fcw);return true;}return false;
        case 0xdb:switch(reg){case 0:FPUSH((double)(s32)R32(M,a));return true;case 1:W32(M,a,(u32)(s32)trunc(ST(0)));FPOP();return true;case 2:W32(M,a,(u32)x87_i32(c,ST(0)));return true;case 3:W32(M,a,(u32)x87_i32(c,ST(0)));FPOP();return true;case 5:x87_ld80(c,a);return true;case 7:x87_st80(c,a);FPOP();return true;}return false;
        case 0xdd:switch(reg){case 0:FPUSH(RF64(M,a));return true;case 1:W64(M,a,(u64)(s64)trunc(ST(0)));FPOP();return true;case 2:WF64(M,a,ST(0));return true;case 3:WF64(M,a,ST(0));FPOP();return true;case 4:x87_rstor(c,a);return true;case 6:x87_save(c,a);return true;case 7:W16(M,a,x87_sw(c));return true;}return false;
        default:switch(reg){case 0:FPUSH((double)(s16)R16(M,a));return true;case 2:W16(M,a,x87_i16(c,ST(0)));return true;case 3:W16(M,a,x87_i16(c,ST(0)));FPOP();return true;case 5:x87_fild64(c,R64(M,a));return true;case 7:W64(M,a,(u64)x87_i64(c));FPOP();return true;}return false;}}
    switch(op){
        case 0xd8:if(reg==2||reg==3){x87_cmp(c,ST(0),ST(rm));if(reg==3)FPOP();}else{double v=ST(rm);AR(ST(0),ST(0),v,reg)}return true;
        case 0xdc:case 0xde:{if(reg==2||reg==3){if(op==0xde&&reg==3&&rm==1){x87_cmp(c,ST(0),ST(1));FPOP();FPOP();return true;}return false;}double v=ST(0);u32 k=reg>=4?reg^1:reg;AR(ST(rm),ST(rm),v,k)if(op==0xde)FPOP();return true;}
        case 0xd9:if(reg==0){double t=ST(rm);FPUSH(t);return true;}if(reg==1){double t=ST(0);ST(0)=ST(rm);ST(rm)=t;TAGCLR();return true;}
            switch(reg*8+rm){case 0x10:return true;case 0x20:ST(0)=-ST(0);return true;case 0x21:ST(0)=fabs(ST(0));return true;case 0x24:x87_cmp(c,ST(0),0.0);return true;case 0x25:x87_xam(c);return true;
                case 0x28:FPUSH(1.0);return true;case 0x29:FPUSH(3.3219280948873623479);return true;case 0x2a:FPUSH(1.4426950408889634074);return true;case 0x2b:FPUSH(3.1415926535897932385);return true;case 0x2c:FPUSH(0.30102999566398119521);return true;case 0x2d:FPUSH(0.69314718055994530942);return true;case 0x2e:FPUSH(0.0);return true;
                case 0x30:ST(0)=exp2(ST(0))-1.0;return true;case 0x31:ST(1)=ST(1)*log2(ST(0));FPOP();return true;case 0x32:ST(0)=tan(ST(0));c->fsw&=~0x400u;FPUSH(1.0);return true;case 0x33:ST(1)=atan2(ST(1),ST(0));FPOP();return true;case 0x35:x87_prem(c,1);return true;case 0x36:c->ftop=(c->ftop-1)&7;return true;case 0x37:c->ftop=(c->ftop+1)&7;return true;case 0x38:x87_prem(c,0);return true;
                case 0x3a:ST(0)=x87_pc(c,sqrt(ST(0)));return true;case 0x3b:{double t=ST(0);c->fsw&=~0x400u;ST(0)=sin(t);FPUSH(cos(t));return true;}case 0x3c:ST(0)=x87_rint(c,ST(0));return true;case 0x3d:ST(0)=x87_scale(ST(0),ST(1));return true;case 0x3e:ST(0)=sin(ST(0));c->fsw&=~0x400u;return true;case 0x3f:ST(0)=cos(ST(0));c->fsw&=~0x400u;return true;}return false;
        case 0xda:if(reg==5&&rm==1){x87_cmp(c,ST(0),ST(1));FPOP();FPOP();return true;}return false;
        case 0xdb:if(reg==4&&rm==2){c->fsw=0;return true;}if(reg==4&&rm==3){c->fsw=0;c->fcw=0x37f;c->ftop=0;return true;}return false;
        case 0xdd:switch(reg){case 0:return true;case 2:ST(rm)=ST(0);TAGCLR();return true;case 3:ST(rm)=ST(0);TAGCLR();FPOP();return true;case 4:x87_cmp(c,ST(0),ST(rm));return true;case 5:x87_cmp(c,ST(0),ST(rm));FPOP();return true;}return false;
        default:if(reg==4&&rm==0){*eax=(*eax&0xffff0000u)|x87_sw(c);return true;}return false;}}
#define BAD(...) do{memcpy(cr,r,32);rt_fatal(c,__VA_ARGS__);}while(0)
// Runs from pc until the frame whose return address sits at stack slot S returns.
void rt_interp(CPU*c,u32 pc,u32 S){u8*const M=g_mem;u32*const cr=&c->eax;u32 r[8];memcpy(r,cr,32);u32 fl=c->fl,cf=fl&1,zf=(fl>>6)&1,sf=(fl>>7)&1,of=(fl>>11)&1;u8 pr=(fl&4)?0:1;u32 ret0=L32(S);
    u32 cs[256];int nc=1;cs[0]=S; // return slots of the calls being interpreted
#define OUT() memcpy(cr,r,32)
#define IN() memcpy(r,cr,32)
    bool chk=true;u32 from=0;
    for(;;){while(nc>1&&__builtin_expect(cs[nc-1]<r[4],0))nc--; // the stack rose past a slot (call next; pop reg): it is no return address any more
        if(chk){chk=false;Fn f=mod_variant(pc);if(f){while(nc>1&&cs[nc-1]<r[4])nc--;u32 p=cs[nc-1],back=L32(p),d=c->depth,xs=c->xs,xr=c->xr;OUT();c->fl=GETFL();c->xs=p;c->xr=back;c->depth=0;c->resume=c->rfull=c->rcall=0;f(c);c->depth=d;c->xs=xs;c->xr=xr;IN();
            u32 t;if(c->resume){t=c->fl;SETFL(t)u32 ip=c->resume;bool call=c->rcall!=0;c->resume=c->rfull=c->rcall=0;from=pc;
                if(call){if(nc==256)BAD("interpreter: calls nested too deeply");cs[nc++]=r[4];}pc=ip;goto enter;}
            t=c->rfl;SETFL8(t)p=c->vslot;pc=c->vret;if(p==S)return;while(nc>1&&cs[nc-1]<=p)nc--;chk=true;continue;}
            if(pc-0x401000u<0x100000u&&from-0x401000u>=0x100000u)code_seen(pc);from=pc;}
        if(0){ // a jump out of compiled patched code: run its target natively if it is a compiled function
        enter:;GuestModule*m=mod_find(pc);Fn f=0;while(nc>1&&cs[nc-1]<r[4])nc--;if((m?r[4]==cs[nc-1]&&mod_native(m,pc,&f):pc>=0xF0000000u)){u32 p=r[4],back=L32(p),d=c->depth,xs=c->xs,xr=c->xr;OUT();c->fl=GETFL();c->xs=p;c->xr=back;c->depth=0;c->resume=c->rfull=0;if(f)f(c);else rt_call(c,pc);c->depth=d;c->xs=xs;c->xr=xr;IN();u32 t=c->rfl;SETFL8(t)
                chk=true;if(c->resume){pc=c->resume;c->resume=0;continue;}if(p==S)return;while(nc>1&&cs[nc-1]<=p)nc--;pc=back;continue;}
            if(!mem_ok(pc,1))BAD("interpreter: jump to bad address %08x",pc);chk=true;continue;}
        if(__builtin_expect(g_verbose>8,0))LOG("i %08x eax=%x ecx=%x edx=%x ebx=%x esp=%x",pc,r[0],r[1],r[2],r[3],r[4]);u32 ip=pc,seg=0,op,reg=0,rm=0,ea=0,k,res;bool o16=false,isr=false,op8;int rep=0;
        for(;;){op=R8(M,ip++);if(op==0x66)o16=true;else if(op==0xf2)rep=2;else if(op==0xf3)rep=1;else if(op==0x64)seg=c->fsbase;else if(op==0xf0||op==0x2e||op==0x36||op==0x3e||op==0x26)continue;else break;}
#define MRM() isr=modrm(c,M,r,&ip,&reg,&rm,&ea)
#define IMM(sz) (sz==1?(ip+=1,(u32)R8(M,ip-1)):sz==2?(ip+=2,(u32)R16(M,ip-2)):(ip+=4,R32(M,ip-4)))
#define PUSH(v) do{u32 p__=(v);r[4]-=4;W32(M,r[4],p__);}while(0)
#define POP(v) do{v=R32(M,r[4]);r[4]+=4;}while(0)
        op8=!(op&1);
        if(op<0x40&&(op&7)<6){k=op>>3;op8=!(op&1);u32 sz=SZ;if((op&7)<4){MRM();u32 x=RMGET(sz),y=RGET(sz);if(op&2){ALU(sz,y,x);if(k!=7)RSET(sz,res);}else{ALU(sz,x,y);if(k!=7)RMSET(sz,res);}}else{u32 y=IMM(sz);reg=0;ALU(sz,RGET(sz),y);if(k!=7)RSET(sz,res);}pc=ip;continue;}
        if(op>=0x40&&op<0x50){u32 i=op&7;if(o16){u16 a=(u16)r[i],q;{u16 r;if(op<0x48){F_INC(16)}else{F_DEC(16)}q=r;}SET16(r[i],q);}else{u32 a=r[i],q;{u32 r;if(op<0x48){F_INC(32)}else{F_DEC(32)}q=r;}r[i]=q;}pc=ip;continue;}
        if(op>=0x50&&op<0x60){u32 i=op&7;if(o16){if(op<0x58){r[4]-=2;W16(M,r[4],(u16)r[i]);}else{u16 v=R16(M,r[4]);r[4]+=2;SET16(r[i],v);}}else if(op<0x58)PUSH(r[i]);else{u32 v;POP(v);r[i]=v;}pc=ip;continue;}
        if(op>=0x70&&op<0x80){s8 d=(s8)R8(M,ip++);pc=cc(op&15,cf,zf,sf,of,pr)?ip+(u32)d:ip;continue;}
        if(op>=0xb0&&op<0xc0){reg=op&7;if(op<0xb8)r8set(r,reg,(u8)IMM(1));else if(o16)SET16(r[reg],IMM(2));else r[reg]=IMM(4);pc=ip;continue;}
        if(op>=0x90&&op<0x98){u32 i=op&7,t=r[i];if(o16){u32 q=r[0];SET16(r[0],t);SET16(r[i],q);}else{r[i]=r[0];r[0]=t;}pc=ip;continue;}
        if(op>=0xd8&&op<0xe0){MRM();if(!x87(c,op,reg,rm,isr,EA32,&r[0]))BAD("interpreter: x87 %02x/%u,%u at %08x",op,reg,rm,pc);pc=ip;continue;}
        switch(op){
        case 0x60:{u32 t=r[4];for(int i=0;i<8;i++)PUSH(i==4?t:r[i]);break;}
        case 0x61:for(int i=7;i>=0;i--){u32 v;POP(v);if(i!=4)r[i]=v;}break;
        case 0x68:{u32 v=IMM(4);PUSH(v);break;} case 0x6a:{u32 v=(u32)(s8)IMM(1);PUSH(v);break;}
        case 0x69:case 0x6b:{MRM();u32 x=RMGET((o16?2:4)),y=op==0x6b?(u32)(s8)IMM(1):IMM((o16?2:4));if(o16){s64 t=(s64)(s16)x*(s16)y;cf=of=t!=(s16)t;SET16(r[reg],t);}else{s64 t=(s64)(s32)x*(s32)y;cf=of=t!=(s32)t;r[reg]=(u32)t;}break;}
        case 0x80:case 0x81:case 0x82:case 0x83:{MRM();u32 sz=op==0x82?1:SZ,x=RMGET(sz),y=op==0x83?(u32)(s8)IMM(1):IMM(sz);k=reg;ALU(sz,x,y);if(k!=7)RMSET(sz,res);break;}
        case 0x84:case 0x85:{MRM();k=4;ALU(SZ,RMGET(SZ),RGET(SZ));break;} case 0xa8:case 0xa9:{u32 y=IMM(SZ);reg=0;k=4;ALU(SZ,RGET(SZ),y);break;}
        case 0x86:case 0x87:{MRM();u32 x=RMGET(SZ),y=RGET(SZ);RMSET(SZ,y);RSET(SZ,x);break;}
        case 0x88:case 0x89:MRM();RMSET(SZ,RGET(SZ));break; case 0x8a:case 0x8b:MRM();RSET(SZ,RMGET(SZ));break;
        case 0x8d:MRM();if(o16)SET16(r[reg],ea);else r[reg]=ea;break;
        case 0x8f:{u32 v;MRM();POP(v);if(!isr&&0){}RMSET(4,v);break;}
        case 0x98:if(o16)SET16(r[0],(s16)(s8)r[0]);else r[0]=(u32)(s32)(s16)r[0];break; case 0x99:if(o16)SET16(r[2],(s16)r[0]>>15);else r[2]=(u32)((s32)r[0]>>31);break;
        case 0x9b:break; case 0x9c:PUSH(GETFL());break; case 0x9d:{u32 t;POP(t);SETFL(t)break;}
        case 0x9e:{u32 t=(r[0]>>8)&255;SETFL8(t)break;} case 0x9f:{u32 t=GETFL();r[0]=(r[0]&0xffff00ffu)|((t&255)<<8);break;}
        case 0xa0:case 0xa1:{u32 a=IMM(4)+seg;reg=0;u32 v=op8?R8(M,a):o16?R16(M,a):R32(M,a);RSET(SZ,v);break;} case 0xa2:case 0xa3:{u32 a=IMM(4)+seg;if(op8)W8(M,a,(u8)r[0]);else if(o16)W16(M,a,(u16)r[0]);else W32(M,a,r[0]);break;}
        case 0xa4:case 0xa5:case 0xa6:case 0xa7:case 0xaa:case 0xab:case 0xac:case 0xad:case 0xae:case 0xaf:{u32 sz=SZ;
            #define esi r[6]
            #define edi r[7]
            #define ecx r[1]
            #define eax r[0]
            switch(op&~1u){case 0xa4:S_MOVS(sz,rep!=0);break;case 0xaa:S_STOS(sz,rep!=0);break;case 0xac:S_LODS(sz);break;case 0xae:S_SCAS(sz,rep);break;default:S_CMPS(sz,rep);}break;}
        case 0xc0:case 0xc1:case 0xd0:case 0xd1:case 0xd2:case 0xd3:{MRM();u32 sz=SZ,n=(op<0xd0?IMM(1):op<0xd2?1:r[1])&31;if(n){k=reg;u32 x=RMGET(sz);if(sz==1)SH1(8,x)else if(sz==2)SH1(16,x)else SH1(32,x)RMSET(sz,res);}break;}
        case 0xc6:case 0xc7:{MRM();u32 v=IMM(SZ);RMSET(SZ,v);break;}
        case 0xc9:{r[4]=r[5];u32 v;POP(v);r[5]=v;break;}
        case 0xe0:case 0xe1:case 0xe2:case 0xe3:{s8 d=(s8)IMM(1);bool t;if(op==0xe3)t=!r[1];else{r[1]--;t=r[1]&&(op==0xe2||(op==0xe1)==(zf!=0));}pc=t?ip+(u32)d:ip;continue;}
        case 0xf5:cf=!cf;break; case 0xf8:cf=0;break; case 0xf9:cf=1;break; case 0xfc:c->df=0;break; case 0xfd:c->df=1;break;
        case 0xf6:case 0xf7:{MRM();u32 sz=SZ,x=RMGET(sz);switch(reg){case 0:case 1:{u32 y=IMM(sz);k=4;ALU(sz,x,y);break;}case 2:RMSET(sz,~x);break;
            case 3:{if(sz==1){u8 a=(u8)x,r;F_NEG(8)res=r;}else if(sz==2){u16 a=(u16)x,r;F_NEG(16)res=r;}else{u32 a=x,r;F_NEG(32)res=r;}RMSET(sz,res);break;}
            #define edx r[2]
            case 4:if(sz==4){u64 t=(u64)eax*x;eax=(u32)t;edx=(u32)(t>>32);cf=of=edx!=0;}else if(sz==2){u32 t=(u32)(u16)eax*x;SET16(eax,t);SET16(edx,t>>16);cf=of=(t>>16)!=0;}else{u32 t=(u32)(u8)eax*x;SET16(eax,t);cf=of=(t>>8)!=0;}break;
            case 5:if(sz==4){s64 t=(s64)(s32)eax*(s32)x;eax=(u32)t;edx=(u32)((u64)t>>32);cf=of=t!=(s32)t;}else if(sz==2){s32 t=(s32)(s16)eax*(s16)x;SET16(eax,t);SET16(edx,(u32)t>>16);cf=of=t!=(s16)t;}else{s32 t=(s32)(s8)eax*(s8)x;SET16(eax,t);cf=of=t!=(s8)t;}break;
            #undef SAVER
            #define SAVER() OUT();
            case 6:{u32 d=x;if(sz==4){DIV32(pc)}else if(sz==2){DIV16(pc)}else{DIV8(pc)}break;}
            default:{u32 d=x;if(sz==4){IDIV32(pc)}else if(sz==2){IDIV16(pc)}else{IDIV8(pc)}}}
            #undef esi
            #undef edi
            #undef ecx
            #undef eax
            #undef edx
            break;}
        case 0x0f:{op=R8(M,ip++);if(op>=0x80&&op<0x90){u32 d=IMM(4);pc=cc(op&15,cf,zf,sf,of,pr)?ip+d:ip;continue;}
            if(op>=0xc8&&op<0xd0){r[op&7]=__builtin_bswap32(r[op&7]);break;}
            if(op==0xa2){(pc-0x401000u<0x100000u?x_cpuid:x_cpuid2)(&r[0],&r[3],&r[1],&r[2]);break;} if(op==0x31){u64 t=x_rdtsc();r[0]=(u32)t;r[2]=(u32)(t>>32);break;}
            MRM();if(op>=0x90&&op<0xa0){RMSET(1,cc(op&15,cf,zf,sf,of,pr));break;}
            if(op>=0x40&&op<0x50){u32 v=RMGET((o16?2:4));if(cc(op&15,cf,zf,sf,of,pr))RSET((o16?2:4),v);break;}
            switch(op){case 0xb6:RSET((o16?2:4),RMGET(1));break;case 0xb7:r[reg]=(u16)RMGET(2);break;case 0xbe:RSET((o16?2:4),(u32)(s32)(s8)RMGET(1));break;case 0xbf:r[reg]=(u32)(s32)(s16)RMGET(2);break;
                case 0xaf:{if(o16){s32 t=(s32)(s16)RMGET(2)*(s16)r[reg];cf=of=t!=(s16)t;SET16(r[reg],t);}else{s64 t=(s64)(s32)RMGET(4)*(s32)r[reg];cf=of=t!=(s32)t;r[reg]=(u32)t;}break;}
                case 0xa4:case 0xa5:case 0xac:case 0xad:{u32 a=RMGET(4),b=r[reg],n=((op&1)?r[1]:IMM(1))&31;if(n){{u32 r;if(op<0xa8){F_SHLD(32)}else{F_SHRD(32)}res=r;}RMSET(4,res);}break;}
                case 0xa3:case 0xab:case 0xb3:case 0xbb:case 0xba:{u32 n=op==0xba?IMM(1):r[reg],t,a=0;k=op==0xba?reg&3:(op>>3)&3;if(isr)t=r[rm];else{a=EA32+(op==0xba?0:(u32)(((s32)n>>5)*4));t=R32(M,a);}n&=31;cf=(t>>n)&1;if(k){t=k==1?t|(1u<<n):k==2?t&~(1u<<n):t^(1u<<n);if(isr)r[rm]=t;else W32(M,a,t);}break;}
                case 0xc0:case 0xc1:{u32 sz=op==0xc0?1:o16?2:4,x=RMGET(sz),y=RGET(sz);k=0;ALU(sz,x,y);RSET(sz,x);RMSET(sz,res);break;}
                case 0xb0:case 0xb1:{u32 sz=op==0xb0?1:o16?2:4,x=RMGET(sz),y=RGET(sz);k=7;ALU(sz,r[0],x);if(zf)RMSET(sz,y);else{reg=0;RSET(sz,x);}break;}
                case 0xbc:case 0xbd:{u32 v=RMGET(4);zf=!v;if(v)r[reg]=op==0xbc?(u32)__builtin_ctz(v):31-(u32)__builtin_clz(v);break;}
                case 0x1f:case 0x18:break;
                case 0xae:if(!isr&&reg==3)W32(M,EA32,0x1f80);else if(!isr&&reg!=2)BAD("interpreter: 0f ae/%u at %08x",reg,pc);break;
                default:{u32 so=1;if(sse(c,r,op,rep?rep:o16?3:0,reg,rm,isr,EA32,&ip,&cf,&zf,&pr,&so)){if(!so)of=sf=0;break;}}BAD("interpreter: instruction 0f %02x at %08x",op,pc);}break;}
        // control transfer
        case 0xeb:{s8 d=(s8)IMM(1);pc=ip+(u32)d;continue;}
        case 0xe9:{u32 d=IMM(4);ip+=d;goto jump;}
        case 0xe8:{u32 d=IMM(4);PUSH(ip);ip+=d;goto call;}
        case 0xc2:case 0xc3:{u32 n=op==0xc2?IMM(2):0,p=r[4],v;if(p>S&&L32(p)!=ret0){OUT();rt_farret(c,4+n);}POP(v);r[4]+=n;if(p==S||(p>S&&v==ret0)){OUT();c->rfl=c->fl=GETFL();if(v!=ret0)rt_retto(c,p,v);return;}GuestModule*m=mod_find(v);Fn f=0;while(nc>1&&cs[nc-1]<=p)nc--;if(p<S&&m&&mod_native(m,v,&f)){ip=v;goto jump;}pc=v;chk=true;continue;}
        case 0xfe:MRM();goto incdec;
        case 0xff:{MRM();if(reg<2){incdec:;u32 sz=SZ,x=RMGET(sz);if(sz==1){u8 a=(u8)x,r;if(reg){F_DEC(8)}else{F_INC(8)}res=r;}else if(sz==2){u16 a=(u16)x,r;if(reg){F_DEC(16)}else{F_INC(16)}res=r;}else{u32 a=x,r;if(reg){F_DEC(32)}else{F_INC(32)}res=r;}RMSET(sz,res);break;}
            u32 t=RMGET(4);if(reg==6){PUSH(t);break;}if(reg==2){PUSH(ip);ip=t;goto call;}else if(reg==4&&c->unwinding&&t<0xF0000000u){OUT();rt_jump(c,t);}else if(reg!=4)BAD("interpreter: ff/%u at %08x",reg,pc);ip=t;goto jump;}
        case 0xcc:BAD("interpreter: int3 at %08x",pc);
        default:BAD("interpreter: instruction %02x at %08x",op,pc);
        call:while(nc>1&&cs[nc-1]<=r[4])nc--;if(nc==256)BAD("interpreter: calls nested too deeply");cs[nc++]=r[4];
        jump:{itrace[itpos++&63]=pc;itrace[itpos++&63]=ip; // to ip: interpret, or run compiled code if a return address is on top of the stack
            while(nc>1&&cs[nc-1]<r[4])nc--;bool top=r[4]==cs[nc-1]||ip>=0xF0000000u;if(!top){if(!mem_ok(ip,1))BAD("interpreter: jump to bad address %08x from %08x",ip,pc);from=pc;pc=ip;chk=true;continue;}
            if(ip==ret0&&r[4]>S){OUT();c->rfl=c->fl=GETFL();return;}GuestModule*m=mod_find(ip);Fn f=0;if(m?mod_native(m,ip,&f):ip>=0xF0000000u){u32 p=r[4],back=R32(M,p),d=c->depth,xs=c->xs,xr=c->xr;OUT();c->fl=GETFL();c->xs=p;c->xr=back;c->depth=0;c->resume=0;if(f)f(c);else rt_call(c,ip);c->depth=d;c->xs=xs;c->xr=xr;IN();u32 t=c->rfl;SETFL8(t)
                    from=ip;chk=true;if(c->resume){pc=c->resume;c->resume=0;continue;}
                    if(p==S)return;while(nc>1&&cs[nc-1]<=p)nc--;pc=back;continue;}
            if(!m&&!mem_ok(ip,1))BAD("interpreter: jump to bad address %08x from %08x",ip,pc);
            from=pc;pc=ip;chk=true;continue;}
        }
        pc=ip;}}
