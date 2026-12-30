// Native stand-in for TA Forever's talauncher.exe: it accepts the same options and speaks the same launch-server protocol to
// gpgnet4ta and the TA Forever client, but starts ta-native. Where the original registers games with Windows' DirectPlay, this one
// keeps a small list of its own.
//
// Left out on purpose: the original also hashes the game's files and reports them to TA Forever's server as the program that ran.
// ta-native is not that program, so reporting those hashes would be false. The hash address and token are ignored and never logged.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>
#include <time.h>
#ifdef _WIN32
#define FD_SETSIZE 256
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <direct.h>
#define SEP '\\'
#define mkdir_(p) _mkdir(p)
#define strcasecmp _stricmp
typedef SOCKET Sock;
#define closesock closesocket
#else
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/mman.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <strings.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <errno.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#define SEP '/'
#define mkdir_(p) mkdir(p,0700)
typedef int Sock;
#define INVALID_SOCKET (-1)
#define closesock close
#endif

static FILE*logf_;
static void say(const char*f,...){char t[32];time_t n=time(0);strftime(t,sizeof t,"%Y-%m-%d %H:%M:%S",localtime(&n));for(int i=0;i<2;i++){FILE*o=i?logf_:stderr;if(!o)continue;va_list a;va_start(a,f);fprintf(o,"%s ",t);vfprintf(o,f,a);fputc('\n',o);fflush(o);va_end(a);}}

// ---- places
static char datadir[700],sharedir[700],exedir[700];
static void places(void){const char*e=getenv("TA_LAUNCHER_DIR");
#ifdef _WIN32
    GetModuleFileNameA(0,exedir,sizeof exedir);const char*h=getenv("APPDATA");snprintf(datadir,sizeof datadir,"%s",e?e:"");if(!e)snprintf(datadir,sizeof datadir,"%s\\ta-native",h?h:".");
    const char*s=getenv("TA_LOBBY_DIR");if(s)snprintf(sharedir,sizeof sharedir,"%s",s);else snprintf(sharedir,sizeof sharedir,"%s\\lobby",datadir);
#else
#ifdef __APPLE__
    uint32_t n=sizeof exedir;char raw[700];if(_NSGetExecutablePath(raw,&n)||!realpath(raw,exedir))exedir[0]=0;
#else
    ssize_t n=readlink("/proc/self/exe",exedir,sizeof exedir-1);exedir[n>0?n:0]=0;
#endif
    const char*h=getenv("HOME");if(!h)h=".";
    if(e)snprintf(datadir,sizeof datadir,"%s",e);else{
#ifdef __APPLE__
        snprintf(datadir,sizeof datadir,"%s/Library/Application Support/ta-native",h);
#else
        const char*x=getenv("XDG_DATA_HOME");char b[600];if(x&&*x)snprintf(b,sizeof b,"%s",x);else snprintf(b,sizeof b,"%s/.local/share",h);snprintf(datadir,sizeof datadir,"%s/ta-native",b);
#endif
    }
    const char*s=getenv("TA_LOBBY_DIR");if(s)snprintf(sharedir,sizeof sharedir,"%s",s);else snprintf(sharedir,sizeof sharedir,"/tmp/ta-native-%u",(unsigned)getuid());
#endif
    char*q=strrchr(exedir,SEP);if(q)*q=0;else strcpy(exedir,".");for(char*p=datadir+1;*p;p++)if(*p==SEP){*p=0;mkdir_(datadir);*p=SEP;}mkdir_(datadir);mkdir_(sharedir);
#ifndef _WIN32
    struct stat st;if(lstat(sharedir,&st)||!S_ISDIR(st.st_mode)||st.st_uid!=getuid()){fprintf(stderr,"%s is not usable\n",sharedir);exit(1);}
#endif
}

// ---- game ids: version 5 UUIDs of the upper-case mod name, as the original makes them
static void sha1(const uint8_t*d,size_t n,uint8_t o[20]){uint32_t h[5]={0x67452301,0xefcdab89,0x98badcfe,0x10325476,0xc3d2e1f0};size_t t=(n+72)/64*64;uint8_t*m=calloc(1,t);memcpy(m,d,n);m[n]=0x80;uint64_t b=n*8;for(int i=0;i<8;i++)m[t-1-i]=(uint8_t)(b>>8*i);
#define ROL(x,k) ((x)<<(k)|(x)>>(32-(k)))
    for(size_t p=0;p<t;p+=64){uint32_t w[80];for(int i=0;i<16;i++)w[i]=(uint32_t)m[p+4*i]<<24|m[p+4*i+1]<<16|m[p+4*i+2]<<8|m[p+4*i+3];for(int i=16;i<80;i++)w[i]=ROL(w[i-3]^w[i-8]^w[i-14]^w[i-16],1);uint32_t a=h[0],B=h[1],c=h[2],D=h[3],e=h[4];
        for(int i=0;i<80;i++){uint32_t f=i<20?(B&c)|(~B&D):i<40?B^c^D:i<60?(B&c)|(B&D)|(c&D):B^c^D,k=i<20?0x5a827999:i<40?0x6ed9eba1:i<60?0x8f1bbcdc:0xca62c1d6,x=ROL(a,5)+f+e+k+w[i];e=D;D=c;c=ROL(B,30);B=a;a=x;}h[0]+=a;h[1]+=B;h[2]+=c;h[3]+=D;h[4]+=e;}
    free(m);for(int i=0;i<20;i++)o[i]=(uint8_t)(h[i/4]>>(24-8*(i%4)));}
static void modguid(const char*mod,char o[40]){static const uint8_t ns[16]={0x13,0x36,0xf3,0x2e,0xd1,0x16,0x46,0x33,0xb8,0x53,0x4f,0xee,0x1e,0xc9,0x1e,0xa5};uint8_t b[272],h[20];memcpy(b,ns,16);size_t n=strlen(mod);if(n>256)n=256;for(size_t i=0;i<n;i++)b[16+i]=(uint8_t)(mod[i]>='a'&&mod[i]<='z'?mod[i]-32:mod[i]);sha1(b,16+n,h);h[6]=(h[6]&15)|0x50;h[8]=(h[8]&63)|0x80;
    snprintf(o,40,"{%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x}",h[0],h[1],h[2],h[3],h[4],h[5],h[6],h[7],h[8],h[9],h[10],h[11],h[12],h[13],h[14],h[15]);}

// ---- the list of games: guid, mod, folder, program, arguments; one game per line, tabs between
typedef struct{char guid[40],mod[64],path[700],exe[128],args[512];}Game;
static void listpath(char*o,size_t n){snprintf(o,n,"%s%cgames.txt",datadir,SEP);}
static bool rdgame(FILE*f,Game*g){char l[1600];while(fgets(l,sizeof l,f)){l[strcspn(l,"\r\n")]=0;char*p[5];int k=0;for(char*s=l;k<5;){p[k++]=s;s=strchr(s,'\t');if(!s)break;*s++=0;}if(k<4)continue;snprintf(g->guid,40,"%s",p[0]);snprintf(g->mod,64,"%s",p[1]);snprintf(g->path,700,"%s",p[2]);snprintf(g->exe,128,"%s",p[3]);snprintf(g->args,512,"%s",k>4?p[4]:"");return true;}return false;}
static bool lookup(const char*guid,Game*g){char p[800];listpath(p,sizeof p);FILE*f=fopen(p,"r");if(!f)return false;bool ok=false;while(!ok&&rdgame(f,g))ok=!strcasecmp(g->guid,guid);fclose(f);return ok;}
static int enroll(const char*mod,const char*path,const char*exe,const char*args){Game n={0},g;modguid(mod,n.guid);char p[800],t[810],x[900];snprintf(x,sizeof x,"%s%c%s",path,SEP,exe);FILE*f=fopen(x,"rb");if(!f){say("cannot register %s: %s was not found",mod,x);return 1;}fclose(f);
    if(strpbrk(mod,"\t\n")||strpbrk(path,"\t\n")||strpbrk(exe,"\t\n")||strpbrk(args,"\t\n")){say("cannot register: unusable characters");return 1;}
    listpath(p,sizeof p);snprintf(t,sizeof t,"%s.new",p);FILE*o=fopen(t,"w");if(!o){say("cannot write %s",t);return 1;}
    if((f=fopen(p,"r"))){while(rdgame(f,&g))if(strcasecmp(g.guid,n.guid))fprintf(o,"%s\t%s\t%s\t%s\t%s\n",g.guid,g.mod,g.path,g.exe,g.args);fclose(f);}
    bool own=!strstr(args,"-c")&&!strstr(args,"-C")&&*args; // the settings file is the bridge's business, as in the original
    fprintf(o,"%s\t%s\t%s\t%s\t%s%s-c TAForever.ini\n",n.guid,mod,path,exe,own?args:"",own?" ":"");fclose(o);
#ifdef _WIN32
    remove(p);
#endif
    if(rename(t,p)){say("cannot write %s",p);return 1;}say("registered %s as %s: %s",mod,n.guid,x);return 0;}

// ---- the game process
static bool running,ishost,launched;
#ifdef _WIN32
static HANDLE proc;
static void quote(char*o,size_t n,const char*a){size_t k=strlen(o);if(k+4>=n)return;if(k)o[k++]=' ';o[k++]='"';int bs=0;for(;*a&&k+4+2*(size_t)bs<n;a++){if(*a=='\\'){bs++;o[k++]='\\';continue;}if(*a=='"'){while(bs--)o[k++]='\\';o[k++]='\\';}bs=0;o[k++]=*a;}while(bs-->0)o[k++]='\\';o[k++]='"';o[k]=0;}
static bool spawn(char**v,const char*cwd){char cmd[4096]="";for(;*v;v++)quote(cmd,sizeof cmd,*v);SetEnvironmentVariableA("TA_LOBBY_DIR",sharedir);STARTUPINFOA s={sizeof s};PROCESS_INFORMATION p;if(!CreateProcessA(0,cmd,0,0,FALSE,0,0,cwd,&s,&p))return false;CloseHandle(p.hThread);proc=p.hProcess;return true;}
static bool ended(unsigned*code){DWORD c;if(WaitForSingleObject(proc,0)!=WAIT_OBJECT_0)return false;GetExitCodeProcess(proc,&c);CloseHandle(proc);*code=c;return true;}
#else
static pid_t proc;
static bool spawn(char**v,const char*cwd){int e[2];if(pipe(e))return false;fcntl(e[1],F_SETFD,FD_CLOEXEC);proc=fork();if(proc<0){close(e[0]);close(e[1]);return false;}if(!proc){close(e[0]);for(int i=3;i<1024;i++)if(i!=e[1])close(i);setenv("TA_LOBBY_DIR",sharedir,1);signal(SIGPIPE,SIG_DFL);if(chdir(cwd)){}execv(v[0],v);char x=1;if(write(e[1],&x,1)<0){}_exit(127);}close(e[1]);char x;bool bad=read(e[0],&x,1)==1;close(e[0]);if(bad)waitpid(proc,0,0);return !bad;} // the pipe closes by itself when the game starts
static bool ended(unsigned*code){int s;if(waitpid(proc,&s,WNOHANG)!=proc)return false;*code=WIFEXITED(s)?(unsigned)WEXITSTATUS(s):128u+(unsigned)WTERMSIG(s);return true;}
#endif

// ---- the state of play that the Community Patch publishes (tdraw.dll)
#pragma pack(push,1)
typedef struct{uint32_t magic,seq;uint8_t ally[10][10],team[10],active[10];int16_t units[10];uint16_t props[10];uint32_t id[10];}__attribute__((aligned(4))) State;
#pragma pack(pop)
static State*state;static uint32_t seen;
static void openstate(void){if(state)return;
#ifdef _WIN32
    HANDLE h=CreateFileMappingA(INVALID_HANDLE_VALUE,0,PAGE_READWRITE,0,sizeof(State),"TAFGameState");if(h)state=MapViewOfFile(h,FILE_MAP_ALL_ACCESS,0,0,sizeof(State));
#else
    char p[800];snprintf(p,sizeof p,"%s/TAFGameState",sharedir);int f=open(p,O_RDWR|O_CREAT|O_NOFOLLOW,0600);if(f<0)return;if(!ftruncate(f,sizeof(State))){void*m=mmap(0,sizeof(State),PROT_READ|PROT_WRITE,MAP_SHARED,f,0);if(m!=MAP_FAILED)state=m;}close(f);
#endif
}
static bool poll_state(char*o,size_t n){State s;if(!state)return false;int i;for(i=0;i<100;i++){uint32_t a=__atomic_load_n(&state->seq,__ATOMIC_ACQUIRE);if(!a)return false;if(a&1)continue;memcpy(&s,state,sizeof s);__atomic_thread_fence(__ATOMIC_ACQUIRE);if(__atomic_load_n(&state->seq,__ATOMIC_RELAXED)==a){s.seq=a;break;}}
    if(i==100||s.magic!=0x54414604||s.seq==seen)return false;seen=s.seq;size_t k=(size_t)snprintf(o,n,"PLAYER_STATUS");
    for(int p=0;p<10&&k<n;p++){for(int j=0;j<10&&k<n;j++)k+=(size_t)snprintf(o+k,n-k,"%s%u",j?",":" ",s.ally[p][j]);if(k<n)k+=(size_t)snprintf(o+k,n-k,":%u:%d:%u:%u:%u",s.active[p],s.units[p],s.team[p],s.props[p],s.id[p]);}return k<n;}
static bool closed_to_players(void){char p[800],b[16]="";snprintf(p,sizeof p,"%s%csession",sharedir,SEP);FILE*f=fopen(p,"r");if(!f)return false;if(!fgets(b,sizeof b,f))b[0]=0;fclose(f);return !strcmp(b,"closed");}

// ---- clients
static struct{Sock s;char b[2048];size_t n;}cl[64];
static void tell_clients(const char*m){for(int i=0;i<64;i++)if(cl[i].s!=INVALID_SOCKET)send(cl[i].s,m,(int)strlen(m)+1,0);if(strncmp(m,"PLAYER_STATUS",13))say("told clients: %s",m);}
static void fail(const char*why){say("cannot start the game: %s",why);tell_clients("FAIL");}
static void launch(char**a,bool host,bool search){if(running)return;Game g;char exe[900],why[1000];say("%s %s as %s%s%s",host?"host":search?"search and join":"join",a[2],a[3],host?"":" at ",host?"":a[4]);
    if(!lookup(a[2],&g)){snprintf(why,sizeof why,"no game is registered as %s",a[2]);fail(why);return;}
    if(strcasecmp(g.exe,"TotalA.exe"))say("note: %s is registered with %s; ta-native runs the TotalA.exe it was built from",g.mod,g.exe);
    const char*e=getenv("TA_NATIVE");if(e)snprintf(exe,sizeof exe,"%s",e);else snprintf(exe,sizeof exe,
#ifdef _WIN32
        "%s\\ta-native.exe",
#else
        "%s/ta-native",
#endif
        exedir);
    openstate();if(state)memset(state,0,sizeof*state);seen=0;char p[800];snprintf(p,sizeof p,"%s%csession",sharedir,SEP);remove(p);
    char*v[64];int n=0;v[n++]=exe;v[n++]="--game";v[n++]=g.path;v[n++]=host?"--lobby-host":"--lobby-join";v[n++]=g.guid;v[n++]=a[3];if(!host)v[n++]=a[4];
    char ex[1024];snprintf(ex,sizeof ex,"%s %s",getenv("TA_NATIVE_ARGS")?getenv("TA_NATIVE_ARGS"):"",g.args);for(char*t=strtok(ex," ");t&&n<63;t=strtok(0," "))v[n++]=t;v[n]=0;
    if(!spawn(v,g.path)){snprintf(why,sizeof why,"%s does not start",exe);fail(why);return;}
    running=true;ishost=host;launched=false;say("started %s for %s in %s; its files are not reported to TA Forever, because this is not the original program",exe,g.mod,g.path);tell_clients("RUNNING");}
static int alive,limit;
static void command(char*l){char*a[8]={0};int n=0;l[strcspn(l,"\r\n")]=0;char*rest=strchr(l,' ');if(!strncmp(l,"/failversion",12)){say("the lobby refused the game's files:%s",rest?rest:"");tell_clients("FAIL");return;}
    for(char*t=strtok(l," ");t&&n<7;t=strtok(0," "))a[n++]=t;if(!n)return;if(!strcmp(a[0],"/keepalive")){alive=limit;return;}
    if(n>=4&&!strcmp(a[0],"/host")){if(!a[4])a[4]="";launch(a,true,false);}else if(n>=5&&!strcmp(a[0],"/join"))launch(a,false,false);else if(n>=5&&!strcmp(a[0],"/searchjoin"))launch(a,false,true);else say("unknown command %s",a[0]);}
static volatile int stop;
#ifndef _WIN32
static void onterm(int s){(void)s;stop=1;}
#endif

static int serve(int port){
#ifdef _WIN32
    WSADATA d;WSAStartup(0x202,&d);
#else
    signal(SIGPIPE,SIG_IGN);signal(SIGTERM,onterm);signal(SIGINT,onterm);
#endif
    for(int i=0;i<64;i++)cl[i].s=INVALID_SOCKET;Sock l=socket(AF_INET,SOCK_STREAM,0);int o=1;
#ifndef _WIN32
    setsockopt(l,SOL_SOCKET,SO_REUSEADDR,&o,sizeof o);
#else
    setsockopt(l,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,(void*)&o,sizeof o);
#endif
    struct sockaddr_in a;memset(&a,0,sizeof a);a.sin_family=AF_INET;a.sin_port=htons((uint16_t)port);a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    if(bind(l,(void*)&a,sizeof a)||listen(l,16)){say("port %d is in use",port);return 1;}say("launch server on 127.0.0.1:%d; games are listed in %s%cgames.txt",port,datadir,SEP);alive=limit;
    while(!stop){fd_set r;FD_ZERO(&r);FD_SET(l,&r);Sock m=l;for(int i=0;i<64;i++)if(cl[i].s!=INVALID_SOCKET){FD_SET(cl[i].s,&r);if(cl[i].s>m)m=cl[i].s;}struct timeval tv={0,200000};int k=select((int)m+1,&r,0,0,&tv);
        if(k>0){if(FD_ISSET(l,&r)){Sock s=accept(l,0,0);if(s!=INVALID_SOCKET){int i;for(i=0;i<64&&cl[i].s!=INVALID_SOCKET;i++);if(i==64)closesock(s);else{cl[i].s=s;cl[i].n=0;}}}
            // The original treats whatever arrives together as one command, and clients do not end theirs with a newline.
            for(int i=0;i<64;i++)if(cl[i].s!=INVALID_SOCKET&&FD_ISSET(cl[i].s,&r)){int c=(int)recv(cl[i].s,cl[i].b,sizeof cl[i].b-1,0);if(c<=0){closesock(cl[i].s);cl[i].s=INVALID_SOCKET;continue;}cl[i].b[c]=0;command(cl[i].b);}}
        static time_t last;static int tick;time_t now=time(0);unsigned code;char st[2048];
        if(running){if(ended(&code)){say("the game ended with code %u",code);running=false;alive=limit;if(code){char t[32];snprintf(t,sizeof t,"FAIL %x",code);tell_clients(t);}else tell_clients("IDLE");}
            else{if(ishost&&!launched&&closed_to_players()){launched=true;tell_clients("LAUNCHED");}if(poll_state(st,sizeof st))tell_clients(st);}}
        (void)tick;if(now!=last){last=now;if(!running&&--alive<0){say("no keep-alive message for %d seconds, stopping",limit);break;}}}
    for(int i=0;i<64;i++)if(cl[i].s!=INVALID_SOCKET)closesock(cl[i].s);closesock(l);return 0;}

int main(int c,char**v){const char*port="48684",*mod="TACC",*path=".",*exe="TotalA.exe",*args="",*lf="",*ka="10",*ig;bool reg=false;struct{const char*n;const char**v;}o[]={{"bindport",&port},{"gamemod",&mod},{"gamepath",&path},{"gameexe",&exe},{"gameargs",&args},{"logfile",&lf},{"loglevel",&ig},{"keepalivetimeout",&ka},{"bindaddress",&ig}};
    for(int i=1;i<c;i++){const char*a=v[i];while(*a=='-')a++;if(!strcmp(a,"registerdplay")){reg=true;continue;}if(!strcmp(a,"uac")||!strcmp(a,"alreadyuac"))continue;
        if(!strcmp(a,"help")||!strcmp(a,"h")){printf("Starts ta-native for TA Forever's bridge (gpgnet4ta) and client.\n\n  talauncher --registerdplay --gamemod MOD --gamepath FOLDER [--gameexe TotalA.exe] [--gameargs ARGS]\n      list a game folder under the id that TA Forever uses for this mod\n  talauncher [--bindport 48684] [--logfile FILE] [--keepalivetimeout 10]\n      run the launch server\n\nTA_NATIVE names the ta-native program (default: beside this one); TA_NATIVE_ARGS adds options for it.\n");return 0;}
        size_t k;for(k=0;k<sizeof o/sizeof*o;k++){size_t n=strlen(o[k].n);if(strncmp(a,o[k].n,n))continue;if(a[n]=='='){*o[k].v=a+n+1;break;}if(!a[n]&&i+1<c){*o[k].v=v[++i];break;}}if(k==sizeof o/sizeof*o)fprintf(stderr,"unknown option %s\n",v[i]);}
    places();if(*lf)logf_=fopen(lf,"a");limit=atoi(ka);if(limit<1)limit=10;return reg?enroll(mod,path,exe,args):serve(atoi(port));}
