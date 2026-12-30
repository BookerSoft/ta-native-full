// Guest CPU model shared by the recompiled code and the runtime.
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef union {u8 b[16];u16 w[8];u32 d[4];u64 q[2];float f[4];double g[2];} V;
typedef struct CPU {
    u32 eax,ecx,edx,ebx,esp,ebp,esi,edi;
    u32 fsbase, df, fl, rfl, ftop, fsw; u16 fcw;
    double st[8]; s64 sti[8]; u8 stt[8];   // stt: slot still holds an exact fild qword value
    V x[8];
    void*jf; u32 unwinding,upc; // exceptions, see core.c
    u32 xs,xr; // where the current call's return address was pushed, and its value
    u32 stkbase,stksize,ncs; /* ncs: critical sections held */ u32 rfull,rcall; u32 vslot,vret; // where compiled patched code returned from, and to
     // set with resume: flags are complete; a return address was pushed
    u32 depth,resume,ipc;   // interpreter hand-over, see interp.c
    u32 tid; void *thread;
} CPU;
typedef void (*Fn)(CPU*);
typedef struct { u32 addr; Fn fn; } GuestFn;
typedef struct { u32 lo,hi,fn; } GuestCov;          // code bytes [lo,hi) belong to function number fn
typedef struct { u32 addr; Fn fn; u32 hash; } GuestVar;     // a function compiled from patched code
typedef struct GuestModule { const char*name; u32 base,size,text_lo,text_hi,entry,sum,nfn,ncov; const GuestFn*fn; const GuestCov*cov; u8*ov; const GuestVar*var; const GuestCov*vcov; const u32*vmask; u32 nvar,nvcov,nvmask; Fn*direct; u8*orig; u32 at; struct GuestModule*next; u16*vat; u8*vok; int started,nothreads; } GuestModule;
void guest_register(GuestModule*m);
extern u8 *g_mem;
void rt_tail(CPU*c,u32 addr); void rt_retto(CPU*c,u32 slot,u32 addr); void rt_farret(CPU*c,u32 n); void rt_call(CPU*c,u32 addr); void rt_jump(CPU*c,u32 addr); void rt_patched(CPU*c);
_Noreturn void rt_trap(CPU*c,u32 addr);
_Noreturn void rt_divzero(CPU*c,u32 addr);
void x_cpuid(u32*a,u32*b,u32*c,u32*d); void x_cpuid2(u32*a,u32*b,u32*c,u32*d); u64 x_rdtsc(void);

#define AI static inline __attribute__((always_inline))
#define RW(n) AI u##n R##n(const u8*M,u32 a){u##n v;memcpy(&v,M+a,n/8);return v;} AI void W##n(u8*M,u32 a,u##n v){memcpy(M+a,&v,n/8);}
RW(8) RW(16) RW(32) RW(64)
AI float RF32(const u8*M,u32 a){float v;memcpy(&v,M+a,4);return v;}
AI double RF64(const u8*M,u32 a){double v;memcpy(&v,M+a,8);return v;}
AI void WF32(u8*M,u32 a,double d){float v=(float)d;memcpy(M+a,&v,4);}
AI void WF64(u8*M,u32 a,double v){memcpy(M+a,&v,8);}

#if defined(__clang__)
#define MUSTTAIL __attribute__((musttail))
#else
#define MUSTTAIL
#endif
#define LOADR() eax=c->eax;ecx=c->ecx;edx=c->edx;ebx=c->ebx;esp=c->esp;ebp=c->ebp;esi=c->esi;edi=c->edi;
#define SAVER() c->eax=eax;c->ecx=ecx;c->edx=edx;c->ebx=ebx;c->esp=esp;c->ebp=ebp;c->esi=esi;c->edi=edi;
// A function whose code bytes were changed at run time is handed to the interpreter (or found unchanged after all).
#define PATCHED(flag,a) if(__builtin_expect(flag,0)){c->ipc=a;MUSTTAIL return rt_patched(c);}
#define ENTER() u8*const M=g_mem;u32 eax,ecx,edx,ebx,esp,ebp,esi,edi;u32 cf=0,zf=0,sf=0,of=0;u8 pr=0;LOADR() (void)cf;(void)zf;(void)sf;(void)of;(void)pr;(void)M;
#define CALL(f,ra) {esp-=4;W32(M,esp,ra);SAVER() f(c);LOADR()}
#define CALLDYN(t,ra) {esp-=4;W32(M,esp,ra);SAVER() rt_call(c,t);LOADR()}
#define TAIL(f) {SAVER() MUSTTAIL return f(c);}
#define TAILDYN(t) {SAVER() rt_tail(c,t);return;}
// calls made by DLL code are counted, so that a jump back into the middle of an interpreted function can be told apart
#define DCALL(f,ra) {esp-=4;W32(M,esp,ra);SAVER() {u32 s_=c->xs,r_=c->xr;c->xs=esp;c->xr=ra;c->depth++;f(c);c->depth--;c->xs=s_;c->xr=r_;}LOADR()}
// compiled patched code leaves for the interpreter wherever a patch leads out of the exe
#define VEXIT(t) {c->fl=GETFL();c->resume=t;c->rfull=1;SAVER() return;}
// it also tells the interpreter which return address it used: the interpreter's own record may lack an entry
#define VRET(n) {c->vslot=esp;c->vret=R32(M,esp);RET(n)}
#define VTAIL(f) {u32 s_=esp,r_=R32(M,esp);c->xs=s_;c->xr=r_;SAVER() f(c);c->vslot=s_;c->vret=r_;return;}
#define VCALL(t,ra) {esp-=4;W32(M,esp,ra);c->rcall=1;VEXIT(t)}
// DLL code (Delphi's run-time library above all) may move its return address, jump to it, or return over several frames
#define DRET(n) {if(__builtin_expect(R32(M,esp)!=c->xr,0)){SAVER() rt_farret(c,n);return;} RET(n)}
#define DTAILDYN(t) {if(t==c->xr&&esp>c->xs){SAVER() return;} SAVER() rt_jump(c,t);return;}
#define RET(n) {esp+=n;SAVER() return;}
#define TRAP(a) {SAVER() rt_trap(c,a);}
#define SET16(r,v) r=(r&0xffff0000u)|(u16)(v)

#define PAR(x) (!__builtin_parity((u8)(x)))
#define ZSP(n) zf=(r==0);sf=(u32)(r>>(n-1))&1;pr=(u8)r;
#define F_ADD(n) r=(u##n)(a+b);cf=r<a;of=(u32)((u##n)((a^r)&(b^r))>>(n-1));ZSP(n)
#define F_SUB(n) r=(u##n)(a-b);cf=a<b;of=(u32)((u##n)((a^b)&(a^r))>>(n-1));ZSP(n)
#define F_ADC(n) {u64 w=(u64)a+b+cf;r=(u##n)w;cf=(u32)(w>>n)&1;}of=(u32)((u##n)((a^r)&(b^r))>>(n-1));ZSP(n)
#define F_SBB(n) {u32 k=cf;r=(u##n)(a-b-k);cf=(u64)a<(u64)b+k;}of=(u32)((u##n)((a^b)&(a^r))>>(n-1));ZSP(n)
#define F_AND(n) r=a&b;cf=of=0;ZSP(n)
#define F_OR(n) r=a|b;cf=of=0;ZSP(n)
#define F_XOR(n) r=a^b;cf=of=0;ZSP(n)
#define F_INC(n) r=(u##n)(a+1);of=(r==(u##n)((u##n)1<<(n-1)));ZSP(n)
#define F_DEC(n) r=(u##n)(a-1);of=(a==(u##n)((u##n)1<<(n-1)));ZSP(n)
#define F_NEG(n) r=(u##n)(0-a);cf=a!=0;of=(a==(u##n)((u##n)1<<(n-1)));ZSP(n)
#define F_SHL(N) {u64 w=(u64)a<<n;r=(u##N)w;cf=(u32)(w>>N)&1;}of=((u32)(r>>(N-1))&1)^cf;ZSP(N)
#define F_SHR(N) cf=(u32)(((u64)a>>(n-1))&1);r=(u##N)((u64)a>>n);of=(u32)(a>>(N-1))&1;ZSP(N)
#define F_SAR(N) cf=(u32)(((s64)(s##N)a>>(n-1))&1);r=(u##N)((s64)(s##N)a>>n);of=0;ZSP(N)
#define F_ROL(N) {u32 k=n%N;r=k?(u##N)((a<<k)|(a>>(N-k))):a;}cf=r&1;of=cf^((u32)(r>>(N-1))&1);
#define F_ROR(N) {u32 k=n%N;r=k?(u##N)((a>>k)|(a<<(N-k))):a;}cf=(u32)(r>>(N-1))&1;of=cf^((u32)(r>>(N-2))&1);
#define F_RCL(N) {for(u32 k=n%(N+1);k;k--){u32 t=(u32)(r>>(N-1))&1;r=(u##N)((r<<1)|cf);cf=t;}}of=cf^((u32)(r>>(N-1))&1);
#define F_RCR(N) {for(u32 k=n%(N+1);k;k--){u32 t=r&1;r=(u##N)((r>>1)|((u##N)cf<<(N-1)));cf=t;}}of=((u32)(r>>(N-1))^(u32)(r>>(N-2)))&1;
#define F_SHLD(N) cf=(a>>(32-n))&1;r=(a<<n)|(b>>(32-n));of=((a^r)>>31)&1;ZSP(32)
#define F_SHRD(N) cf=(a>>(n-1))&1;r=(a>>n)|(b<<(32-n));of=((a^r)>>31)&1;ZSP(32)
#define DIVCHK(a,x) if(x){SAVER() rt_divzero(c,a);}
#define DIV32(a) DIVCHK(a,!d||edx>=d){u64 t=((u64)edx<<32)|eax;eax=(u32)(t/d);edx=(u32)(t%d);}
#define IDIV32(a) DIVCHK(a,!d){s64 t=(s64)(((u64)edx<<32)|eax),y=(s32)d;DIVCHK(a,y==-1&&t==INT64_MIN) s64 q=t/y;DIVCHK(a,q!=(s32)q) eax=(u32)q;edx=(u32)(t%y);}
#define DIV16(a) DIVCHK(a,!(u16)d){u32 t=((u32)(u16)edx<<16)|(u16)eax,q=t/(u16)d;DIVCHK(a,q>0xffff) u32 m_=t%(u16)d;SET16(eax,q);SET16(edx,m_);}
#define IDIV16(a) DIVCHK(a,!(u16)d){s64 t=(s32)(((u32)(u16)edx<<16)|(u16)eax),q=t/(s16)d;DIVCHK(a,q!=(s16)q) s64 m_=t%(s16)d;SET16(eax,q);SET16(edx,m_);}
#define DIV8(a) DIVCHK(a,!(u8)d){u32 t=(u16)eax,q=t/(u8)d;DIVCHK(a,q>0xff) SET16(eax,q|((t%(u8)d)<<8));}
#define IDIV8(a) DIVCHK(a,!(u8)d){s32 t=(s16)eax,q=t/(s8)d;DIVCHK(a,q!=(s8)q) s32 m_=t%(s8)d;SET16(eax,(u8)q|((u32)(u8)m_<<8));}
#define GETFL() (cf|2u|((u32)PAR(pr)<<2)|(zf<<6)|(sf<<7)|0x200u|(c->df<<10)|(of<<11)|(c->fl&0x200000u))
#define SETFL8(t) cf=t&1;pr=(t&4)?0:1;zf=(t>>6)&1;sf=(t>>7)&1;
#define SETFL(t) SETFL8(t) c->df=(t>>10)&1;of=(t>>11)&1;c->fl=t&0x200000u;

// string instructions
#define DSTEP(sz) (c->df?(u32)-(sz):(u32)(sz))
AI void s_movs(u8*M,u32*di,u32*si,u32*cx,u32 sz,u32 df){
    u64 n=(u64)*cx*sz; u32 d=*di,s=*si;
    if(!df){ if((u32)(d-s)>=n||d==s){memmove(M+d,M+s,n);} else for(u64 i=0;i<n;i+=sz){u8 t[4];memcpy(t,M+(u32)(s+i),sz);memcpy(M+(u32)(d+i),t,sz);} *di=d+(u32)n;*si=s+(u32)n; }
    else { for(u32 k=*cx;k;k--){u8 t[4];memcpy(t,M+s,sz);memcpy(M+d,t,sz);s-=sz;d-=sz;} *di=d;*si=s; }
    *cx=0;
}
#define S_MOVS(sz,rep) {if(rep)s_movs(M,&edi,&esi,&ecx,sz,c->df);else{u8 t[4];memcpy(t,M+esi,sz);memcpy(M+edi,t,sz);esi+=DSTEP(sz);edi+=DSTEP(sz);}}
#define S_STOS(sz,rep) {u32 k=(rep)?ecx:1,s=DSTEP(sz);if(rep)ecx=0;for(;k;k--){memcpy(M+edi,&eax,sz);edi+=s;}}
#define S_LODS(sz) {if(sz==1)eax=(eax&0xffffff00u)|R8(M,esi);else if(sz==2)SET16(eax,R16(M,esi));else eax=R32(M,esi);esi+=DSTEP(sz);}
#define RSZ(sz,a) ((sz)==1?R8(M,a):(sz)==2?R16(M,a):R32(M,a))
#define CMPF(sz,x,y) {if(sz==1){u8 a=(u8)(x),b=(u8)(y),r;F_SUB(8)}else if(sz==2){u16 a=(u16)(x),b=(u16)(y),r;F_SUB(16)}else{u32 a=(x),b=(y),r;F_SUB(32)}}
#define S_SCAS(sz,mode) {u32 s=DSTEP(sz);if(mode){while(ecx){ecx--;u32 v=RSZ(sz,edi);edi+=s;CMPF(sz,eax,v) if(zf!=((mode)==1))break;}}else{u32 v=RSZ(sz,edi);edi+=s;CMPF(sz,eax,v)}}
#define S_CMPS(sz,mode) {u32 s=DSTEP(sz);if(mode){while(ecx){ecx--;u32 u=RSZ(sz,esi),v=RSZ(sz,edi);esi+=s;edi+=s;CMPF(sz,u,v) if(zf!=((mode)==1))break;}}else{u32 u=RSZ(sz,esi),v=RSZ(sz,edi);esi+=s;edi+=s;CMPF(sz,u,v)}}

// x87: 53-bit precision, which is what the MSVC runtime selects
#define ST(i) c->st[(c->ftop+(i))&7]
#define TAGCLR() memset(c->stt,0,8)
#define FPUSH(v) {double v_=(v);c->ftop=(c->ftop-1)&7;c->st[c->ftop]=v_;c->stt[c->ftop]=0;}
#define FPOP() c->ftop=(c->ftop+1)&7
AI s32 x_i32(double v){return (v>=-2147483648.0&&v<=2147483647.0)?(s32)v:INT32_MIN;}
AI double x87_pc(CPU*c,double v){return (c->fcw&0x300)?v:(double)(float)v;}
AI double x87_rint(CPU*c,double v){switch((c->fcw>>10)&3){case 0:return nearbyint(v);case 1:return floor(v);case 2:return ceil(v);default:return trunc(v);}}
AI s32 x87_i32(CPU*c,double v){v=x87_rint(c,v);return (v>=-2147483648.0&&v<=2147483647.0)?(s32)v:INT32_MIN;}
AI u16 x87_i16(CPU*c,double v){v=x87_rint(c,v);return (v>=-32768.0&&v<=32767.0)?(u16)(s16)v:0x8000;}
AI s64 x87_i64(CPU*c){if(c->stt[c->ftop])return c->sti[c->ftop];double v=x87_rint(c,ST(0));return (v>=-9223372036854775808.0&&v<9223372036854775808.0)?(s64)v:INT64_MIN;}
AI void x87_fild64(CPU*c,u64 v){FPUSH((double)(s64)v);c->sti[c->ftop]=(s64)v;c->stt[c->ftop]=1;}
AI void x87_cmp(CPU*c,double a,double b){c->fsw&=~0x4500u;c->fsw|=(a!=a||b!=b)?0x4500u:a<b?0x100u:a==b?0x4000u:0;}
AI u16 x87_sw(CPU*c){return (u16)((c->fsw&~0x3800u)|(c->ftop<<11));}
double x87_scale(double a,double b); void x87_xam(CPU*c); void x87_prem(CPU*c,int ieee);
void x87_ld80(CPU*c,u32 a); void x87_st80(CPU*c,u32 a); void x87_ldenv(CPU*c,u32 a); void x87_stenv(CPU*c,u32 a); void x87_save(CPU*c,u32 a); void x87_rstor(CPU*c,u32 a);
