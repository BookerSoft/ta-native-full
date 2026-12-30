// What a lobby launcher shares with the game: options on the command line, a folder for notes, and two blocks of shared memory
// that the Community Patch (tdraw.dll) and TA Forever's tools use under fixed names.
#include "rt.h"
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#endif
extern int g_lobby;extern char g_lobby_player[64],g_lobby_addr[128];extern u8 g_lobby_guid[16];
static char dir[600];
static bool note_path(const char*name,char*o,size_t n){
    if(!dir[0]){const char*e=getenv("TA_LOBBY_DIR");if(e&&*e)snprintf(dir,sizeof dir,"%s",e);
#ifndef _WIN32
        else snprintf(dir,sizeof dir,"/tmp/ta-native-%u",(unsigned)getuid());
        mkdir(dir,0700);struct stat s;if(lstat(dir,&s)||!S_ISDIR(s.st_mode)||s.st_uid!=getuid()){LOG("lobby: %s is not ours, not used",dir);dir[0]=0;return false;}
#endif
        if(!dir[0])return false;}
    snprintf(o,n,"%s/%s",dir,name);return true;}
void shm_note(const char*name,const char*text){char p[700],t[710];if(!note_path(name,p,sizeof p))return;snprintf(t,sizeof t,"%s.new",p);FILE*f=fopen(t,"w");if(!f)return;fputs(text,f);fclose(f);
#ifdef _WIN32
    remove(p);
#endif
    rename(t,p);}
static void*shared(const char*name,u32 n){
#ifdef _WIN32
    HANDLE h=CreateFileMappingA(INVALID_HANDLE_VALUE,0,PAGE_READWRITE,0,n,name);return h?MapViewOfFile(h,FILE_MAP_ALL_ACCESS,0,0,n):0;
#else
    char p[700];if(!note_path(name,p,sizeof p))return 0;int f=open(p,O_RDWR|O_CREAT|O_NOFOLLOW,0600);if(f<0)return 0;struct stat s;if(fstat(f,&s)||(s.st_size<(off_t)n&&ftruncate(f,n))){close(f);return 0;}void*m=mmap(0,n,PROT_READ|PROT_WRITE,MAP_SHARED,f,0);close(f);return m==MAP_FAILED?0:m;
#endif
}
static struct{u32 view,n;u8*h;bool out;}blk[2];static int nblk;
// The game's memory is one flat block, so the shared copies are kept in step instead of being mapped into it.
static int SDLCALL sync_(void*u){(void)u;for(;;){SDL_Delay(100);gil_lock();for(int i=0;i<nblk;i++){u8*g=G(blk[i].view);if(!blk[i].out){memcpy(g,blk[i].h,blk[i].n);continue;}
            u32 q;memcpy(&q,g+4,4);SDL_AtomicInt*hq=(void*)(blk[i].h+4);if(!q||(q&1)||(u32)SDL_GetAtomicInt(hq)==q)continue;SDL_SetAtomicInt(hq,(int)(q|1));memcpy(blk[i].h,g,4);memcpy(blk[i].h+8,g+8,blk[i].n-8);SDL_SetAtomicInt(hq,(int)q);}gil_unlock();}return 0;}
void lobby_shm(const char*name,u32 view,u32 n){if(!g_lobby||nblk==2)return;bool out=!strcmp(name,"TAFGameState");if(!out&&strcmp(name,"TADemo-StartPositions"))return;
    u8*h=shared(name,n);if(!h)return;if(!out)memcpy(G(view),h,n);else{memset(h,0,n);}blk[nblk].view=view;blk[nblk].n=n;blk[nblk].h=h;blk[nblk].out=out;if(!nblk++)SDL_DetachThread(SDL_CreateThread(sync_,"lobby",0));LOG("lobby: sharing %s",name);}
static bool guid(const char*s,u8*o){unsigned a,b,c,d[8];if(*s=='{')s++;if(sscanf(s,"%8x-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x",&a,&b,&c,d,d+1,d+2,d+3,d+4,d+5,d+6,d+7)!=11)return false;u32 x=a;memcpy(o,&x,4);u16 y=(u16)b;memcpy(o+4,&y,2);y=(u16)c;memcpy(o+6,&y,2);for(int i=0;i<8;i++)o[8+i]=(u8)d[i];return true;}
// --lobby-host GUID PLAYER   or   --lobby-join GUID PLAYER ADDRESS
int lobby_args(char**a,int n){bool h=!strcmp(a[0],"--lobby-host"),j=!strcmp(a[0],"--lobby-join");int k=h?3:4;if(!h&&!j)return 0;if(n<k||!guid(a[1],g_lobby_guid)){fprintf(stderr,"usage: %s GUID PLAYER%s\n",a[0],j?" ADDRESS":"");exit(2);}
    g_lobby=h?1:2;snprintf(g_lobby_player,sizeof g_lobby_player,"%s",a[2]);if(j)snprintf(g_lobby_addr,sizeof g_lobby_addr,"%s",a[3]);return k;}
