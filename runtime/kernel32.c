// kernel32, advapi32 and shell32 as used by TotalA.exe.
#define _CRT_RAND_S
#include "rt.h"
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include <ctype.h>
#include <errno.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define mkdir_(p) _mkdir(p)
#else
#include <unistd.h>
#define mkdir_(p) mkdir(p,0755)
#endif
#define K(n,a) HLE("KERNEL32",n,a)
extern char g_cmdline[];
static _Thread_local u32 lasterr;
#define ERR(e,r) return(lasterr=(e),(r))

// ---- handles
enum{H_FREE,H_FILE,H_EVENT,H_SEM,H_THREAD,H_MAP,H_FIND,H_STD,H_MUTEX};
typedef struct{int type,refs;FILE*f;bool wr;char path[1100];int manual;u32 set,max;CPU*cpu;u32 fn,arg,code;bool susp,closed;u32 size,view;char**names;char dir[600];int nn,pos;char*name;}Obj;
static Obj*objs[4096];
static u32 hnew(int t){for(u32 i=1;i<4096;i++)if(!objs[i]){objs[i]=calloc(1,sizeof(Obj));objs[i]->type=t;objs[i]->refs=1;return i*4;}LOG("out of handles");return 0;}
static Obj*hget(u32 h,int t){if(h&3||h/4>=4096)return 0;Obj*o=objs[h/4];return o&&(!t||o->type==t)?o:0;}
void event_set(u32 h){Obj*o=hget(h,H_EVENT);if(o){o->set=1;ev_notify();}}
K(CloseHandle,1){u32 h=A(0);Obj*o=hget(h,0);if(!o)ERR(6,0);if(--o->refs>0)return 1;if(o->type==H_MAP&&o->name){o->refs=1;return 1;}objs[h/4]=0;if(o->f)fclose(o->f);if(o->names){for(int i=0;i<o->nn;i++)free(o->names[i]);free(o->names);}if(o->type!=H_THREAD||o->set)free(o);else o->closed=true;return 1;}

// ---- paths: C:\TOTALA is the game folder; writes land in the user folder, which shadows it
static char cwd[600]="";   // relative to the root, '/' separated
static void norm(const char*w,char*o,size_t n){char t[1200];
    if(isalpha((u8)w[0])&&w[1]==':'){w+=2;if(*w=='\\'||*w=='/'){w++;}t[0]=0;
        if(!SDL_strncasecmp(w,"TOTALA",6)&&(w[6]=='\\'||w[6]=='/'||!w[6]))w+=w[6]?7:6;}
    else if(*w=='\\'||*w=='/'){w++;t[0]=0;if(!SDL_strncasecmp(w,"TOTALA",6)&&(w[6]=='\\'||w[6]=='/'||!w[6]))w+=w[6]?7:6;}
    else snprintf(t,sizeof t,"%s",cwd);
    size_t k=strlen(t);snprintf(t+k,sizeof t-k,"%s%s",k?"/":"",w);
    char*parts[64];int np=0;for(char*p=strtok(t,"/\\");p;p=strtok(0,"/\\")){if(!strcmp(p,"."))continue;if(!strcmp(p,"..")){if(np)np--;continue;}if(np<64)parts[np++]=p;}
    o[0]=0;for(int i=0;i<np;i++){size_t l=strlen(o);snprintf(o+l,n-l,"%s%s",l?"/":"",parts[i]);}}
static bool exists(const char*p){struct stat s;return !stat(p,&s);}
// Finds `want` in dir ignoring case. Listings of the (read-only) game folder are cached.
typedef struct{char*dir;char**n;int c;}Dir;
static bool scandir_(const char*dir,const char*want,char*out,size_t n){
#ifdef _WIN32
    (void)dir;(void)want;(void)out;(void)n;return false;   // the file system already ignores case
#else
    static Dir cache[256];static int nc;
    bool ro=!strncmp(dir,g_gamedir,strlen(g_gamedir))&&strncmp(dir,g_userdir,strlen(g_userdir))&&nc<256;
    Dir*e=0;
    if(ro)for(int i=0;i<nc&&!e;i++)if(!strcmp(cache[i].dir,dir))e=&cache[i];
    if(!e){
        Dir t={0};DIR*d=opendir(dir);struct dirent*x;bool hit=false;
        while(d&&!hit&&(x=readdir(d))){
            if(!ro){if(!SDL_strcasecmp(x->d_name,want)){snprintf(out,n,"%s",x->d_name);hit=true;}continue;}
            t.n=realloc(t.n,sizeof(char*)*(size_t)(t.c+1));t.n[t.c++]=strdup(x->d_name);
        }
        if(d)closedir(d);
        if(!ro)return hit;
        t.dir=strdup(dir);cache[nc]=t;e=&cache[nc++];
    }
    for(int i=0;i<e->c;i++)if(!strcmp(e->n[i],want)){snprintf(out,n,"%s",want);return true;} // exact spelling wins
    for(int i=0;i<e->c;i++)if(!SDL_strcasecmp(e->n[i],want)){snprintf(out,n,"%s",e->n[i]);return true;}
    return false;
#endif
}
static bool locate(const char*root,const char*rel,char*out,size_t n){ // case-insensitive walk
    // the game folder is answered from cached listings: a stat per lookup is slow on network and shared drives
#ifdef _WIN32
    bool listed=false;
#else
    bool listed=root==g_gamedir&&strncmp(g_gamedir,g_userdir,strlen(g_userdir));
#endif
    snprintf(out,n,"%s/%s",root,rel);if(!*rel||(!listed&&exists(out)))return exists(out);
    char r[1100],f[300];snprintf(r,sizeof r,"%s",rel);snprintf(out,n,"%s",root);char*sv=0;
    for(char*p=SDL_strtok_r(r,"/",&sv);p;p=SDL_strtok_r(0,"/",&sv)){
        size_t l=strlen(out);snprintf(out+l,n-l,"/%s",p);if(!listed&&exists(out))continue;
        out[l]=0;if(!scandir_(out,p,f,sizeof f))return false;snprintf(out+l,n-l,"/%s",f);
    }
    return true;}
static void mkparents(char*p){for(char*q=p+strlen(g_userdir)+1;(q=strchr(q,'/'));q++){*q=0;mkdir_(p);*q='/';}}
bool host_path(const char*w,char*out,size_t n,bool write){char rel[1100];norm(w,rel,sizeof rel);
    if(locate(g_userdir,rel,out,n))return true;
    if(!write)return locate(g_gamedir,rel,out,n);
    snprintf(out,n,"%s/%s",g_userdir,rel);mkparents(out);return false;}
static void copyfile(const char*a,const char*b){FILE*f=fopen(a,"rb"),*g=fopen(b,"wb");char t[65536];size_t k;if(f&&g)while((k=fread(t,1,sizeof t,f)))fwrite(t,1,k,g);if(f)fclose(f);if(g)fclose(g);}
K(CreateFileA,7){const char*w=GS(A(0));u32 acc=A(1),disp=A(4);char p[1100],q[1100];bool wr=(acc&0x40000000u)!=0;
    if(!strncmp(w,"\\\\.\\",4))ERR(2,~0u);
    bool have=host_path(w,p,sizeof p,false);struct stat st;if(have&&!stat(p,&st)&&S_ISDIR(st.st_mode))ERR(5,~0u);
    if(disp==1&&have)ERR(80,~0u);if((disp==3||disp==5)&&!have){VLOG("open %s: not found",w);ERR(2,~0u);}
    const char*mode="rb";
    if(wr){bool inuser=host_path(w,q,sizeof q,true);bool trunc=disp==2||disp==5||!have;if(!inuser&&!trunc)copyfile(p,q);mode=trunc?"w+b":"r+b";snprintf(p,sizeof p,"%s",q);}
    else if(!have){host_path(w,p,sizeof p,true);mode="w+b";}
    FILE*f=fopen(p,mode);if(!f){LOG("open %s failed: %s",p,strerror(errno));ERR(5,~0u);}
    u32 h=hnew(H_FILE);Obj*o=objs[h/4];o->f=f;o->wr=wr;snprintf(o->path,sizeof o->path,"%s",p);VLOG("open %s -> %s [%s]",w,p,mode);lasterr=have?183:0;return h;}
K(ReadFile,5){Obj*o=hget(A(0),H_FILE);u32 n=A(2),pn=A(3);if(pn)P32(pn,0);if(!o)ERR(6,0);fseek(o->f,0,SEEK_CUR);size_t k=fread(G(A(1)),1,n,o->f);if(pn)P32(pn,(u32)k);return 1;}
K(WriteFile,5){u32 n=A(2),pn=A(3);Obj*o=hget(A(0),0);if(o&&o->type==H_STD){fwrite(G(A(1)),1,n,stderr);if(pn)P32(pn,n);return 1;}if(!o||!o->f)ERR(6,0);fseek(o->f,0,SEEK_CUR);size_t k=fwrite(G(A(1)),1,n,o->f);if(pn)P32(pn,(u32)k);return k==n;}
K(SetFilePointer,4){Obj*o=hget(A(0),H_FILE);if(!o)ERR(6,~0u);s64 d=(s32)A(1);if(A(2)){d=(s64)(((u64)L32(A(2))<<32)|A(1));}if(fseek(o->f,(long)d,A(3)==0?SEEK_SET:A(3)==1?SEEK_CUR:SEEK_END))ERR(131,~0u);long p=ftell(o->f);if(A(2))P32(A(2),(u32)((u64)p>>32));lasterr=0;return (u32)p;}
static u32 flen(Obj*o){long p=ftell(o->f);fseek(o->f,0,SEEK_END);long n=ftell(o->f);fseek(o->f,p,SEEK_SET);return (u32)n;}
K(GetFileSize,2){Obj*o=hget(A(0),H_FILE);if(!o)ERR(6,~0u);if(A(1))P32(A(1),0);return flen(o);}
K(SetEndOfFile,1){Obj*o=hget(A(0),H_FILE);if(!o)ERR(6,0);fflush(o->f);
#ifdef _WIN32
    if(_chsize(_fileno(o->f),ftell(o->f)))ERR(5,0);
#else
    if(ftruncate(fileno(o->f),ftell(o->f)))ERR(5,0);
#endif
    return 1;}
K(FlushFileBuffers,1){Obj*o=hget(A(0),H_FILE);if(o)fflush(o->f);return 1;}
K(GetFileType,1){Obj*o=hget(A(0),0);return !o?0:o->type==H_STD?2:1;}
K(DeleteFileA,1){char p[1100];host_path(GS(A(0)),p,sizeof p,true);if(remove(p))ERR(2,0);return 1;}
K(MoveFileA,2){char p[1100],q[1100];if(!host_path(GS(A(0)),p,sizeof p,false))ERR(2,0);host_path(GS(A(1)),q,sizeof q,true);if(exists(q))ERR(183,0);
    if(!strncmp(p,g_userdir,strlen(g_userdir))){if(rename(p,q))ERR(5,0);}else copyfile(p,q);return 1;}
K(CreateDirectoryA,2){char p[1100];if(host_path(GS(A(0)),p,sizeof p,false))ERR(183,0);host_path(GS(A(0)),p,sizeof p,true);if(mkdir_(p))ERR(3,0);return 1;}
K(SetCurrentDirectoryA,1){char r[600],p[1100];norm(GS(A(0)),r,sizeof r);if(*r&&!locate(g_userdir,r,p,sizeof p)&&!locate(g_gamedir,r,p,sizeof p))ERR(3,0);snprintf(cwd,sizeof cwd,"%s",r);return 1;}
static u32 putstr(u32 buf,u32 n,const char*s){u32 l=(u32)strlen(s);if(l+1>n)return l+1;memcpy(G(buf),s,l+1);return l;}
static void winpath(const char*rel,char*o,size_t n){snprintf(o,n,"C:\\TOTALA%s%s",*rel?"\\":"",rel);for(char*p=o;*p;p++)if(*p=='/')*p='\\';}
K(GetCurrentDirectoryA,2){char b[700];winpath(cwd,b,sizeof b);return putstr(A(1),A(0),b);}
K(GetFullPathNameA,4){char r[1100],b[1200];norm(GS(A(0)),r,sizeof r);winpath(r,b,sizeof b);u32 k=putstr(A(2),A(1),b);if(A(3)&&k<A(1)){char*s=strrchr(b,'\\');P32(A(3),A(2)+(u32)(s-b)+1);}return k;}
// Module handles: the base address for translated modules, 0x7200+n for the ones this program provides itself.
static const char*const own[]={"KERNEL32","USER32","GDI32","ADVAPI32","DDRAW","DPLAYX","WINMM","OLEAUT32","VERSION","IMM32","SHFOLDER","DSETUP"};
#define NOWN (sizeof own/sizeof*own)
u32 mod_load(CPU*c,const char*n);static _Thread_local CPU*tlc;
static u32 modh(const char*n,bool load){char b[64];const char*s=n;for(const char*p=n;*p;p++)if(*p=='\\'||*p=='/')s=p+1;snprintf(b,sizeof b,"%s",s);char*d=strrchr(b,'.');if(d)*d=0;
    bool sys=SDL_strcasestr(n,"system32")!=0;GuestModule*m=sys?0:mod_named(b);if(m&&m->at)return m->at;if(m&&load&&strcmp(m->name,"totala")){u32 h=mod_load(tlc,m->name);if(h)return h;}for(u32 i=0;i<NOWN;i++)if(!SDL_strcasecmp(own[i],b)&&(load||i!=NOWN-1))return 0x7200+i;return 0;}
static bool modname(u32 h,char*o,size_t n){if(!h)h=0x400000;GuestModule*m=mod_at(h);if(m){snprintf(o,n,"C:\\TOTALA\\%s%s",m->base==0x400000?"TotalA":m->name,m->base==0x400000?".exe":".dll");return true;}
    if(h-0x7200<NOWN){snprintf(o,n,"C:\\WINDOWS\\SYSTEM32\\%s.dll",own[h-0x7200]);return true;}return false;}
K(GetModuleFileNameA,3){char b[200];if(!modname(A(0),b,sizeof b))ERR(6,0);return putstr(A(1),A(2),b);}
K(K32GetModuleFileNameExA,4){char b[200];if(!modname(A(1),b,sizeof b))ERR(6,0);return putstr(A(2),A(3),b);}
K(K32EnumProcessModules,4){GuestModule*m[8];int n=mod_list(m,8);for(int i=0;i<n&&(u32)i<A(2)/4;i++)P32(A(1)+4*(u32)i,m[i]->at);P32(A(3),4*(u32)n);return 1;}
K(GetDriveTypeA,1){u32 p=A(0);char d=p?(char)toupper(R8(g_mem,p)):'C';return d=='C'||d=='\\'?3:1;}
K(GetVolumeInformationA,8){if(A(0)&&toupper(R8(g_mem,A(0)))!='C')ERR(21,0);if(A(1)&&A(2))putstr(A(1),A(2),"GAME");if(A(3))P32(A(3),0x12345678);if(A(4))P32(A(4),255);if(A(5))P32(A(5),3);if(A(6)&&A(7))putstr(A(6),A(7),"FAT32");return 1;}
static bool wild(const char*p,const char*s){for(;*p;p++,s++){if(*p=='*'){while(*p=='*')p++;if(!*p)return true;for(;*s;s++)if(wild(p,s))return true;return false;}if(!*s)return false;if(*p!='?'&&tolower((u8)*p)!=tolower((u8)*s))return false;}return !*s;}
static u64 ft(time_t t){return ((u64)t+11644473600ull)*10000000ull;}
static bool findnext(Obj*o,u32 fd){while(o->pos<o->nn){char*nm=o->names[o->pos++],p[1800];char w[1200];snprintf(w,sizeof w,"\\%s\\%s",o->dir,nm);
    struct stat st;if(!host_path(w,p,sizeof p,false)||stat(p,&st))continue;memset(G(fd),0,318);P32(fd,S_ISDIR(st.st_mode)?0x10:0x20);u64 t=ft(st.st_mtime);W64(g_mem,fd+4,t);W64(g_mem,fd+12,t);W64(g_mem,fd+20,t);P32(fd+28,(u32)((u64)st.st_size>>32));P32(fd+32,(u32)st.st_size);snprintf(GS(fd+44),260,"%s",nm);return true;}return false;}
static int cmpn(const void*a,const void*b){return SDL_strcasecmp(*(char*const*)a,*(char*const*)b);}
// The game walks its whole folder at startup, so this project's own source/build tree (thousands of files) is hidden from it.
static bool own_tools(const char*nm){char p[1200];if(SDL_strcasecmp(nm,"native"))return false;snprintf(p,sizeof p,"%s/%s/recomp/recomp.py",g_gamedir,nm);return exists(p);}
K(FindFirstFileA,2){char r[1100],p[1800];norm(GS(A(0)),r,sizeof r);char*s=strrchr(r,'/');const char*pat=s?s+1:r;char pt[300];snprintf(pt,sizeof pt,"%s",pat);if(!strcmp(pt,"*.*"))strcpy(pt,"*");if(s)*s=0;else r[0]=0;
    u32 h=hnew(H_FIND);Obj*o=objs[h/4];snprintf(o->dir,sizeof o->dir,"%s",r);const char*roots[2]={g_userdir,g_gamedir};
    for(int k=0;k<2;k++){if(!locate(roots[k],r,p,sizeof p))continue;DIR*d=opendir(p);if(!d)continue;struct dirent*e;while((e=readdir(d))){if(e->d_name[0]=='.'||!wild(pt,e->d_name)||(!*r&&own_tools(e->d_name)))continue;bool dup=false;for(int i=0;i<o->nn&&!dup;i++)dup=!SDL_strcasecmp(o->names[i],e->d_name);if(dup)continue;
        o->names=realloc(o->names,sizeof(char*)*(size_t)(o->nn+1));o->names[o->nn++]=strdup(e->d_name);}closedir(d);}
    if(o->nn)qsort(o->names,(size_t)o->nn,sizeof(char*),cmpn);
    if(!findnext(o,A(1))){objs[h/4]=0;free(o);ERR(2,~0u);}return h;}
K(FindNextFileA,2){Obj*o=hget(A(0),H_FIND);if(!o)ERR(6,0);if(!findnext(o,A(1)))ERR(18,0);return 1;}
K(FindClose,1){return h_CloseHandle(c);}
K(GetPrivateProfileStringA,6){static char lastini[300];if(g_verbose&&strcmp(lastini,GS(A(5)))){snprintf(lastini,300,"%s",GS(A(5)));LOG("settings file %s",lastini);} // section,key,def,buf,n,file
    u32 sec=A(0),key=A(1),buf=A(3),n=A(4);char p[1100],l[1024];const char*res=A(2)?GS(A(2)):"";static char val[1024];FILE*f=host_path(GS(A(5)),p,sizeof p,false)?fopen(p,"r"):0;
    if(f&&sec&&key){bool in=false;while(fgets(l,sizeof l,f)){char*s=l+strspn(l," \t");s[strcspn(s,"\r\n")]=0;if(*s=='['){char*e=strchr(s,']');if(e)*e=0;in=!SDL_strcasecmp(s+1,GS(sec));}
        else if(in&&*s!=';'){char*e=strchr(s,'=');if(!e)continue;*e++=0;size_t k=strlen(s);while(k&&isspace((u8)s[k-1]))s[--k]=0;if(!SDL_strcasecmp(s,GS(key))){e+=strspn(e," \t");k=strlen(e);while(k&&isspace((u8)e[k-1]))e[--k]=0;snprintf(val,sizeof val,"%s",e);res=val;break;}}}}
    if(f)fclose(f);if(!n)return 0;snprintf(GS(buf),n,"%s",res);return (u32)strlen(GS(buf));}
K(GetPrivateProfileIntA,4){u32 s=c->esp;u32 b=galloc(64),a0=A(0),a1=A(1),d=A(2),f=A(3),z=galloc(4);c->esp-=64;P32(c->esp+4,a0);P32(c->esp+8,a1);P32(c->esp+12,z);P32(c->esp+16,b);P32(c->esp+20,64);P32(c->esp+24,f);u32 k=h_GetPrivateProfileStringA(c);c->esp=s;u32 r=k?(u32)strtol(GS(b),0,0):d;gfree(b);gfree(z);return r;}
K(CreateFileMappingA,6){char*nm=A(5)&&*GS(A(5))?GS(A(5)):0;if(nm)for(u32 i=1;i<4096;i++)if(objs[i]&&objs[i]->type==H_MAP&&objs[i]->name&&!strcmp(objs[i]->name,nm)){objs[i]->refs++;lasterr=183;return i*4;}
    Obj*o=hget(A(0),H_FILE);u32 h=hnew(H_MAP);Obj*m=objs[h/4];m->size=A(4);if(o){u32 n=flen(o);if(!m->size||m->size<n)m->size=m->size?m->size:n;m->view=gvalloc(m->size+1);if(!m->view){CloseHandle:objs[h/4]=0;free(m);ERR(8,0);}mem_commit(m->view,m->size+1);long p=ftell(o->f);fseek(o->f,0,SEEK_SET);if(fread(G(m->view),1,m->size,o->f)==0&&n)goto CloseHandle;fseek(o->f,p,SEEK_SET);}
    else{m->view=gvalloc(m->size);mem_commit(m->view,m->size);if(nm)lobby_shm(nm,m->view,m->size);}if(nm)m->name=strdup(nm);lasterr=0;return h;}
K(MapViewOfFile,5){Obj*m=hget(A(0),H_MAP);return m?m->view+A(3):0;}
K(UnmapViewOfFile,1){return 1;}

// ---- synchronisation
K(CreateEventA,4){char*nm=A(3)&&*GS(A(3))?GS(A(3)):0;if(nm)for(u32 i=1;i<4096;i++)if(objs[i]&&objs[i]->name&&!strcmp(objs[i]->name,nm)){objs[i]->refs++;lasterr=183;return i*4;}u32 h=hnew(H_EVENT);objs[h/4]->manual=(int)A(1);objs[h/4]->set=A(2)!=0;if(nm)objs[h/4]->name=strdup(nm);lasterr=0;return h;}
K(SetEvent,1){event_set(A(0));return 1;}
K(ResetEvent,1){Obj*o=hget(A(0),H_EVENT);if(o)o->set=0;return 1;}
K(CreateSemaphoreA,4){u32 h=hnew(H_SEM);objs[h/4]->set=A(1);objs[h/4]->max=A(2);if(A(3)&&*GS(A(3)))objs[h/4]->name=strdup(GS(A(3)));lasterr=0;return h;}
K(OpenSemaphoreA,3){for(u32 i=1;i<4096;i++)if(objs[i]&&objs[i]->type==H_SEM&&objs[i]->name&&!strcmp(objs[i]->name,GS(A(2)))){objs[i]->refs++;return i*4;}ERR(2,0);}
// takes the object if it is available; a mutex can be taken again by its owner
static bool take(CPU*c,Obj*o){switch(o->type){case H_EVENT:if(!o->set)return false;if(!o->manual)o->set=0;return true;case H_SEM:if(!o->set)return false;o->set--;return true;case H_THREAD:return o->set;
    case H_MUTEX:if(o->code&&o->code!=c->tid)return false;o->code=c->tid;o->max++;return true;}return true;}
static u32 waitn(CPU*c,u32 n,const u32*h,bool all,u32 ms,bool(*msg)(void)){Obj*o[64];if(n>64)ERR(87,~0u);for(u32 i=0;i<n;i++)if(!(o[i]=hget(h[i],0)))ERR(6,~0u);u32 t0=now_ms();
    for(;;){if(all){u32 k=0;for(;k<n;k++){Obj*q=o[k];if(q->type==H_MUTEX?q->code&&q->code!=c->tid:(q->type==H_EVENT||q->type==H_SEM||q->type==H_THREAD)&&!q->set)break;}if(k==n){for(k=0;k<n;k++)take(c,o[k]);return 0;}}
        else for(u32 i=0;i<n;i++)if(take(c,o[i]))return i;
        if(msg&&msg())return n;u32 e=now_ms()-t0;if(ms!=~0u&&e>=ms){gil_yield();return 258;}u32 w=ms==~0u?100:ms-e,m=msg?5:100;ev_wait(w>m?m:w);}}
K(WaitForSingleObject,2){u32 h=A(0);return waitn(c,1,&h,false,A(1),0);}
K(WaitForMultipleObjects,4){u32 h[64],n=A(0);if(n>64)ERR(87,~0u);memcpy(h,G(A(1)),4*n);return waitn(c,n,h,A(2)!=0,A(3),0);}
bool win_queued(void);static CPU*pumpc;static bool queued(void){win_pump(pumpc);return win_queued();}
HLE("USER32",MsgWaitForMultipleObjects,5){u32 h[64],n=A(0);if(n>63)ERR(87,~0u);memcpy(h,G(A(1)),4*n);pumpc=c;return waitn(c,n,h,A(2)!=0,A(3),queued);}
K(CreateMutexA,3){char*nm=A(2)&&*GS(A(2))?GS(A(2)):0;if(nm)for(u32 i=1;i<4096;i++)if(objs[i]&&objs[i]->type==H_MUTEX&&objs[i]->name&&!strcmp(objs[i]->name,nm)){objs[i]->refs++;lasterr=183;return i*4;}
    u32 h=hnew(H_MUTEX);Obj*o=objs[h/4];if(A(1)){o->code=c->tid;o->max=1;}if(nm)o->name=strdup(nm);lasterr=0;return h;}
K(ReleaseMutex,1){Obj*o=hget(A(0),H_MUTEX);if(!o||o->code!=c->tid)ERR(288,0);if(!--o->max){o->code=0;ev_notify();}return 1;}
K(ReleaseSemaphore,3){Obj*o=hget(A(0),H_SEM);if(!o)ERR(6,0);if(o->set+A(1)>o->max)ERR(298,0);if(A(2))P32(A(2),o->set);o->set+=A(1);ev_notify();return 1;}
K(GetExitCodeThread,2){Obj*o=hget(A(0),H_THREAD);if(!o)ERR(6,0);P32(A(1),o->set?o->code:259);return 1;}
typedef struct{u32 owner,depth;}CS; // kept inside the guest CRITICAL_SECTION
K(InitializeCriticalSection,1){memset(G(A(0)),0,24);return 0;}
K(DeleteCriticalSection,1){return 0;}
K(EnterCriticalSection,1){u32 p=A(0);while(L32(p+12)&&L32(p+12)!=c->tid)ev_wait(20);if(!L32(p+12))c->ncs++;P32(p+12,c->tid);P32(p+8,L32(p+8)+1);return 0;}
K(LeaveCriticalSection,1){u32 p=A(0),n=L32(p+8);if(n)n--;P32(p+8,n);if(!n){if(L32(p+12)==c->tid&&c->ncs)c->ncs--;P32(p+12,0);ev_notify();}return 0;}
K(InterlockedIncrement,1){u32 v=L32(A(0))+1;P32(A(0),v);return v;}
K(InterlockedDecrement,1){u32 v=L32(A(0))-1;P32(A(0),v);return v;}
K(InterlockedExchange,2){u32 v=L32(A(0));P32(A(0),A(1));return v;}
K(Sleep,1){u32 ms=A(0);if(on_main())win_flush();gil_unlock();SDL_Delay(ms);gil_lock();return 0;}
bool thread_start(CPU*c,u32 fn,u32 arg,void(*done)(void*,u32),void*ud);
void thread_exit(u32 code);
static void tdone(void*u,u32 r){Obj*o=u;o->set=1;o->code=r;o->cpu=0;if(o->closed)free(o);}
K(CreateThread,6){u32 h=hnew(H_THREAD);Obj*o=objs[h/4];o->cpu=cpu_new(A(1));if(!o->cpu){objs[h/4]=0;free(o);ERR(8,0);}o->cpu->thread=o;o->fn=A(2);o->arg=A(3);o->susp=(A(4)&4)!=0;if(A(5))P32(A(5),o->cpu->tid);VLOG("thread %u at %x%s",o->cpu->tid,o->fn,o->susp?" (suspended)":"");if(!o->susp)thread_start(o->cpu,o->fn,o->arg,tdone,o);return h;}
K(ResumeThread,1){Obj*o=hget(A(0),H_THREAD);if(!o)ERR(6,~0u);if(o->susp){o->susp=false;thread_start(o->cpu,o->fn,o->arg,tdone,o);return 1;}return 0;}
K(ExitThread,1){if(!c->thread)rt_fatal(c,"ExitThread on the main thread");thread_exit(A(0));return 0;}
K(GetCurrentThread,0){return 0xfffffffeu;}
K(GetCurrentThreadId,0){return c->tid;}
K(SetThreadPriority,2){return 1;}
K(GetThreadPriority,1){return 0;}
K(GetCurrentProcess,0){return 0xffffffffu;}
K(SetPriorityClass,2){return 1;}
K(GetPriorityClass,1){return 0x20;}
K(TlsAlloc,0){static u32 n;return n<64?n++:~0u;}
K(TlsFree,1){return 1;}
K(TlsGetValue,1){lasterr=0;return A(0)<64?L32(c->fsbase+0xe10+4*A(0)):0;}
K(TlsSetValue,2){if(A(0)<64)P32(c->fsbase+0xe10+4*A(0),A(1));return 1;}
K(GetLastError,0){return lasterr;}
K(SetLastError,1){lasterr=A(0);return 0;}
void rt_exit(u32 code){extern void reg_save(void),rt_atexit(void);reg_save();rt_atexit();fflush(0);SDL_Quit();
#ifdef _WIN32
    exit((int)code);
#else
    _exit((int)code);
#endif
}
K(ExitProcess,1){LOG("game exited with code %u",A(0));rt_exit(A(0));return 0;}
K(TerminateProcess,2){LOG("game terminated itself, code %u",A(1));rt_exit(A(1));return 0;}
K(FatalAppExitA,2){rt_fatal(c,"FatalAppExit: %s",GS(A(1)));}
K(DebugBreak,0){rt_fatal(c,"DebugBreak");}
K(RaiseException,4){if(A(0)==0x406D1388)return 0;guest_raise(c,A(0),A(1),A(2),A(3));return 0;}
K(UnhandledExceptionFilter,1){return 0;}
K(SetUnhandledExceptionFilter,1){return 0;}
K(RtlUnwind,4){u32 r=A(3);guest_unwind(c,A(0),A(2));return r;}
K(SetConsoleCtrlHandler,2){return 1;}
K(OutputDebugStringA,1){LOG("[game] %s",GS(A(0)));return 0;}

// ---- memory
K(HeapCreate,3){return 0x7000;}
K(HeapDestroy,1){return 1;}
K(HeapAlloc,3){return galloc(A(2));}
K(HeapFree,3){gfree(A(2));return 1;}
K(HeapSize,3){return gsize(A(2));}
static u32 grealloc(u32 p,u32 n){if(!p)return galloc(n);u32 o=gsize(p),q=galloc(n);if(!q)return 0;memcpy(G(q),G(p),o<n?o:n);gfree(p);return q;}
K(HeapReAlloc,4){if(A(1)&0x10){u32 o=gsize(A(2));if(A(3)<=o){return A(2);}return 0;}return grealloc(A(2),A(3));}
K(GlobalAlloc,2){return galloc(A(1));}
K(GlobalFree,1){gfree(A(0));return 0;}
K(GlobalLock,1){return A(0);}
K(GlobalUnlock,1){return 1;}
K(GlobalHandle,1){return A(0);}
K(GlobalSize,1){return gsize(A(0));}
// real memory, capped at 2 GB - 1 as Windows does for old 32-bit programs (the game treats it as signed)
K(GlobalMemoryStatus,1){u32 p=A(0);int mb=SDL_GetSystemRAM();u32 t=mb<=0||mb>=2048?0x7fffffffu:(u32)mb<<20;u32 v[8]={32,20,t,t/4*3,0x7fffffff,0x7fffffff,0x7ffe0000,0x60000000};memcpy(G(p),v,32);return 0;}
static struct{u32 a,n;bool used;}vr[4096];static int nvr;
K(VirtualAlloc,4){u32 a=A(0),n=A(1),t=A(2);if(!a){n=(n+0xffff)&~0xffffu;int i;for(i=0;i<nvr&&(vr[i].used||vr[i].n<n||vr[i].n>n*2);i++);if(i<nvr){vr[i].used=true;a=vr[i].a;if(mem_ok(a,n))memset(G(a),0,n);}else{a=gvalloc(n);if(!a||nvr==4096)ERR(8,0);vr[nvr].a=a;vr[nvr].n=n;vr[nvr++].used=true;}}if(t&0x1000)mem_commit(a,n);return a;}
K(VirtualFree,3){if(A(2)&0x8000)for(int i=0;i<nvr;i++)if(vr[i].a==A(0))vr[i].used=false;return 1;}
K(VirtualProtect,4){code_rescan();if(A(3))P32(A(3),4);return 1;}
K(VirtualQuery,3){u32 a=A(0)&~0xfffu,p=A(1);bool k=mem_ok(a,1);u32 v[7]={a,a&~0xffffu,4,0x10000-(a&0xffff),k?0x1000:0x10000,k?4:1,k?0x20000:0};memcpy(G(p),v,28);return 28;}
K(IsBadReadPtr,2){return A(1)&&!mem_ok(A(0),A(1));}
K(IsBadWritePtr,2){return A(1)&&!mem_ok(A(0),A(1));}
K(IsBadCodePtr,1){return !mem_ok(A(0),1);}
K(lstrlenA,1){return A(0)?(u32)strlen(GS(A(0))):0;}
K(lstrcpyA,2){memmove(G(A(0)),G(A(1)),strlen(GS(A(1)))+1);return A(0);}
K(lstrcpynA,3){u32 n=A(2);if(n){u32 l=(u32)strlen(GS(A(1)));if(l>n-1)l=n-1;memmove(G(A(0)),G(A(1)),l);W8(g_mem,A(0)+l,0);}return A(0);}

// ---- time
K(GetTickCount,0){gil_yield();return now_ms()+1000000;}
K(QueryPerformanceCounter,1){gil_yield();W64(g_mem,A(0),(u64)((double)SDL_GetPerformanceCounter()*1e6/(double)SDL_GetPerformanceFrequency()));return 1;}
K(QueryPerformanceFrequency,1){W64(g_mem,A(0),1000000);return 1;}
static void puttm(u32 p,const struct tm*t,u32 ms){u16 v[8]={(u16)(t->tm_year+1900),(u16)(t->tm_mon+1),(u16)t->tm_wday,(u16)t->tm_mday,(u16)t->tm_hour,(u16)t->tm_min,(u16)t->tm_sec,(u16)ms};memcpy(G(p),v,16);}
K(GetLocalTime,1){time_t t=time(0);puttm(A(0),localtime(&t),0);return 0;}
K(GetSystemTime,1){time_t t=time(0);puttm(A(0),gmtime(&t),0);return 0;}
static s64 days(s64 y,s64 m,s64 d){y-=m<=2;s64 e=(y>=0?y:y-399)/400,yo=y-e*400,doy=(153*(m+(m>2?-3:9))+2)/5+d-1;return e*146097+yo*365+yo/4-yo/100+doy-719468;}
K(SystemTimeToFileTime,2){u16 v[8];memcpy(v,G(A(0)),16);W64(g_mem,A(1),ft((time_t)(days(v[0],v[1],v[3])*86400+v[4]*3600+v[5]*60+v[6])));return 1;}
static time_t unft(u64 f){return (time_t)(f/10000000ull)-(time_t)11644473600ll;}
K(FileTimeToSystemTime,2){time_t t=unft(R64(g_mem,A(0)));puttm(A(1),gmtime(&t),0);return 1;}
K(FileTimeToLocalFileTime,2){time_t t=unft(R64(g_mem,A(0)));struct tm l=*localtime(&t);W64(g_mem,A(1),ft((time_t)(days(l.tm_year+1900,l.tm_mon+1,l.tm_mday)*86400+l.tm_hour*3600+l.tm_min*60+l.tm_sec)));return 1;}
K(FileTimeToDosDateTime,3){time_t t=unft(R64(g_mem,A(0)));struct tm*m=gmtime(&t);W16(g_mem,A(1),(u16)(((m->tm_year-80)<<9)|((m->tm_mon+1)<<5)|m->tm_mday));W16(g_mem,A(2),(u16)((m->tm_hour<<11)|(m->tm_min<<5)|(m->tm_sec/2)));return 1;}
K(GetFileTime,4){Obj*o=hget(A(0),H_FILE);struct stat st;if(!o||stat(o->path,&st))ERR(6,0);for(int i=1;i<4;i++)if(A(i))W64(g_mem,A(i),ft(st.st_mtime));return 1;}
K(GetTimeZoneInformation,1){memset(G(A(0)),0,172);time_t t=time(0);struct tm g=*gmtime(&t);g.tm_isdst=0;P32(A(0),(u32)((mktime(&g)-t)/60));return 0;}

// ---- process, locale
K(GetVersion,0){return 0x05650004;}
K(GetVersionExA,1){u32 p=A(0);P32(p+4,4);P32(p+8,0);P32(p+12,1381);P32(p+16,2);strcpy(GS(p+20),"Service Pack 6");return 1;}
K(GetCommandLineA,0){static u32 p;if(!p)p=gstr(g_cmdline);return p;}
K(GetStartupInfoA,1){memset(G(A(0)),0,68);P32(A(0),68);return 0;}
K(GetStdHandle,1){static u32 h;if(!h)h=hnew(H_STD);return h;}
K(SetStdHandle,2){return 1;}
K(SetHandleCount,1){return A(0);}
K(GetEnvironmentStrings,0){static u32 p;if(!p){p=galloc(32);memcpy(G(p),"PATH=C:\\\0TEMP=C:\\TOTALA\0",26);}return p;}
K(GetEnvironmentStringsW,0){return 0;}
K(FreeEnvironmentStringsA,1){return 1;}
K(FreeEnvironmentStringsW,1){return 1;}
K(SetEnvironmentVariableA,2){return 1;}
K(GetSystemInfo,1){u32 v[9]={0,4096,0x10000,0x7ffeffff,1,1,586,0x10000,0x205};memcpy(G(A(0)),v,36);return 0;}
K(GetModuleHandleA,1){if(!A(0))return 0x400000;u32 h=modh(GS(A(0)),false);if(!h)ERR(126,0);return h;}
K(LoadLibraryA,1){tlc=c;const char*n=GS(A(0));u32 h=modh(n,true);if(h)return h;LOG("LoadLibrary %s: not provided",n);ERR(126,0);}
HLE("DSETUP",DirectXSetupGetVersion,2){if(A(0))P32(A(0),0x40007);if(A(1))P32(A(1),0x2cc);return 1;}
K(FreeLibrary,1){return 1;}
K(GetProcAddress,2){u32 h=A(0),f=0;char o[16];bool nm=A(1)>0xffff;const char*n=nm?GS(A(1)):(snprintf(o,sizeof o,"#%u",A(1)),o);
    if(mod_at(h))f=mod_proc(mod_at(h)->at,nm?n:0,A(1));else if(h-0x7200<NOWN)f=hle_addr(own[h-0x7200],n);if(f)return f;VLOG("GetProcAddress %s: none",n);ERR(127,0);}
K(DeviceIoControl,8){return 0;}
K(GetACP,0){return 1252;}
K(GetOEMCP,0){return 437;}
K(GetCPInfo,2){memset(G(A(1)),0,18);P32(A(1),1);W8(g_mem,A(1)+4,'?');return 1;}
K(IsValidCodePage,1){return A(0)==1252||A(0)==437;}
K(IsValidLocale,2){return A(0)==0x409;}
K(GetUserDefaultLCID,0){return 0x409;}
K(EnumSystemLocalesA,2){return 1;}
K(GetLocaleInfoA,4){u32 t=A(1)&0xffff;const char*s="";static const char*const mon[]={"January","February","March","April","May","June","July","August","September","October","November","December"},*const day[]={"Monday","Tuesday","Wednesday","Thursday","Friday","Saturday","Sunday"};char b[16];
    switch(t){case 0xe:s=".";break;case 0xf:s=",";break;case 0xc:s=",";break;case 0x10:s="3;0";break;case 0x11:s="2";break;case 0x14:s="$";break;case 0x19:s="2";break;case 0x1b:case 0x1c:case 0x21:case 0x22:case 0x23:case 0x24:case 0x25:s="0";break;case 0x1d:s="/";break;case 0x1e:s=":";break;case 0x1f:s="M/d/yyyy";break;case 0x20:s="dddd, MMMM d, yyyy";break;case 0x28:s="AM";break;case 0x29:s="PM";break;case 0x1003:s="h:mm:ss tt";break;case 0x1004:s="1252";break;case 0x1009:s="1";break;}
    if(t>=0x2a&&t<=0x30)s=day[t-0x2a];else if(t>=0x31&&t<=0x37){snprintf(b,4,"%s",day[t-0x31]);s=b;}else if(t>=0x38&&t<=0x43)s=mon[t-0x38];else if(t>=0x44&&t<=0x4f){snprintf(b,4,"%s",mon[t-0x44]);s=b;}
    u32 l=(u32)strlen(s)+1;if(A(3)){if(l>A(3))ERR(122,0);memcpy(G(A(2)),s,l);}return l;}
K(GetLocaleInfoW,4){if(A(3)){W16(g_mem,A(2),0);return 1;}return 1;}
K(MultiByteToWideChar,6){u32 s=A(2),d=A(4),m=A(5);u32 n=A(3)==~0u?(u32)strlen(GS(s))+1:A(3);if(!m)return n;if(n>m)n=m;for(u32 i=0;i<n;i++)W16(g_mem,d+2*i,R8(g_mem,s+i));return n;}
K(WideCharToMultiByte,8){u32 s=A(2),d=A(4),m=A(5),n=A(3);if(n==~0u)for(n=0;R16(g_mem,s+2*n++););if(!m)return n;if(n>m)n=m;for(u32 i=0;i<n;i++){u16 w=R16(g_mem,s+2*i);W8(g_mem,d+i,w<256?(u8)w:'?');}return n;}
static u32 ctype1(u32 ch){return ch>255?0:(u32)((isupper((int)ch)?1:0)|(islower((int)ch)?2:0)|(isdigit((int)ch)?4:0)|(isspace((int)ch)?8:0)|(ispunct((int)ch)?16:0)|(iscntrl((int)ch)?32:0)|(ch==' '||ch==9?64:0)|(isxdigit((int)ch)?128:0)|(isalpha((int)ch)?256:0));}
K(GetStringTypeA,5){u32 n=A(3);if(n==~0u)n=(u32)strlen(GS(A(2)))+1;for(u32 i=0;i<n;i++)W16(g_mem,A(4)+2*i,A(1)==1?(u16)ctype1(R8(g_mem,A(2)+i)):0);return 1;}
K(GetStringTypeW,4){u32 n=A(2);if(n==~0u)for(n=0;R16(g_mem,A(1)+2*n++););for(u32 i=0;i<n;i++)W16(g_mem,A(3)+2*i,A(0)==1?(u16)ctype1(R16(g_mem,A(1)+2*i)):0);return 1;}
static u32 lc(u32 f,u32 ch){return ch>127?ch:f&0x100?(u32)tolower((int)ch):f&0x200?(u32)toupper((int)ch):ch;}
K(LCMapStringA,6){u32 n=A(3);if(n==~0u)n=(u32)strlen(GS(A(2)))+1;if(!A(5))return n;if(n>A(5))n=A(5);for(u32 i=0;i<n;i++)W8(g_mem,A(4)+i,(u8)lc(A(1),R8(g_mem,A(2)+i)));return n;}
K(LCMapStringW,6){u32 n=A(3);if(n==~0u)for(n=0;R16(g_mem,A(2)+2*n++););if(!A(5))return n;if(n>A(5))n=A(5);for(u32 i=0;i<n;i++)W16(g_mem,A(4)+2*i,(u16)lc(A(1),R16(g_mem,A(2)+2*i)));return n;}
K(CompareStringA,6){u32 n=A(3)==~0u?(u32)strlen(GS(A(2))):A(3),m=A(5)==~0u?(u32)strlen(GS(A(4))):A(5);for(u32 i=0;i<n&&i<m;i++){int a=R8(g_mem,A(2)+i),b=R8(g_mem,A(4)+i);if(A(1)&1){a=tolower(a);b=tolower(b);}if(a!=b)return a<b?1:3;}return n<m?1:n>m?3:2;}
K(CompareStringW,6){u32 n=A(3),m=A(5);if(n==~0u)for(n=0;R16(g_mem,A(2)+2*n);n++);if(m==~0u)for(m=0;R16(g_mem,A(4)+2*m);m++);for(u32 i=0;i<n&&i<m;i++){u32 a=lc(A(1)&1?0x100:0,R16(g_mem,A(2)+2*i)),b=lc(A(1)&1?0x100:0,R16(g_mem,A(4)+2*i));if(a!=b)return a<b?1:3;}return n<m?1:n>m?3:2;}

// ---- registry: a flat text file in the user folder
#define V(n,a) HLE("ADVAPI32",n,a)
typedef struct{char*key,*val;u32 type,len;u8*data;}Reg;static Reg*regs;static int nreg;static bool regloaded,regdirty;static char*rkeys[1024];static int nrk;
static Reg*rfind(const char*k,const char*v){for(int i=0;i<nreg;i++)if(!SDL_strcasecmp(regs[i].key,k)&&!SDL_strcasecmp(regs[i].val,v))return &regs[i];return 0;}
static void rput(const char*k,const char*v,u32 t,const u8*d,u32 n){Reg*r=rfind(k,v);if(!r){regs=realloc(regs,sizeof(Reg)*(size_t)(nreg+1));r=&regs[nreg++];r->key=strdup(k);r->val=strdup(v);r->data=0;}r->data=realloc(r->data,n+1);memcpy(r->data,d,n);r->data[n]=0;r->len=n;r->type=t;}
static void rload(void){if(regloaded)return;regloaded=true;char p[1100];snprintf(p,sizeof p,"%s/registry.txt",g_userdir);FILE*f=fopen(p,"r");if(!f)return;static char l[70000];static u8 d[34000];while(fgets(l,sizeof l,f)){char*k=strtok(l,"\t"),*v=strtok(0,"\t"),*t=strtok(0,"\t"),*x=strtok(0,"\t\r\n");if(!t)continue;u32 n=0;if(x)for(unsigned b;n<sizeof d&&sscanf(x+2*n,"%2x",&b)==1;)d[n++]=(u8)b;rput(k,*v=='@'?"":v,(u32)atoi(t),d,n);}fclose(f);}
void reg_save(void){if(!regdirty)return;regdirty=false;char p[1100];snprintf(p,sizeof p,"%s/registry.txt",g_userdir);FILE*f=fopen(p,"w");if(!f)return;for(int i=0;i<nreg;i++){fprintf(f,"%s\t%s\t%u\t",regs[i].key,*regs[i].val?regs[i].val:"@",regs[i].type);for(u32 j=0;j<regs[i].len;j++)fprintf(f,"%02x",regs[i].data[j]);fputc('\n',f);}fclose(f);}
static const char*rkey(u32 h){return h==0x80000000u?"HKCR":h==0x80000001u?"HKCU":h==0x80000002u?"HKLM":h>=0x9000&&h<0x9000+(u32)nrk?rkeys[h-0x9000]:"?";}
static u32 ropen(u32 h,u32 sub,u32 out,bool create){rload();char k[600];const char*s=sub?GS(sub):"";snprintf(k,sizeof k,"%s%s%s",rkey(h),*s?"\\":"",s);size_t l=strlen(k);if(l&&k[l-1]=='\\')k[--l]=0;
    bool ex=create;for(int i=0;i<nreg&&!ex;i++)ex=!SDL_strncasecmp(regs[i].key,k,l)&&(!regs[i].key[l]||regs[i].key[l]=='\\');for(int i=0;i<nrk&&!ex;i++)ex=!SDL_strcasecmp(rkeys[i],k);
    VLOG("registry %s %s%s",create?"create":"open",k,ex?"":" (absent)");if(!ex)return 2;for(int i=0;i<nrk;i++)if(!SDL_strcasecmp(rkeys[i],k)){P32(out,0x9000+(u32)i);return 0;}if(nrk==1024)return 8;rkeys[nrk]=strdup(k);P32(out,0x9000+(u32)nrk++);return 0;}
V(RegOpenKeyExA,5){return ropen(A(0),A(1),A(4),false);}
V(RegOpenKeyA,3){return ropen(A(0),A(1),A(2),false);}
V(RegCreateKeyA,3){return ropen(A(0),A(1),A(2),true);}
V(RegCreateKeyExA,9){if(A(8))P32(A(8),2);return ropen(A(0),A(1),A(7),true);}
V(RegCloseKey,1){return 0;}
V(RegFlushKey,1){reg_save();return 0;}
V(RegQueryValueExA,6){rload();const char*v=A(1)?GS(A(1)):"";Reg*r=rfind(rkey(A(0)),v);VLOG("registry get %s\\%s%s",rkey(A(0)),v,r?"":" (absent)");if(!r)return 2;if(A(3))P32(A(3),r->type);u32 pn=A(5);if(A(4)&&pn){if(L32(pn)<r->len){P32(pn,r->len);return 234;}memcpy(G(A(4)),r->data,r->len);}if(pn)P32(pn,r->len);return 0;}
V(RegQueryValueA,4){rload();char k[600];snprintf(k,sizeof k,"%s%s%s",rkey(A(0)),A(1)?"\\":"",A(1)?GS(A(1)):"");Reg*r=rfind(k,"");if(!r)return 2;if(A(2)&&A(3)&&L32(A(3))>=r->len)memcpy(G(A(2)),r->data,r->len);if(A(3))P32(A(3),r->len);return 0;}
V(RegSetValueExA,6){rload();rput(rkey(A(0)),A(1)?GS(A(1)):"",A(3),G(A(4)),A(5));regdirty=true;return 0;}
V(GetUserNameA,2){u32 n=L32(A(1));snprintf(GS(A(0)),n,"Player");P32(A(1),7);return 1;}
HLE("SHELL32",ShellExecuteA,6){LOG("ShellExecute %s: ignored",A(2)?GS(A(2)):"");return 33;}

// ---- the rest is used only by tdraw.dll and tplayx.dll
static u32 hcall(CPU*c,HleFn f,int n,...){u32 s=c->esp,a[12];va_list v;va_start(v,n);for(int i=0;i<n;i++)a[i]=va_arg(v,u32);va_end(v);c->esp-=4*(u32)n+4;for(int i=0;i<n;i++)P32(c->esp+4+4*(u32)i,a[i]);u32 r=f(c);c->esp=s;return r;}
static u32 narrow(u32 w){if(!w)return 0;u32 n=0;while(R16(g_mem,w+2*n))n++;u32 p=galloc(n+1);for(u32 i=0;i<=n;i++){u16 x=R16(g_mem,w+2*i);W8(g_mem,p+i,x<256?(u8)x:'?');}return p;}
static u32 wputs_(u32 b,u32 n,const char*s){u32 l=(u32)strlen(s);if(l+1>n)return l+1;for(u32 i=0;i<=l;i++)W16(g_mem,b+2*i,(u8)s[i]);return l;}
K(CreateFileW,7){u32 p=narrow(A(0)),r=hcall(c,h_CreateFileA,7,p,A(1),A(2),A(3),A(4),A(5),A(6));gfree(p);return r;}
K(SetFilePointerEx,5){Obj*o=hget(A(0),H_FILE);if(!o)ERR(6,0);s64 d=(s64)(((u64)A(2)<<32)|A(1));if(fseek(o->f,(long)d,A(4)==0?SEEK_SET:A(4)==1?SEEK_CUR:SEEK_END))ERR(131,0);if(A(3))W64(g_mem,A(3),(u64)ftell(o->f));return 1;}
K(GetFileSizeEx,2){Obj*o=hget(A(0),H_FILE);if(!o)ERR(6,0);W64(g_mem,A(1),flen(o));return 1;}
K(GetFileAttributesA,1){char p[1100];struct stat st;if(!host_path(GS(A(0)),p,sizeof p,false)||stat(p,&st))ERR(2,~0u);return S_ISDIR(st.st_mode)?0x10:0x20;}
K(CopyFileA,3){char p[1100],q[1100];if(!host_path(GS(A(0)),p,sizeof p,false))ERR(2,0);bool in=host_path(GS(A(1)),q,sizeof q,true);char t[1100];if(A(2)&&(in||host_path(GS(A(1)),t,sizeof t,false)))ERR(80,0);if(strcmp(p,q))copyfile(p,q);return 1;}
K(GetTempPathA,2){return putstr(A(1),A(0),"C:\\TOTALA\\");}
K(GetTempFileNameA,4){static u32 k;u32 u=A(2)?A(2):((now_ms()+ ++k)&0xffff)|1;const char*d=GS(A(0));size_t l=strlen(d);char b[260];snprintf(b,sizeof b,"%s%s%.3s%X.TMP",d,l&&d[l-1]=='\\'?"":"\\",GS(A(1)),u&0xffff);strcpy(GS(A(3)),b);if(!A(2)){char p[1100];host_path(b,p,sizeof p,true);FILE*f=fopen(p,"wb");if(f)fclose(f);}return u&0xffff;}
K(GetVolumePathNameA,3){return A(2)>3?putstr(A(1),A(2),"C:\\")!=0:0;}
K(GetSystemDirectoryA,2){return putstr(A(0),A(1),"C:\\WINDOWS\\SYSTEM32");}
HLE("SHFOLDER",SHGetFolderPathA,5){strcpy(GS(A(4)),"C:\\TOTALA");return 0;}
K(GetDiskFreeSpaceA,5){if(A(1))P32(A(1),8);if(A(2))P32(A(2),512);if(A(3))P32(A(3),0x40000);if(A(4))P32(A(4),0x80000);return 1;}
K(FindFirstFileExW,6){ERR(2,~0u);} K(FindNextFileW,2){ERR(18,0);}
K(GetPrivateProfileSectionA,4){u32 b=A(1),n=A(2),k=0;char p[1100],l[1024];FILE*f=host_path(GS(A(3)),p,sizeof p,false)?fopen(p,"r"):0;bool in=false;while(f&&fgets(l,sizeof l,f)){char*s=l+strspn(l," \t");s[strcspn(s,"\r\n")]=0;if(*s=='['){char*e=strchr(s,']');if(e)*e=0;in=!SDL_strcasecmp(s+1,GS(A(0)));}
        else if(in&&*s&&*s!=';'){u32 m=(u32)strlen(s);if(k+m+2>n)break;memcpy(G(b+k),s,m+1);k+=m+1;}}if(f)fclose(f);if(n>k)W8(g_mem,b+k,0);if(!k&&n>1)W8(g_mem,b+1,0);return k;}
K(WritePrivateProfileStringA,4){if(!A(0))return 1;const char*sec=GS(A(0)),*key=A(1)?GS(A(1)):0,*val=A(2)?GS(A(2)):0;char p[1100],q[1100],l[2048];bool have=host_path(GS(A(3)),p,sizeof p,false);char*o=0;size_t on=0,oc=0;bool in=false,done=false;
#define OUTL(...) do{char t_[2200];int m_=snprintf(t_,sizeof t_,__VA_ARGS__);if(m_>=(int)sizeof t_)m_=(int)sizeof t_-1;if(on+(size_t)m_+1>oc){oc=oc*2+4096;o=realloc(o,oc);}memcpy(o+on,t_,(size_t)m_);on+=(size_t)m_;}while(0)
    FILE*f=have?fopen(p,"r"):0;while(f&&fgets(l,sizeof l,f)){l[strcspn(l,"\r\n")]=0;char*s=l+strspn(l," \t");
        if(*s=='['){if(in&&!done&&key&&val){OUTL("%s=%s\r\n",key,val);}if(in)done=true;char t[256];snprintf(t,sizeof t,"%s",s+1);t[strcspn(t,"]")]=0;in=!done&&!SDL_strcasecmp(t,sec);if(in&&!key)continue;}
        else if(in&&!key)continue;else if(in&&!done&&*s!=';'){size_t k=strcspn(s,"=");if(s[k]){while(k&&isspace((u8)s[k-1]))k--;if(k==strlen(key)&&!SDL_strncasecmp(s,key,k)){done=true;if(val)OUTL("%s=%s\r\n",key,val);continue;}}}
        OUTL("%s\r\n",l);}
    if(f)fclose(f);if(!done&&key&&val){if(!in)OUTL("[%s]\r\n",sec);OUTL("%s=%s\r\n",key,val);}
    host_path(GS(A(3)),q,sizeof q,true);f=fopen(q,"wb");if(!f){free(o);ERR(5,0);}fwrite(o,1,on,f);fclose(f);free(o);return 1;}
K(GetModuleHandleW,1){if(!A(0))return 0x400000;u32 p=narrow(A(0)),h=modh(GS(p),false);gfree(p);if(!h)ERR(126,0);return h;}
static u32 hex_(CPU*c,bool w){u32 h;if(!A(1))h=0x400000;else if(A(0)&4){GuestModule*m=mod_at(A(1));h=m?m->at:0;}else{u32 p=w?narrow(A(1)):A(1);h=modh(GS(p),false);if(w)gfree(p);}P32(A(2),h);if(!h)ERR(126,0);return 1;}
K(GetModuleHandleExA,3){return hex_(c,false);} K(GetModuleHandleExW,3){return hex_(c,true);}
K(LoadLibraryExW,3){tlc=c;u32 p=narrow(A(0)),h=modh(GS(p),true);gfree(p);if(!h)ERR(126,0);return h;}
K(LoadLibraryExA,3){tlc=c;u32 h=modh(GS(A(0)),true);if(!h)ERR(126,0);return h;}
K(GetModuleFileNameW,3){char b[200];if(!modname(A(0),b,sizeof b))ERR(6,0);return wputs_(A(1),A(2),b);}
K(FreeLibraryAndExitThread,2){return hcall(c,h_ExitThread,1,A(1));} K(DisableThreadLibraryCalls,1){GuestModule*m=mod_at(A(0));if(m)m->nothreads=1;return 1;}
K(OpenProcess,3){return 0xffffffffu;} K(GetCurrentProcessId,0){return 0x1234;}
static bool inrange(u32 a,u32 n){return !n||(mem_ok(a,1)&&mem_ok(a+n-1,1));}
K(WriteProcessMemory,5){u32 d=A(1),n=A(3);if(!inrange(d,n)||!inrange(A(2),n))ERR(998,0);memmove(G(d),G(A(2)),n);code_rescan();if(A(4))P32(A(4),n);return 1;}
K(ReadProcessMemory,5){u32 n=A(3);if(!inrange(A(1),n))ERR(998,0);memmove(G(A(2)),G(A(1)),n);if(A(4))P32(A(4),n);return 1;}
K(FlushInstructionCache,3){code_rescan();return 1;} K(VirtualLock,2){return 1;} K(VirtualUnlock,2){return 1;}
K(AddVectoredExceptionHandler,2){return 0x7f00;} K(RemoveVectoredExceptionHandler,1){return 1;}
K(IsDebuggerPresent,0){return 0;} K(IsProcessorFeaturePresent,1){return A(0)==6||A(0)==10;}
K(EncodePointer,1){return A(0);} K(DecodePointer,1){return A(0);}
K(InitializeSListHead,1){W64(g_mem,A(0),0);return 0;} K(InterlockedFlushSList,1){u32 r=L32(A(0));W64(g_mem,A(0),0);return r;}
K(FlsAlloc,1){return h_TlsAlloc(c);} K(FlsFree,1){return 1;} K(FlsGetValue,1){return h_TlsGetValue(c);} K(FlsSetValue,2){return h_TlsSetValue(c);}
K(InitializeCriticalSectionAndSpinCount,2){memset(G(A(0)),0,24);return 1;} K(InitializeCriticalSectionEx,3){memset(G(A(0)),0,24);return 1;}
K(TryAcquireSRWLockExclusive,1){if(L32(A(0)))return 0;P32(A(0),1);return 1;} K(AcquireSRWLockExclusive,1){u32 p=A(0);while(L32(p))ev_wait(20);P32(p,1);return 0;} K(ReleaseSRWLockExclusive,1){P32(A(0),0);ev_notify();return 0;}
K(WakeAllConditionVariable,1){ev_notify();return 0;} K(SleepConditionVariableSRW,4){u32 p=A(1),ms=A(2);P32(p,0);ev_notify();ev_wait(ms>20?20:ms);while(L32(p))ev_wait(20);P32(p,1);return 1;}
K(GetProcessHeap,0){return 0x7000;} K(LocalAlloc,2){return galloc(A(1));} K(LocalFree,1){gfree(A(0));return 0;} K(GlobalReAlloc,3){return grealloc(A(0),A(1));}
K(GetStartupInfoW,1){memset(G(A(0)),0,68);P32(A(0),68);return 0;} K(GetCommandLineW,0){static u32 p;if(!p){p=galloc(2*(u32)strlen(g_cmdline)+2);wputs_(p,1<<16,g_cmdline);}return p;}
K(GetConsoleMode,2){return 0;} K(GetConsoleOutputCP,0){return 437;} K(WriteConsoleW,5){if(A(3))P32(A(3),A(2));return 1;} K(ReadConsoleW,5){return 0;}
K(SetEnvironmentVariableW,2){return 1;} K(EnumSystemLocalesW,2){return 1;} K(EnumCalendarInfoA,4){return 1;} K(GetThreadLocale,0){return 0x409;} K(IsDBCSLeadByte,1){return 0;}
K(GetSystemTimeAsFileTime,1){SDL_Time t=0;SDL_GetCurrentTime(&t);W64(g_mem,A(0),ft(0)+(u64)t/100);return 0;}
K(GetStringTypeExA,5){return h_GetStringTypeA(c);}
K(LCMapStringEx,9){return hcall(c,h_LCMapStringW,6,0x409u,A(1),A(2),A(3),A(4),A(5));}
K(lstrcatA,2){strcat(GS(A(0)),GS(A(1)));return A(0);} K(lstrcmpiA,2){int r=SDL_strcasecmp(GS(A(0)),GS(A(1)));return r<0?~0u:r>0;}
K(FormatMessageA,7){char b[64];snprintf(b,sizeof b,"Error %u",A(2));u32 l=(u32)strlen(b);if(A(0)&0x100){P32(A(4),gstr(b));return l;}return putstr(A(4),A(5),b);}
static u32 fmtdate(char*o,size_t n,const char*f,u32 st,bool tm_){static const char*const D[]={"Sunday","Monday","Tuesday","Wednesday","Thursday","Friday","Saturday"},*const M[]={"January","February","March","April","May","June","July","August","September","October","November","December"};
    u16 v[8];if(st)memcpy(v,G(st),16);else{time_t t=time(0);struct tm*m=localtime(&t);u16 w[8]={(u16)(m->tm_year+1900),(u16)(m->tm_mon+1),(u16)m->tm_wday,(u16)m->tm_mday,(u16)m->tm_hour,(u16)m->tm_min,(u16)m->tm_sec,0};memcpy(v,w,16);}
    size_t k=0;o[0]=0;while(*f&&k+12<n){char ch=*f;int r=1;while(f[r]==ch)r++;char*p=o+k;size_t q=n-k;
        if(ch=='\''){f++;while(*f&&*f!='\''&&k+1<n)o[k++]=*f++;if(*f)f++;o[k]=0;continue;}
        if(!tm_&&ch=='d')r>3?snprintf(p,q,"%s",D[v[2]%7]):r==3?snprintf(p,q,"%.3s",D[v[2]%7]):snprintf(p,q,r==2?"%02u":"%u",v[3]);else if(!tm_&&ch=='M')r>3?snprintf(p,q,"%s",M[(v[1]+11)%12]):r==3?snprintf(p,q,"%.3s",M[(v[1]+11)%12]):snprintf(p,q,r==2?"%02u":"%u",v[1]);
        else if(!tm_&&ch=='y')r>2?snprintf(p,q,"%u",v[0]):snprintf(p,q,"%02u",v[0]%100);else if(tm_&&ch=='H')snprintf(p,q,r>1?"%02u":"%u",v[4]);else if(tm_&&ch=='h')snprintf(p,q,r>1?"%02u":"%u",(v[4]+11)%12+1);else if(tm_&&ch=='m')snprintf(p,q,r>1?"%02u":"%u",v[5]);else if(tm_&&ch=='s')snprintf(p,q,r>1?"%02u":"%u",v[6]);else if(tm_&&ch=='t')snprintf(p,q,v[4]<12?"AM":"PM");
        else{r=1;p[0]=ch;p[1]=0;}f+=r;k=strlen(o);}return (u32)k;}
K(GetDateFormatA,6){char b[256];u32 k=fmtdate(b,sizeof b,A(3)?GS(A(3)):"M/d/yyyy",A(2),false);if(A(5))putstr(A(4),A(5),b);return k+1;}
static u32 fmtw(CPU*c,const char*def,bool t){char b[256];u32 p=narrow(A(3)),k=fmtdate(b,sizeof b,p?GS(p):def,A(2),t);if(p)gfree(p);if(A(5))wputs_(A(4),A(5),b);return k+1;}
K(GetDateFormatW,6){return fmtw(c,"M/d/yyyy",false);} K(GetTimeFormatW,6){return fmtw(c,"h:mm:ss tt",true);}

// ---- resources and version information of translated modules
static u32 resdir(u32 b,u32 d,u32 id){u32 n=(u32)R16(g_mem,d+12)+R16(g_mem,d+14);for(u32 i=0;i<n;i++){u32 e=d+16+8*i,k=L32(e);bool hit=false;if(id==~0u)hit=true;else if(id>0xffff){if(k>>31){u32 s=b+(k&0x7fffffff),l=R16(g_mem,s);const char*q=GS(id);hit=strlen(q)==l;for(u32 j=0;j<l&&hit;j++)hit=toupper((u8)q[j])==toupper(R16(g_mem,s+2+2*j));}}else hit=k==id;if(hit)return L32(e+4);}return 0;}
static u32 resfind(u32 h,u32 name,u32 type){GuestModule*m=mod_at(h?h:0x400000);if(!m)return 0;u32 pe=m->at+L32(m->at+0x3c),r=L32(pe+24+96+16);if(!r)return 0;r+=m->at;
    if(name>0xffff&&*GS(name)=='#')name=(u32)atoi(GS(name)+1);if(type>0xffff&&*GS(type)=='#')type=(u32)atoi(GS(type)+1);
    u32 a=resdir(r,r,type);if(!(a>>31))return 0;a=resdir(r,r+(a&0x7fffffff),name);if(!(a>>31))return 0;a=resdir(r,r+(a&0x7fffffff),~0u);return a&&!(a>>31)?r+a:0;}
K(FindResourceA,3){u32 r=resfind(A(0),A(1),A(2));if(!r)ERR(1812,0);return r;}
K(LoadResource,2){GuestModule*m=mod_at(A(1));return m?m->at+L32(A(1)):0;} K(LockResource,1){return A(0);} K(FreeResource,1){return 0;} K(SizeofResource,2){return A(1)?L32(A(1)+4):0;}
HLE("USER32",LoadStringA,4){u32 id=A(1),r=resfind(A(0),(id>>4)+1,6);if(!A(3))return 0;W8(g_mem,A(2),0);if(!r)return 0;u32 p=mod_at(r)->at+L32(r);for(u32 i=0;i<(id&15);i++)p+=2+2*(u32)R16(g_mem,p);u32 n=R16(g_mem,p);if(n>A(3)-1)n=A(3)-1;for(u32 i=0;i<n;i++)W8(g_mem,A(2)+i,(u8)R16(g_mem,p+2+2*i));W8(g_mem,A(2)+n,0);return n;}
static u32 vermod(const char*f){u32 h=modh(f,false);VLOG("version of %s: module %x",f,h);return h>=0x10000?resfind(h,1,16):0;}
HLE("VERSION",GetFileVersionInfoSizeA,2){if(A(1))P32(A(1),0);u32 r=vermod(GS(A(0)));if(!r)ERR(1812,0);return L32(r+4);}
HLE("VERSION",GetFileVersionInfoA,4){u32 r=vermod(GS(A(0)));if(!r)ERR(1812,0);u32 n=L32(r+4);if(n>A(2))n=A(2);memcpy(G(A(3)),G(mod_at(r)->at+L32(r)),n);return 1;}
// block: length, value length, type, UTF-16 key, padding, value, padding, children
HLE("VERSION",VerQueryValueA,4){u32 b=A(0);char path[256];snprintf(path,sizeof path,"%s",GS(A(1)));u32 cur=b;char*sv=0;
#define AL4(x) (b+(((x)-b+3)&~3u))
    for(char*p=SDL_strtok_r(path,"\\",&sv);p;p=SDL_strtok_r(0,"\\",&sv)){u32 k=cur+6,end=cur+R16(g_mem,cur);while(R16(g_mem,k))k+=2;k=AL4(k+2);k=AL4(k+R16(g_mem,cur+2)*(R16(g_mem,cur+4)?2u:1u));u32 hit=0;
        for(;k+6<end&&R16(g_mem,k);k=AL4(k+R16(g_mem,k))){u32 i=0;while(p[i]&&toupper((u8)p[i])==toupper(R16(g_mem,k+6+2*i)))i++;if(!p[i]&&!R16(g_mem,k+6+2*i)){hit=k;break;}}
        if(!hit){if(A(3))P32(A(3),0);ERR(1813,0);}cur=hit;}
    u32 k=cur+6,vl=R16(g_mem,cur+2);while(R16(g_mem,k))k+=2;k=AL4(k+2);if(R16(g_mem,cur+4)&&cur!=b){static u32 ring[16],ri;u32 t=narrow(vl?k:cur+4);if(!vl)W8(g_mem,t,0);ri=(ri+1)&15;if(ring[ri])gfree(ring[ri]);ring[ri]=t;k=t;}
    P32(A(2),k);if(A(3))P32(A(3),vl);return 1;}

// ---- SHA-256 and HMAC, the part of CryptoAPI tdraw uses to fingerprint the installed files
typedef struct{u32 h[8];u64 n;u8 b[64];}Sha;
static void shablk(Sha*s,const u8*p){static const u32 K_[64]={0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
#define RR(x,k) (((x)>>(k))|((x)<<(32-(k))))
    u32 w[64],v[8];for(int i=0;i<16;i++)w[i]=(u32)p[4*i]<<24|(u32)p[4*i+1]<<16|(u32)p[4*i+2]<<8|p[4*i+3];for(int i=16;i<64;i++)w[i]=w[i-16]+(RR(w[i-15],7)^RR(w[i-15],18)^(w[i-15]>>3))+w[i-7]+(RR(w[i-2],17)^RR(w[i-2],19)^(w[i-2]>>10));memcpy(v,s->h,32);
    for(int i=0;i<64;i++){u32 a=v[7]+(RR(v[4],6)^RR(v[4],11)^RR(v[4],25))+((v[4]&v[5])^(~v[4]&v[6]))+K_[i]+w[i],b=(RR(v[0],2)^RR(v[0],13)^RR(v[0],22))+((v[0]&v[1])^(v[0]&v[2])^(v[1]&v[2]));memmove(v+1,v,28);v[4]+=a;v[0]=a+b;}for(int i=0;i<8;i++)s->h[i]+=v[i];}
static void shainit(Sha*s){static const u32 h[8]={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};memcpy(s->h,h,32);s->n=0;}
static void shaadd(Sha*s,const u8*p,size_t n){while(n){size_t o=s->n&63,k=64-o;if(k>n)k=n;memcpy(s->b+o,p,k);s->n+=k;p+=k;n-=k;if(!(s->n&63))shablk(s,s->b);}}
static void shaend(Sha s,u8*o){u64 bits=s.n*8;u8 x=0x80;shaadd(&s,&x,1);x=0;while((s.n&63)!=56)shaadd(&s,&x,1);u8 l[8];for(int i=0;i<8;i++)l[i]=(u8)(bits>>(56-8*i));shaadd(&s,l,8);for(int i=0;i<32;i++)o[i]=(u8)(s.h[i/4]>>(24-8*(i&3)));}
typedef struct{int t;Sha s;u8 key[64];}Cry;static Cry*cry[256];enum{C_SHA=1,C_HMAC,C_KEY}; // handles 0x6100+i
static u32 cnew(Cry**o){for(u32 i=0;i<256;i++)if(!cry[i]){*o=cry[i]=calloc(1,sizeof(Cry));return 0x6100+i;}return 0;}
static Cry*cget(u32 h){return h-0x6100<256?cry[h-0x6100]:0;}
static void cval(Cry*q,u8*o){shaend(q->s,o);if(q->t==C_HMAC){Sha s;u8 k[64];shainit(&s);for(int i=0;i<64;i++)k[i]=q->key[i]^0x5c;shaadd(&s,k,64);shaadd(&s,o,32);shaend(s,o);}}
V(SystemFunction036,2){u8*p=G(A(0));u32 n=A(1); // RtlGenRandom
#ifdef _WIN32
    for(u32 i=0;i<n;i++){unsigned v;if(rand_s(&v))return 0;p[i]=(u8)v;}return 1;
#else
    FILE*f=fopen("/dev/urandom","rb");size_t k=f?fread(p,1,n,f):0;if(f)fclose(f);return k==n;
#endif
}
V(CryptAcquireContextA,5){P32(A(0),0x6000);return 1;} V(CryptReleaseContext,2){return 1;}
V(CryptCreateHash,5){Cry*q,*k=cget(A(2));u32 alg=A(1);if(alg!=0x800c&&!(alg==0x8009&&k))ERR(0x80090008,0);u32 h=cnew(&q);if(!h)ERR(8,0);q->t=alg==0x8009?C_HMAC:C_SHA;shainit(&q->s);if(q->t==C_HMAC){memcpy(q->key,k->key,64);u8 p[64];for(int i=0;i<64;i++)p[i]=q->key[i]^0x36;shaadd(&q->s,p,64);}P32(A(4),h);return 1;}
V(CryptHashData,4){Cry*q=cget(A(0));if(!q)ERR(6,0);shaadd(&q->s,G(A(1)),A(2));return 1;}
V(CryptDeriveKey,5){Cry*b=cget(A(2)),*q;if(!b||A(1)!=0x6801)ERR(0x80090008,0);u8 v[32];cval(b,v);u32 h=cnew(&q);if(!h)ERR(8,0);q->t=C_KEY;memcpy(q->key,v,16);P32(A(4),h);return 1;} // RC4: 128 bits by default
V(CryptSetHashParam,4){Cry*q=cget(A(0));if(!q||A(1)!=5||L32(A(2))!=0x800c)ERR(0x80090008,0);return 1;}
V(CryptGetHashParam,5){Cry*q=cget(A(0));u32 pn=A(3);if(!q)ERR(6,0);if(A(1)==4){if(A(2))P32(A(2),32);P32(pn,4);return 1;}if(A(1)!=2)ERR(0x8009000a,0);if(A(2)){if(L32(pn)<32){P32(pn,32);ERR(234,0);}cval(q,G(A(2)));}P32(pn,32);return 1;}
V(CryptDuplicateHash,4){Cry*q=cget(A(0)),*n;if(!q)ERR(6,0);u32 h=cnew(&n);if(!h)ERR(8,0);*n=*q;P32(A(3),h);return 1;}
static u32 cdel(u32 h){if(!cget(h))ERR(6,0);free(cry[h-0x6100]);cry[h-0x6100]=0;return 1;} V(CryptDestroyHash,1){return cdel(A(0));} V(CryptDestroyKey,1){return cdel(A(0));}

// ---- oleaut32: strings and simple variants
#define O(n,a) HLE("OLEAUT32",n,a)
static u32 bstr(u32 s,u32 n){u32 p=galloc(2*n+8);P32(p,2*n);if(s)memcpy(G(p+4),G(s),2*n);W16(g_mem,p+4+2*n,0);return p+4;}
O(SysAllocStringLen,2){return bstr(A(0),A(1));} O(SysFreeString,1){if(A(0))gfree(A(0)-4);return 0;} O(SysReAllocStringLen,3){u32 o=L32(A(0));P32(A(0),bstr(A(1),A(2)));if(o)gfree(o-4);return 1;}
O(VariantInit,1){memset(G(A(0)),0,16);return 0;} O(VariantClear,1){if(R16(g_mem,A(0))==8&&L32(A(0)+8))gfree(L32(A(0)+8)-4);memset(G(A(0)),0,16);return 0;}
O(VariantCopy,2){h_VariantClear(c);memcpy(G(A(0)),G(A(1)),16);u32 s=L32(A(1)+8);if(R16(g_mem,A(1))==8&&s)P32(A(0)+8,bstr(s,L32(s-4)/2));return 0;} O(VariantChangeType,4){return 0x80020005u;}
O(SafeArrayCreate,3){return 0;} O(SafeArrayGetLBound,3){return 0x80070057u;} O(SafeArrayGetUBound,3){return 0x80070057u;} O(SafeArrayPtrOfIndex,3){return 0x80070057u;}
