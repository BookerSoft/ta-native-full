// Memory, dispatch, threads, faults and program start-up.
#include "rt.h"
#include <signal.h>
#include <time.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#include <pthread.h>
#endif
u8*g_mem; int g_verbose; CPU*g_cpu0; char g_gamedir[1024],g_userdir[1024];
static _Thread_local CPU*tl_cpu; static FILE*logfp;
void logf_(const char*f,...){va_list a;char b[2048];va_start(a,f);vsnprintf(b,sizeof b,f,a);va_end(a);
    fprintf(stderr,"%s\n",b);if(logfp){fprintf(logfp,"%8u %s\n",now_ms(),b);fflush(logfp);}}
u32 now_ms(void){return (u32)SDL_GetTicks();}

// ---- memory: 4 GB reserved, committed in 64 KB units; page 0 stays unmapped to catch null pointers
static u8 committed[65536];
void mem_init(void){
#ifdef _WIN32
    g_mem=VirtualAlloc(0,1ull<<32,MEM_RESERVE,PAGE_READWRITE);
#else
    g_mem=mmap(0,1ull<<32,PROT_NONE,MAP_PRIVATE|MAP_ANON|MAP_NORESERVE,-1,0); if(g_mem==MAP_FAILED)g_mem=0;
#endif
    if(!g_mem){fprintf(stderr,"cannot reserve 4 GB of address space\n");exit(1);}
}
void mem_commit(u32 a,u32 n){for(u32 p=a>>16;p<=(u32)(((u64)a+n-1)>>16);p++)if(!committed[p]){
#ifdef _WIN32
    VirtualAlloc(g_mem+((u64)p<<16),65536,MEM_COMMIT,PAGE_READWRITE);
#else
    mprotect(g_mem+((u64)p<<16),65536,PROT_READ|PROT_WRITE);
#endif
    committed[p]=1;}}
bool mem_ok(u32 a,u32 n){if(!n)n=1;if((u64)a+n>1ull<<32)return false;for(u32 p=a>>16;p<=(a+n-1)>>16;p++)if(!committed[p])return false;return true;}
// size-class heap (quarter powers of two), 16-byte header holding size and class
#define HEAP_LO 0x01000000u
#define HEAP_HI 0x40000000u
static u32 hbrk=HEAP_LO,hfree[128],vbrk=HEAP_HI;
static u32 cls_of(u32 n,u32*sz){if(n<64){u32 k=(n+15)/16;if(!k)k=1;*sz=k*16;return k-1;}
    int b=31-__builtin_clz(n);u32 q=1u<<(b-2),k=(n-(1u<<b)+q-1)/q;*sz=(1u<<b)+k*q;return 4+(b-6)*4+k;}
u32 galloc(u32 n){u32 sz,k=cls_of(n,&sz),p=hfree[k];
    if(p)hfree[k]=L32(p);
    else{if((u64)hbrk+sz+16>HEAP_HI){LOG("guest heap exhausted (%u bytes asked)",n);return 0;}p=hbrk+16;mem_commit(hbrk,sz+16);hbrk+=sz+16;}
    P32(p-16,n);P32(p-12,k);P32(p-8,0x4d454d21);memset(G(p),0,n);return p;}
void gfree(u32 p){if(!p)return;if(L32(p-8)!=0x4d454d21){LOG("bad free %08x",p);return;}P32(p-8,0);u32 k=L32(p-12);P32(p,hfree[k]);hfree[k]=p;}
u32 gsize(u32 p){return p&&L32(p-8)==0x4d454d21?L32(p-16):0xffffffffu;}
u32 gvalloc(u32 n){n=(n+0xffff)&~0xffffu;if((u64)vbrk+n>0x7fff0000u)return 0;u32 a=vbrk;vbrk+=n;return a;}
u32 gstr(const char*s){u32 n=(u32)strlen(s)+1,p=galloc(n);memcpy(G(p),s,n);return p;}

// ---- API registry and dispatch
typedef struct{char dll[24],name[64];int nargs;HleFn fn;u32 calls;}Hle;
static Hle*hle;static u32 nhle;
void hle_reg(const char*d,const char*n,int na,HleFn f){if(nhle%256==0)hle=realloc(hle,(nhle+256)*sizeof*hle);Hle*h=&hle[nhle++];memset(h,0,sizeof*h);snprintf(h->dll,24,"%s",d);snprintf(h->name,64,"%s",n);h->nargs=na;h->fn=f;}
#define THUNK 0xF0000000u
static u32 find(const char*d,const char*n){if(!SDL_strcasecmp(d,"WINMM"))d="WIN32";for(u32 i=0;i<nhle;i++)if(!strcmp(hle[i].name,n)&&!SDL_strcasecmp(hle[i].dll,d))return i;return ~0u;}
u32 hle_addr(const char*d,const char*n){u32 i=find(d,n);return i==~0u?0:THUNK+i*16;}
static u32 missing(const char*d,const char*n){u32 i=find(d,n);if(i==~0u){i=nhle;hle_reg(d,n,0,0);}return THUNK+i*16;}
u32 hle_vtable(const char*cls,const char*const*names,const int*na,int n){(void)na;u32 v=galloc(4*(u32)n);for(int i=0;i<n;i++)P32(v+4*(u32)i,missing(cls,names[i]));return v;}
u32 com_new(u32 vt,u32 extra){u32 o=galloc(16+extra);P32(o,vt);P32(o+4,1);return o;}
static u32 trace[64],tpos;
bool hle_dll(const char*d){if(!SDL_strcasecmp(d,"WINMM"))d="WIN32";for(u32 i=0;i<nhle;i++)if(!SDL_strcasecmp(hle[i].dll,d)&&hle[i].fn)return true;return false;}

// ---- compiled modules: the exe and the DLLs that were translated with it
static GuestModule*mods;
void guest_register(GuestModule*m){m->next=mods;mods=m;}
GuestModule*mod_find(u32 a){for(GuestModule*m=mods;m;m=m->next)if(m->at&&a-m->text_lo<m->text_hi-m->text_lo)return m;return 0;}
GuestModule*mod_named(const char*n){for(GuestModule*m=mods;m;m=m->next)if(!SDL_strcasecmp(m->name,n))return m;return 0;}
bool mod_native(GuestModule*m,u32 a,Fn*f){*f=m->direct[a-m->text_lo];return *f!=0;}
void rt_interp(CPU*c,u32 pc,u32 S);
// Variants: code of the exe compiled as it is after the DLLs' usual patches. One is used only while the bytes it was
// compiled from are what is in memory; the targets of jumps into the DLLs are read at run time and not compared.
static bool var_ok(GuestModule*m,u32 v){u32 lo=0,hi=m->nvcov;while(lo<hi){u32 k=(lo+hi)/2;if(m->vcov[k].fn<v)lo=k+1;else hi=k;}u32 h=2166136261u;
    for(;lo<m->nvcov&&m->vcov[lo].fn==v;lo++){u32 a=m->vcov[lo].lo,e=m->vcov[lo].hi,x=0,y=m->nvmask-1;while(x<y){u32 k=(x+y)/2;if(m->vmask[k]+4<=a)x=k+1;else y=k;}
        for(;a<e;a++){while(x<m->nvmask-1&&m->vmask[x]+4<=a)x++;bool z=x<m->nvmask-1&&a>=m->vmask[x];h=(h^(z?0:R8(g_mem,a)))*16777619u;}}
    return h==m->var[v].hash;}
// The radar update (0x467440) does nothing with fewer than two players, but tplayx.dll hooks its end and there uses
// pointers that only its hook at the loop start sets: it crashed when the other player left while the game was loading.
static bool radar_idle(u32 a){if(a!=0x467440)return false;u32 g=L32(0x511de8);return g&&mem_ok(g+0x2a3c,2)&&R16(g_mem,g+0x2a3c)<2;}
static void ret_only(CPU*c){c->esp+=4;}
Fn mod_variant(u32 a){if(radar_idle(a))return ret_only;GuestModule*m=mod_find(a);if(!m||!m->vat)return 0;u32 i=m->vat[a-m->text_lo];if(!i--)return 0;if(!m->vok[i]){m->vok[i]=var_ok(m,i)?1:2;VLOG("patched code at %x: %s",a,m->vok[i]==1?"compiled":"interpreted");}return m->vok[i]==1?m->var[i].fn:0;}
static void variants_init(GuestModule*m){if(!m->nvar)return;m->vat=calloc(m->text_hi-m->text_lo,2);m->vok=calloc(m->nvar,1);for(u32 i=0;i<m->nvar;i++)m->vat[m->var[i].addr-m->text_lo]=(u16)(i+1);}
// where interpreted code entered the exe, for the snapshot
static u32 seen[4096],nseen;void code_seen(u32 a){for(u32 i=0;i<nseen;i++)if(seen[i]==a)return;if(nseen<4096)seen[nseen++]=a;}
static const char*g_dump,*g_learn;
static void dump_patches(const char*f){GuestModule*m=mod_named("totala");FILE*o=fopen(f,"wb");if(!m||!o){LOG("cannot write %s",f);return;}u32 h[2]={m->text_hi-m->text_lo,nseen};fwrite(h,4,2,o);fwrite(G(m->text_lo),1,h[0],o);fwrite(seen,4,nseen,o);fclose(o);LOG("patch snapshot written to %s, %u entry points",f,nseen);}
#ifdef TA_RE // handwritten C++ in place of translated functions, see re/; off unless the program is built with it and TA_RE is set
bool re_hook(CPU*c,u32 a);bool re_init(CPU*c);void re_report(void);
#else
#define re_hook(c,a) false
#define re_init(c) false
#define re_report()
#endif
void rt_patched(CPU*c){if(radar_idle(c->ipc)){ret_only(c);return;}if(text_hook(c,c->ipc))return;if(re_hook(c,c->ipc))return;rt_interp(c,c->ipc,c->esp);}
void rt_atexit(void){re_report();if(g_learn)dump_patches(g_learn);}
// Called after guest memory was written that may hold code. Functions whose bytes now differ from the original go to
// the interpreter; if a patch is undone, the compiled version is used again.
void code_changed(u32 a,u32 n){GuestModule*m=mod_find(a);if(!m||!n)return;
    if(m->nvar)for(u32 i=0;i<m->nvcov;i++)if(m->vcov[i].hi>a&&m->vcov[i].lo<a+n)m->vok[m->vcov[i].fn]=0;
    for(u32 i=0;i<m->ncov;i++){const GuestCov*v=&m->cov[i];if(v->hi<=a||v->lo>=a+n)continue;u32 f=v->fn;bool d=false;
        for(u32 k=0;k<m->ncov&&!d;k++)if(m->cov[k].fn==f)d=memcmp(G(m->cov[k].lo),m->orig+(m->cov[k].lo-m->text_lo),m->cov[k].hi-m->cov[k].lo)!=0;
        if(g_verbose&&d!=(m->ov[f]!=0))VLOG("%s: function %x %s",m->name,m->fn[f].addr,d?"patched":"restored");m->ov[f]=d;}}
void code_rescan(void){for(GuestModule*m=mods;m;m=m->next)if(m->at){u32 n=m->text_hi-m->text_lo;u8*p=G(m->text_lo);static u8*last[8];int k=0;for(GuestModule*q=mods;q!=m;q=q->next)k++;if(!last[k]){last[k]=malloc(n);memcpy(last[k],m->orig,n);}
    if(!memcmp(last[k],p,n))continue;for(u32 i=0;i<n;){if(p[i]==last[k][i]){i++;continue;}u32 j=i;while(j<n&&p[j]!=last[k][j])j++;memcpy(last[k]+i,p+i,j-i);code_changed(m->text_lo+i,j-i);i=j;}}}
static bool run_hle(CPU*c,u32 a){u32 i=(a-THUNK)/16;if(a<THUNK||i>=nhle)return false;Hle*h=&hle[i];trace[tpos++&63]=i;h->calls++;
    if(!h->fn)rt_fatal(c,"unimplemented API %s!%s",h->dll,h->name);
    if(g_verbose>1&&(g_verbose>2||!strncmp(h->dll,"DP",2)))LOG("[%u] %s(%x,%x,%x,%x) from %x",c->tid,h->name,A(0),A(1),A(2),A(3),L32(c->esp));
    u32 sp=c->esp;u32 r=h->fn(c);c->eax=r;c->esp=sp+4+(h->nargs>0?4*(u32)h->nargs:0);return true;}
// a call: the return address is on top of the stack
void rt_call(CPU*c,u32 a){GuestModule*m=mod_find(a);u32 xs=c->xs,xr=c->xr;c->xs=c->esp;c->xr=L32(c->esp);c->depth++;
    if(m){Fn f=m->direct[a-m->text_lo];if(f)f(c);else rt_interp(c,a,c->esp);}
    else if(!run_hle(c,a)){if(!mem_ok(a,1)||a>=THUNK)rt_fatal(c,"call to bad address %08x",a);rt_interp(c,a,c->esp);}
    c->depth--;c->xs=xs;c->xr=xr;}
// a tail jump. depth 0 means the interpreter called this chain directly, so it can take over at any address.
static void land(CPU*c,u32 a);
void rt_jump(CPU*c,u32 a){if(c->unwinding&&a<THUNK)land(c,a);GuestModule*m=mod_find(a);Fn f=m?m->direct[a-m->text_lo]:0;if(f){f(c);return;}if(run_hle(c,a))return;
    if(!mem_ok(a,1)||a>=THUNK)rt_fatal(c,"jump to bad address %08x",a);
    if(!c->depth){c->resume=a;return;}rt_interp(c,a,c->esp);}
// Exceptions: a guest handler ends by resetting the stack and jumping into the function that catches. That function's C
// frame cannot be re-entered in the middle, so control unwinds to the call_guest that ran it and the interpreter
// finishes the frame from there (what it calls is compiled code again).
// from the exe, which only ever tail-jumps with its return address on top
void rt_tail(CPU*c,u32 a){u32 xs=c->xs,xr=c->xr;c->xs=c->esp;c->xr=L32(c->esp);c->depth++;rt_jump(c,a);c->depth--;c->xs=xs;c->xr=xr;}
#include <setjmp.h>
typedef struct Jf{jmp_buf jb;struct Jf*prev;u32 S;}Jf;
u32 call_guest(CPU*c,u32 fn,int n,...){va_list v;va_start(v,n);u32 args[16];for(int i=0;i<n;i++)args[i]=va_arg(v,u32);va_end(v);
    CPU s=*c;c->esp-=4*(u32)n+64;c->esp&=~15u;for(int i=0;i<n;i++)P32(c->esp+4*(u32)i,args[i]);c->esp-=4;P32(c->esp,0xFFFFFFF0u);
    Jf j;j.prev=c->jf;j.S=c->esp;c->jf=&j;
    int k=setjmp(j.jb);if(!k)rt_call(c,fn);else if(k==1){c->depth=1;c->xs=j.S;c->xr=0xFFFFFFF0u;rt_interp(c,c->upc,j.S);}
    c->jf=j.prev;c->depth=s.depth;c->xs=s.xs;c->xr=s.xr;
    u32 r=c->eax;c->eax=s.eax;c->ecx=s.ecx;c->edx=s.edx;c->ebx=s.ebx;c->esp=s.esp;c->ebp=s.ebp;c->esi=s.esi;c->edi=s.edi;return r;}
static void land(CPU*c,u32 a){c->unwinding=0;Jf*j=c->jf;while(j&&j->S<c->esp)j=j->prev;if(!j)rt_fatal(c,"exception target %08x is outside every frame",a);c->jf=j;c->upc=a;VLOG("exception caught at %08x",a);longjmp(j->jb,1);}
// the callee changed its return address: the interpreter can go there itself, compiled callers cannot
void rt_retto(CPU*c,u32 p,u32 t){if(p==c->xs&&!c->depth){c->resume=t;return;}land(c,t);}
// a return through a slot other than the current call's: leave all frames in between
void rt_farret(CPU*c,u32 n){u32 p=c->esp,t=L32(p);Jf*j=c->jf;c->esp+=n;if(p<c->xs){rt_jump(c,t);return;} // push address; ret
    if(t==0xFFFFFFF0u){while(j&&j->S!=p)j=j->prev;if(!j)rt_fatal(c,"return to a finished call");c->jf=j;longjmp(j->jb,2);}
    if(p==c->xs){rt_retto(c,p,t);return;}
    VLOG("return over several frames to %08x (slot %x, expected %x holding %x)",t,p,c->xs,c->xr);land(c,t);}
u32 guest_raise(CPU*c,u32 code,u32 flags,u32 n,u32 args){static u32 pool,k;if(!pool)pool=galloc(16*1024);u32 r=pool+1024*(k++&15),x=r+128,d=x+800;memset(G(r),0,1024);
    P32(r,code);P32(r+4,flags&1);P32(r+12,L32(c->esp));if(n>15)n=15;P32(r+16,n);for(u32 i=0;i<n;i++)P32(r+20+4*i,L32(args+4*i));
    P32(x,0x10007);P32(x+0xb4,c->ebp);P32(x+0xb8,L32(c->esp));P32(x+0xc4,c->esp);
    VLOG("exception %08x from %08x (%x %x %x)",code,L32(c->esp),n?L32(args):0,n>1?L32(args+4):0,n>2?L32(args+8):0);
    for(u32 f=L32(c->fsbase);f&&f!=~0u;f=L32(f)){u32 h=L32(f+4);if(call_guest(c,h,4,r,f,x,d)==0)return 0;}
    rt_fatal(c,"unhandled exception %08x",code);}
void guest_unwind(CPU*c,u32 target,u32 rec){static u32 own;if(!own)own=galloc(1024);if(!rec){rec=own;P32(rec,0xC0000027u);}P32(rec+4,L32(rec+4)|2|(target?0:4));
    for(u32 f=L32(c->fsbase);f&&f!=~0u&&f!=target;){u32 nx=L32(f);call_guest(c,L32(f+4),4,rec,f,own+128,own+1000);P32(c->fsbase,nx);f=nx;}
    if(target)P32(c->fsbase,target);c->unwinding=1;}

// ---- faults
static void report(CPU*c){if(!c)return;
    LOG("  thread %u eax=%08x ecx=%08x edx=%08x ebx=%08x esp=%08x ebp=%08x esi=%08x edi=%08x (registers as of the last call)",c->tid,c->eax,c->ecx,c->edx,c->ebx,c->esp,c->ebp,c->esi,c->edi);
    char b[1024];int k=0;u32 sp=c->esp;for(int i=0,n=0;i<600&&n<24&&mem_ok(sp,4);i++,sp+=4){u32 v=L32(sp);if(v>0x1000&&mod_find(v)&&(R8(g_mem,v-5)==0xe8||R8(g_mem,v-6)==0xff||R8(g_mem,v-2)==0xff||R8(g_mem,v-3)==0xff)){k+=snprintf(b+k,sizeof b-(size_t)k," %x",v);n++;}}
    LOG("  guest return addresses:%s",k?b:" none");k=0;for(u32 i=0;i<24;i++){u32 q=tpos-24+i;if(q<tpos)k+=snprintf(b+k,sizeof b-(size_t)k," %s",hle[trace[q&63]].name);}LOG("  last API calls:%s",k?b:"");extern _Thread_local u32 itrace[64],itpos;if(itpos){k=0;for(u32 i=0;i<24;i+=2)k+=snprintf(b+k,sizeof b-(size_t)k," %x>%x",itrace[(itpos-24+i)&63],itrace[(itpos-23+i)&63]);LOG("  interpreter jumps:%s",b);u32 t=itrace[(itpos-1)&63],f=itrace[(itpos-2)&63];for(int q=0;q<2;q++){u32 a=q?t:f;if(!mem_ok(a,32))continue;k=0;for(u32 i=0;i<32;i++)k+=snprintf(b+k,sizeof b-(size_t)k,"%02x",R8(g_mem,a+i));LOG("  bytes at %08x: %s",a,b);}}}
_Noreturn static void die(void){if(logfp)fflush(logfp);
#ifdef _WIN32
    ExitProcess(3);
#else
    _exit(3);
#endif
}
_Noreturn void rt_fatal(CPU*c,const char*f,...){va_list a;char b[1024];va_start(a,f);vsnprintf(b,sizeof b,f,a);va_end(a);LOG("FATAL: %s",b);report(c);die();}
_Noreturn void rt_trap(CPU*c,u32 a){rt_fatal(c,"trap at %08x",a);}
// as on Windows, the program's own exception handlers get it first; DIVCHK has saved the registers
_Noreturn void rt_divzero(CPU*c,u32 a){LOG("divide error at %08x",a);c->esp-=4;P32(c->esp,a);guest_raise(c,0xC0000094u,0,0,0);rt_fatal(c,"divide error at %08x",a);}
void x_cpuid(u32*a,u32*b,u32*c,u32*d){if(*a==0){*a=1;*b=0x756e6547;*d=0x49656e69;*c=0x6c65746e;}else{*a=0x52c;*b=*c=0;*d=0x11;}} // plain Pentium: no MMX paths
// the DLLs are told about SSE and SSE2, which is translated for them
void x_cpuid2(u32*a,u32*b,u32*c,u32*d){if(*a==0){x_cpuid(a,b,c,d);}else if(*a==1){*a=0xf29;*b=*c=0;*d=0x06000111|0x8000;}else *a=*b=*c=*d=0;}
u64 x_rdtsc(void){return SDL_GetPerformanceCounter()*(1000000000ull/SDL_GetPerformanceFrequency()?1000000000ull/SDL_GetPerformanceFrequency():1);}
#ifdef _WIN32
static LONG WINAPI onfault(EXCEPTION_POINTERS*e){u64 a=e->ExceptionRecord->NumberParameters>1?e->ExceptionRecord->ExceptionInformation[1]:0;LOG("FATAL: host exception %08lx, guest address %llx",e->ExceptionRecord->ExceptionCode,(unsigned long long)(a-(u64)g_mem));report(tl_cpu);die();}
#else
#include <execinfo.h>
// Verbose crash report: the locals of the innermost guest frames; pointers are followed for a few bytes.
static void frame_dump(CPU*c){if(!c)return;u32 f=c->ebp;for(int k=0;k<2&&mem_ok(f,8);k++){LOG("  frame %x returns to %x",f,L32(f+4));
        for(u32 a=f+0x20;a+4>f-0x1a0;a-=4){if(!mem_ok(a,4))continue;u32 v=L32(a);char t[200];int n=snprintf(t,200,"    [%c%x] %08x",a<f?'-':'+',a<f?f-a:a-f,v);if(v>0x10000&&mem_ok(v-8,40)){n+=snprintf(t+n,(size_t)(200-n)," (%x,%x)",L32(v-8),L32(v-4));for(u32 j=0;j<32&&n<190;j++)n+=snprintf(t+n,(size_t)(200-n)," %02x",R8(g_mem,v+j));}if(v)LOG("%s",t);}
        if(!k)for(int j=0;j<3;j++){static const u32 at[3]={8,0x48,0x54};u32 v=mem_ok(f-at[j],4)?L32(f-at[j]):0;if(v<0x10000||!mem_ok(v-8,8))continue;u32 n=L32(v-4);if(!n||n>4096||!mem_ok(v,n))continue;char*b=malloc(2*n+1);for(u32 i=0;i<n;i++)snprintf(b+2*i,3,"%02x",R8(g_mem,v+i));LOG("  bytes at [-%x], %u: %.2000s",at[j],n,b);if(n>1000)LOG("  more: %s",b+2000);free(b);}
        f=L32(f);}}
static void onsig(int s,siginfo_t*i,void*u){(void)u;u64 a=(u64)i->si_addr-(u64)g_mem;LOG("FATAL: signal %d, %s address %llx",s,a>>32?"host":"guest",(unsigned long long)(a>>32?(u64)i->si_addr:a));report(tl_cpu);if(g_verbose)frame_dump(tl_cpu);
    void*bt[24];int n=backtrace(bt,24);backtrace_symbols_fd(bt,n,2);die();}
#endif

// ---- the guest lock: fair (ticket) so a polling thread cannot starve the others
static u32 gheld,gkept;static SDL_Mutex*gm;static SDL_Condition*gc;static u32 gnext,gserv;static SDL_Mutex*em;static SDL_Condition*ec;static u32 eseq;static SDL_ThreadID mainid;
void gil_lock(void){SDL_LockMutex(gm);u32 t=gnext++;while(gserv!=t)SDL_WaitCondition(gc,gm);SDL_UnlockMutex(gm);gheld=now_ms();gkept=0;}
void gil_unlock(void){SDL_LockMutex(gm);gserv++;SDL_BroadcastCondition(gc);SDL_UnlockMutex(gm);}
// Clock reads are where a polling thread lets the others run. The game's loader thread queues network messages while the
// main thread sends them, with no lock of its own: the queue and the packet buffer must not change hands half-way. So a
// thread in that code (0x44f940-0x44fd3c packets, 0x4614e0-0x462c00 queue), or one that holds a critical section, keeps
// going. It gives way after 50 ms and 5000 clock reads, in case an old return address on the stack only looks like one.
static bool in_send(void){CPU*c=tl_cpu;if(!c)return false;if(c->ncs)return true;u32 a=c->esp&~3u,e=a+16384;if(e>c->stkbase+0x10000+c->stksize)e=c->stkbase+0x10000+c->stksize;
    for(;a<e;a+=4){u32 v=L32(a);if((v-0x44f940u<0x3fcu||v-0x4614e0u<0x1720u)&&(R8(g_mem,v-5)==0xe8||R8(g_mem,v-6)==0xff))return true;}return false;}
void gil_yield(void){if(gnext-gserv>1&&((now_ms()-gheld>50&&gkept>5000)||!in_send())){gil_unlock();gil_lock();}else gkept++;}
void ev_notify(void){SDL_LockMutex(em);eseq++;SDL_BroadcastCondition(ec);SDL_UnlockMutex(em);}
void ev_wait(u32 ms){SDL_LockMutex(em);u32 s=eseq;gil_unlock();if(s==eseq)SDL_WaitConditionTimeout(ec,em,(Sint32)ms);SDL_UnlockMutex(em);gil_lock();}
bool on_main(void){return SDL_GetCurrentThreadID()==mainid;}

static struct{u32 lo,n;GuestModule*m;}tlsm[8];static int ntls;static u32 ntid=1;
static GuestModule*loadorder[8];static int nload;
// Stacks and thread blocks of finished threads are used again: tplayx.dll starts a thread on every timer tick.
static struct{u32 a,n;}freestk[256];static int nfreestk;
CPU*cpu_new(u32 stack){CPU*c=calloc(1,sizeof*c);c->tid=ntid++;c->depth=1;c->fcw=0x27f;stack=(stack+0xffff)&~0xffffu;if(stack<0x100000)stack=0x100000;
    u32 b=0;for(int i=0;i<nfreestk;i++)if(freestk[i].n==stack){b=freestk[i].a;freestk[i]=freestk[--nfreestk];break;}
    if(!b){b=gvalloc(stack+0x10000);if(!b){LOG("no address space for another thread");free(c);return 0;}mem_commit(b+0x10000,stack);}c->stkbase=b;c->stksize=stack;c->esp=b+0x10000+stack-256;
    u32 t=galloc(0x1000);c->fsbase=t;P32(t,0xffffffffu);P32(t+4,b+0x10000+stack);P32(t+8,b+0x10000);memset(G(t),0,0x1000);P32(t,0xffffffffu);P32(t+4,b+0x10000+stack);P32(t+8,b+0x10000);P32(t+0x18,t);P32(t+0x24,c->tid);
    static u32 peb;if(!peb){peb=galloc(0x1000);memset(G(peb),0,0x1000);P32(peb+8,0x400000);P32(peb+0x10,peb+0x800);}P32(t+0x30,peb); // process block: image base, (empty) process parameters
    
    u32 arr=galloc(256);memset(G(arr),0,256);for(int i=0;i<ntls;i++){u32 blk=galloc(tlsm[i].n+16);memcpy(G(blk),G(tlsm[i].lo),tlsm[i].n);P32(arr+4*(u32)i,blk);}P32(t+0x2c,arr);return c;}
typedef struct{CPU*c;u32 fn,arg;void(*done)(void*,u32);void*ud;}Start;
static void cpu_free(CPU*c){u32 arr=L32(c->fsbase+0x2c);for(int i=0;i<64;i++)if(L32(arr+4*(u32)i))gfree(L32(arr+4*(u32)i));gfree(arr);gfree(c->fsbase);
    if(nfreestk<256){freestk[nfreestk].a=c->stkbase;freestk[nfreestk++].n=c->stksize;}free(c);}
static void dll_notify(CPU*c,u32 why){for(int i=0;i<nload;i++){GuestModule*m=loadorder[why==2?i:nload-1-i];if(m->started&&m->entry&&m->base!=0x400000&&!m->nothreads)call_guest(c,m->entry,3,m->at,why,0);}} // DLL_THREAD_ATTACH/DETACH
static _Thread_local jmp_buf tl_exit;static _Thread_local u32 tl_code;
void thread_exit(u32 code){tl_code=code;longjmp(tl_exit,1);}
static int thr(void*p){Start*volatile s=p;tl_cpu=s->c;gil_lock();u32 esp0=s->c->esp;const u32 volatile sp=esp0;
    if(!setjmp(tl_exit)){dll_notify(s->c,2);tl_code=call_guest(s->c,s->fn,1,s->arg);}
    CPU*c=s->c;c->esp=sp;c->jf=0;c->unwinding=0;c->depth=1;c->resume=0;P32(c->fsbase,0xffffffffu);u32 code=tl_code;if(!setjmp(tl_exit))dll_notify(c,3);
    s->done(s->ud,code);cpu_free(s->c);tl_cpu=0;ev_notify();gil_unlock();free(s);return 0;}
bool thread_start(CPU*c,u32 fn,u32 arg,void(*done)(void*,u32),void*ud){Start*s=malloc(sizeof*s);*s=(Start){c,fn,arg,done,ud};SDL_PropertiesID o=SDL_CreateProperties();SDL_SetPointerProperty(o,SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER,(void*)thr);SDL_SetStringProperty(o,SDL_PROP_THREAD_CREATE_NAME_STRING,"guest");SDL_SetPointerProperty(o,SDL_PROP_THREAD_CREATE_USERDATA_POINTER,s);SDL_SetNumberProperty(o,SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER,16<<20);SDL_Thread*t=SDL_CreateThreadWithProperties(o);SDL_DestroyProperties(o);if(t)SDL_DetachThread(t);return t!=0;}

// ---- loader
#define rd32(o) (*(u32*)memcpy(&(u32){0},f+(o),4))
#define rd16(o) (*(u16*)memcpy(&(u16){0},f+(o),2))
static u32 mod_exp(GuestModule*m,const char*name,u32 ord){u32 b=m->base,pe=b+L32(b+0x3c),d=L32(pe+24+96);if(!d)return 0;d+=b;u32 base=L32(d+16),nf=L32(d+20),nn=L32(d+24),af=b+L32(d+28),an=b+L32(d+32),ao=b+L32(d+36);
    if(name){for(u32 i=0;i<nn;i++)if(!strcmp(GS(b+L32(an+4*i)),name))return b+L32(af+4*R16(g_mem,ao+2*i));return 0;}
    return ord-base<nf&&L32(af+4*(ord-base))?b+L32(af+4*(ord-base)):0;}
static bool load(GuestModule*m,const char*path);bool g_nodlls,g_window;
static bool load_named(const char*n,GuestModule**o){GuestModule*m=g_nodlls?0:mod_named(n);*o=m;if(!m)return false;char p[1100],w[64];snprintf(w,64,"C:\\TOTALA\\%s.dll",n);return m->at||(host_path(w,p,sizeof p,false)&&load(m,p));}
static u32 mod_export(GuestModule*m,const char*name,u32 ord){u32 a=mod_exp(m,name,ord),pe=m->at+L32(m->at+0x3c),d=m->at+L32(pe+24+96);if(!a||a-d>=L32(pe+24+100))return a;
    char f[64];snprintf(f,64,"%s",GS(a));char*dot=strchr(f,'.');if(!dot)return 0;*dot=0;GuestModule*t;return load_named(f,&t)?mod_export(t,dot+1,0):0;} // "module.function"
u32 mod_proc(u32 h,const char*name,u32 ord){for(GuestModule*m=mods;m;m=m->next)if(m->at==h)return mod_export(m,name,ord);return 0;}
GuestModule*mod_at(u32 a){for(GuestModule*m=mods;m;m=m->next)if(m->at&&a-m->base<m->size)return m;return 0;}
int mod_list(GuestModule**o,int n){int k=0;GuestModule*t=mod_named("totala");if(t&&t->at&&k<n)o[k++]=t;for(GuestModule*m=mods;m;m=m->next)if(m->at&&m!=t&&k<n)o[k++]=m;return k;}
// tdraw.dll and tplayx.dll stand in for ddraw.dll and dplayx.dll, as they do when the game runs on Windows
// With the Community Patch's dplayx.dll in the game folder things go as on Windows: the exe loads that, which applies the
// settings, connects tdraw.dll and passes DirectPlay calls to tplayx.dll. Without it the two are connected directly.
static GuestModule*stand_in(GuestModule*into,const char*dll){GuestModule*m=0;if(into->base!=0x400000)return 0;bool cp=mod_named("dplayx")&&load_named("dplayx",&m);
    if(!SDL_strcasecmp(dll,"DPLAYX")){if(cp)return m;return load_named("tplayx",&m)?m:0;}if(!SDL_strcasecmp(dll,"DDRAW")&&!cp)return load_named("tdraw",&m)?m:0;return 0;}
u32 mod_load(CPU*c,const char*n){GuestModule*m;int k=nload;if(!load_named(n,&m))return 0; // LoadLibrary
    for(;k<nload;k++){GuestModule*q=loadorder[k];for(int i=0;i<ntls;i++)if(tlsm[i].m==q){u32 b=galloc(tlsm[i].n+16);memcpy(G(b),G(tlsm[i].lo),tlsm[i].n);P32(L32(c->fsbase+0x2c)+4*(u32)i,b);}LOG("starting %s.dll",q->name);q->started=1;call_guest(c,q->entry,3,q->at,1,0);code_rescan();}return m->at;}
static bool load(GuestModule*m,const char*path){if(m->at)return true;FILE*h=fopen(path,"rb");if(!h){LOG("cannot open %s",path);return false;}fseek(h,0,SEEK_END);long n=ftell(h);rewind(h);u8*f=malloc((size_t)n+64);if(fread(f,1,(size_t)n,h)!=(size_t)n){fclose(h);return false;}fclose(h);
    u32 pe=rd32(0x3c),opt=pe+24,base=rd32(opt+28),size=rd32(opt+56),so=opt+rd16(pe+20);
    u32 delta=m->base-base;if(size!=m->size||m->base+rd32(opt+16)!=m->entry){LOG("%s is not the file this program was built from",path);free(f);return false;}
    base=m->base;mem_commit(base,size);memcpy(G(base),f,rd32(opt+60));
    for(int i=0;i<rd16(pe+6);i++){u32 o=so+40*(u32)i,va=rd32(o+12),rs=rd32(o+16),rp=rd32(o+20);if(va+rs>((size+0xffff)&~0xffffu))rs=size-va;if(rp+rs<=(u32)n)memcpy(G(base+va),f+rp,rs);}
    if(delta&&rd32(opt+96+40))for(u32 r=base+rd32(opt+96+40),e=r+rd32(opt+96+44);r<e&&L32(r+4);r+=L32(r+4))for(u32 k=8;k<L32(r+4);k+=2){u32 v=R16(g_mem,r+k);if(v>>12==3){u32 a=base+L32(r)+(v&0xfff);P32(a,L32(a)+delta);}}
    u32 sum=2166136261u;for(u32 a=m->text_lo;a<m->text_hi;a++)sum=(sum^R8(g_mem,a))*16777619u;
    if(sum!=m->sum){LOG("%s has different code from the file this program was built from; rebuild it",path);free(f);return false;}
    m->at=base;u32 tn=m->text_hi-m->text_lo;m->orig=malloc(tn);memcpy(m->orig,G(m->text_lo),tn);
    m->direct=calloc(tn,sizeof(Fn));for(u32 i=0;i<m->nfn;i++)m->direct[m->fn[i].addr-m->text_lo]=m->fn[i].fn;variants_init(m);
    if(rd32(opt+96+8))for(u32 d=base+rd32(opt+96+8);L32(d+12);d+=20){const char*dll=GS(base+L32(d+12));char dn[24];snprintf(dn,24,"%s",dll);char*dot=strrchr(dn,'.');if(dot)*dot=0;
        GuestModule*sub=stand_in(m,dn);
        u32 ilt=L32(d)?L32(d):L32(d+16),iat=L32(d+16);
        for(u32 k=0;;k+=4){u32 v=L32(base+ilt+k);if(!v)break;char nm[64];if(v>>31)snprintf(nm,64,"#%u",v&0xffff);else snprintf(nm,64,"%s",GS(base+v+2));
            u32 t=sub&&sub!=m?mod_export(sub,v>>31?0:nm,v&0xffff):0;if(!t)t=missing(dn,nm);P32(base+iat+k,t);if(g_verbose&&t>=THUNK&&!hle[(t-THUNK)/16].fn)LOG("%s: missing %s!%s",m->name,dn,nm);}}
    u32 tls=rd32(opt+96+72);if(tls&&ntls<8){tls+=base;tlsm[ntls].m=m;tlsm[ntls].lo=L32(tls);tlsm[ntls].n=L32(tls+4)-L32(tls);P32(L32(tls+8),(u32)ntls++);}
    if(base!=0x400000)loadorder[nload++]=m;LOG("loaded %s at %08x, %u functions",m->name,base,m->nfn);
    free(f);return true;}
char g_cmdline[1024];
// While it loads the unit types, the game (0x42d2e0) collects what a unit can build in a block for 30 entries and does not check.
// ProTA has units with up to 35. At the end of a page of small blocks the rest destroyed the head of the next page: a crash.
// Room for 60, unless a DLL has changed this already.
static void more_build_entries(void){u8*p=G(0x42d971);if(p[0]==0x6a&&p[1]==0x3c){p[1]=0x78;code_rescan();}}
int main(int argc,char**argv){
    const char*gd=0,*ud=0;snprintf(g_cmdline,sizeof g_cmdline,"C:\\TOTALA\\TotalA.exe");
    for(int i=1;i<argc;i++){int lk=lobby_args(argv+i,argc-i);if(lk){i+=lk-1;continue;}if(!strcmp(argv[i],"--no-dlls"))g_nodlls=true;else if(!strcmp(argv[i],"--window"))g_window=true;else if(!strcmp(argv[i],"--dump-patches")&&i+1<argc)g_dump=argv[++i];else if(!strcmp(argv[i],"--learn")&&i+1<argc)g_learn=argv[++i];else if(!strcmp(argv[i],"--game")&&i+1<argc)gd=argv[++i];else if(!strcmp(argv[i],"--user")&&i+1<argc)ud=argv[++i];else if(!strcmp(argv[i],"-v"))g_verbose++;
        else{size_t k=strlen(g_cmdline);snprintf(g_cmdline+k,sizeof g_cmdline-k," %s",argv[i]);}}
    SDL_SetMainReady();SDL_SetHint(SDL_HINT_MAC_PRESS_AND_HOLD,"0"); // a held key repeats instead of offering accents
    if(!SDL_Init(SDL_INIT_VIDEO|SDL_INIT_AUDIO)){fprintf(stderr,"SDL: %s\n",SDL_GetError());if(!SDL_Init(SDL_INIT_VIDEO))return 1;}
    const char*bp=SDL_GetBasePath();
    if(gd)snprintf(g_gamedir,1000,"%s",gd);else{snprintf(g_gamedir,1000,"%sTotalA.exe",bp?bp:"./");FILE*t=fopen(g_gamedir,"rb");if(t)fclose(t);snprintf(g_gamedir,1000,"%s",t?(bp?bp:"."):".");}
    char*pp=ud?0:SDL_GetPrefPath("","ta-native");snprintf(g_userdir,1000,"%s",ud?ud:pp?pp:".");
    char p[1100];snprintf(p,sizeof p,"%s/ta-native.log",g_userdir);logfp=fopen(p,"w");
    mainid=SDL_GetCurrentThreadID();gm=SDL_CreateMutex();gc=SDL_CreateCondition();em=SDL_CreateMutex();ec=SDL_CreateCondition();
#ifdef _WIN32
    SetUnhandledExceptionFilter(onfault);
#else
    static u8 alt[65536];stack_t ss={.ss_sp=alt,.ss_size=sizeof alt};sigaltstack(&ss,0);
    struct sigaction sa={0};sa.sa_sigaction=onsig;sa.sa_flags=SA_SIGINFO|SA_ONSTACK;sigaction(SIGSEGV,&sa,0);sigaction(SIGBUS,&sa,0);sigaction(SIGILL,&sa,0);
#endif
    mem_init();snprintf(p,sizeof p,"%s/TotalA.exe",g_gamedir);
    GuestModule*ta=mod_named("totala");if(!ta||!load(ta,p)){SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR,"Total Annihilation","TotalA.exe was not found or does not match this build. Start with --game <folder>.",0);return 1;}
    gil_lock();g_cpu0=tl_cpu=cpu_new(0x200000);for(int i=0;i<nload;i++){if(loadorder[i]->started)continue;loadorder[i]->started=1;LOG("starting %s.dll",loadorder[i]->name);call_guest(g_cpu0,loadorder[i]->entry,3,loadorder[i]->base,1,1);code_rescan();}
    if(g_dump){dump_patches(g_dump);return 0;}
    more_build_entries();
    if(re_init(g_cpu0))return 0;
    call_guest(g_cpu0,ta->entry,0);return 0;}
