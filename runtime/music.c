// The game's CD music, played from files like wgmus.dll does: wgmus.ini names the folder and format, and the files,
// in alphabetical order, become CD tracks 2, 3, ... (track 1 is the data track).
#include "rt.h"
#include "mp3.h"
#include <dirent.h>
void audio_open(void); void audio_lock(bool on); int audio_rate(void); void win_post(u32 hwnd,u32 msg,u32 wp,u32 lp);
typedef struct{char path[1100];u32 ms;}Track;
static Track tr[100];static int ntr;static bool listed,isopen,tmsf,playing,paused,done;
static int cur=2,last;static u32 endms,notify;static float gl=1,gr=1;
static struct{bool ok,wav;Mp3 m;u8*file;float buf[2304];int n,i;u32 rate;double frac;float a[2],b[2];u64 pos;u32 wpos,wn;}P; // the open track
static int cmp(const void*a,const void*b){return SDL_strcasecmp(((const Track*)a)->path,((const Track*)b)->path);}
static void ini(const char*key,char*out,size_t n){char p[1100],l[512];FILE*f=host_path("C:\\TOTALA\\wgmus.ini",p,sizeof p,false)?fopen(p,"r"):0;if(!f)return;while(fgets(l,sizeof l,f)){size_t k=strlen(key);if(!SDL_strncasecmp(l,key,k)&&l[k]=='='){l[strcspn(l,"\r\n")]=0;snprintf(out,n,"%s",l+k+1);}}fclose(f);}
static void list(void){if(listed)return;listed=true;char dir[200]="music",fmt[16]="1",w[300],p[1100];ini("MusicFolder",dir,sizeof dir);ini("FileFormat",fmt,sizeof fmt);int fm=atoi(fmt);
    if(fm!=0&&fm!=1){LOG("music: only mp3 and wav files are supported (wgmus.ini FileFormat=%d)",fm);return;}
    const char*ext=fm?".mp3":".wav";snprintf(w,sizeof w,"C:\\TOTALA\\%s",dir);if(!host_path(w,p,sizeof p,false)){LOG("music: no folder '%s'",dir);return;}
    DIR*d=opendir(p);if(!d)return;struct dirent*e;while((e=readdir(d))&&ntr<98){size_t k=strlen(e->d_name);if(e->d_name[0]!='.'&&k>4&&!SDL_strcasecmp(e->d_name+k-4,ext))snprintf(tr[ntr++].path,1100,"%s/%s",p,e->d_name);}closedir(d);
    qsort(tr,(size_t)ntr,sizeof*tr,cmp);LOG("music: %d tracks in %s",ntr,p);}
static u8*slurp(const char*p,u32*n){FILE*f=fopen(p,"rb");if(!f)return 0;fseek(f,0,SEEK_END);long k=ftell(f);rewind(f);u8*b=malloc((size_t)k+4);*n=(u32)fread(b,1,(size_t)k,f);fclose(f);return b;}
static bool iswav(int t){const char*p=tr[t-2].path;return !SDL_strcasecmp(p+strlen(p)-4,".wav");}
static u32 length(int t){if(t<2||t>ntr+1)return 0;Track*q=&tr[t-2];if(q->ms)return q->ms;u32 n;q->ms=1;
    if(iswav(t)){SDL_AudioSpec s;Uint8*b;if(SDL_LoadWAV(q->path,&s,&b,&n)){q->ms=(u32)((u64)n*1000/(u32)(s.freq*s.channels*(SDL_AUDIO_BITSIZE(s.format)/8)));SDL_free(b);}return q->ms;}
    u8*b=slurp(q->path,&n);static Mp3 m;if(b&&mp3_open(&m,b,n))q->ms=(u32)((u64)mp3_samples(&m)*1000/m.rate);free(b);return q->ms;}
static u32 start(int t){u32 a=2000;for(int i=2;i<t;i++)a+=length(i);return a;}   // the data track counts as two seconds
// runs with the audio device locked, or on the audio thread
static bool load(int t,u32 ms){free(P.file);memset(&P,0,sizeof P);if(t<2||t>ntr+1)return false;u32 n;const char*p=tr[t-2].path;
    if(iswav(t)){SDL_AudioSpec s;Uint8*b;if(!SDL_LoadWAV(p,&s,&b,&n))return false;SDL_AudioSpec f={SDL_AUDIO_F32,2,s.freq};Uint8*o=0;int k=0;bool ok=SDL_ConvertAudioSamples(&s,b,(int)n,&f,&o,&k);SDL_free(b);if(!ok)return false;P.wav=true;P.file=malloc((size_t)k+16);memcpy(P.file,o,(size_t)k);SDL_free(o);P.wn=(u32)k/8;P.rate=(u32)s.freq;P.wpos=(u32)((u64)ms*P.rate/1000);}
    else{P.file=slurp(p,&n);if(!P.file||!mp3_open(&P.m,P.file,n)){LOG("music: cannot play %s",p);return false;}P.rate=P.m.rate;if(ms){u32 s=(u32)((u64)ms*P.rate/1000);mp3_seek(&P.m,s);P.n=mp3_frame(&P.m,P.buf);P.i=(int)(s%1152);}}
    P.pos=(u64)ms*P.rate/1000;return P.ok=true;}
static bool next(float*o){if(P.wav){if(P.wpos>=P.wn)return false;memcpy(o,P.file+8*(size_t)P.wpos++,8);return true;}
    while(P.i>=P.n){P.i=0;P.n=mp3_frame(&P.m,P.buf);if(!P.n)return false;}o[0]=P.buf[2*P.i];o[1]=P.buf[2*P.i+1];P.i++;return true;}
void music_mix(float*out,int frames,int rate){ // audio thread
    if(!playing||paused)return;for(int k=0;k<frames;k++){P.frac+=(double)P.rate/rate;
        while(P.frac>=1){P.frac-=1;P.a[0]=P.b[0];P.a[1]=P.b[1];P.pos++;bool end=!next(P.b);
            if(end||(cur>=last&&endms&&P.pos*1000>=(u64)endms*P.rate)){if(cur<last||(cur==last&&!endms&&end&&cur<ntr+1&&last>cur)){if(load(++cur,0))continue;}playing=false;done=true;return;}}
        float t=(float)P.frac;out[2*k]+=(P.a[0]+(P.b[0]-P.a[0])*t)*gl;out[2*k+1]+=(P.a[1]+(P.b[1]-P.a[1])*t)*gr;}}
void music_poll(void){if(!done)return;done=false;u32 h=notify;notify=0;VLOG("music: finished");if(h)win_post(h,0x3b9,1,1);} // MM_MCINOTIFY, successful
static void fmtpos(char*o,size_t n,int t,u32 ms){u32 s=ms/1000,f=(ms%1000)*75/1000;if(tmsf)snprintf(o,n,"%02d:%02u:%02u:%02u",t,s/60,s%60,f);else snprintf(o,n,"%u",start(t)+ms);}
static void parse(const char*s,int*t,u32*ms){unsigned v[4]={0};sscanf(s,"%u:%u:%u:%u",v,v+1,v+2,v+3);if(tmsf){*t=(int)v[0];*ms=(v[1]*60+v[2])*1000+v[3]*1000/75;}
    else{*t=2;*ms=v[0]>start(2)?v[0]-start(2):0;while(*t<ntr+1&&*ms>=length(*t)){*ms-=length(*t);++*t;}}}
static u32 mci(const char*c,char*r,size_t n,u32 hwnd){int k;const char*p;list();*r=0;
    if(!ntr)return 263;
    if(!SDL_strncasecmp(c,"open",4)){isopen=true;tmsf=false;return 0;}
    if(!isopen)return 263;
    if(!SDL_strncasecmp(c,"close",5)||!SDL_strncasecmp(c,"stop",4)){audio_lock(true);playing=paused=done=false;notify=0;audio_lock(false);if((c[0]|32)=='c')isopen=false;return 0;}
    if(!SDL_strncasecmp(c,"pause",5)){audio_lock(true);if(playing)paused=true;audio_lock(false);return 0;}
    if(!SDL_strncasecmp(c,"set",3)){if(SDL_strcasestr(c,"tmsf"))tmsf=true;else if(SDL_strcasestr(c,"time format"))tmsf=false;return 0;}
    if(!SDL_strncasecmp(c,"status",6)){
        if(SDL_strcasestr(c," mode"))snprintf(r,n,"%s",playing?paused?"paused":"playing":"stopped");
        else if(SDL_strcasestr(c,"number of tracks"))snprintf(r,n,"%d",ntr+1);
        else if(SDL_strcasestr(c,"current track"))snprintf(r,n,"%d",cur);
        else if((p=SDL_strcasestr(c,"type track"))){k=atoi(p+10);snprintf(r,n,"%s",k==1?"other":"audio");}
        else if((p=SDL_strcasestr(c,"length track"))){u32 ms=length(atoi(p+12));if(tmsf)snprintf(r,n,"%02u:%02u:%02u",ms/60000,ms/1000%60,ms%1000*75/1000);else snprintf(r,n,"%u",ms);}
        else if((p=SDL_strcasestr(c,"position track")))fmtpos(r,n,atoi(p+14),0);
        else if(SDL_strcasestr(c,"position"))fmtpos(r,n,cur,P.rate?(u32)(P.pos*1000/P.rate):0);
        else if(SDL_strcasestr(c,"media present"))snprintf(r,n,"true");
        else return 274;return 0;}
    if(!SDL_strncasecmp(c,"play",4)){audio_open();const char*f=SDL_strcasestr(c," from "),*to=SDL_strcasestr(c," to ");int t=cur,t2=ntr+1;u32 ms=0,e=0;bool resume=!f&&paused&&P.ok;
        if(f)parse(f+6,&t,&ms);else if(P.ok&&P.rate)ms=(u32)(P.pos*1000/P.rate);
        if(to){parse(to+4,&t2,&e);if(!e){t2--;}}if(t<2)t=2;if(t>ntr+1)return 282;if(t2>ntr+1)t2=ntr+1;if(t2<t)t2=t;
        audio_lock(true);bool ok=resume||load(t,ms);cur=t;last=t2;endms=e;playing=ok;paused=done=false;notify=SDL_strcasestr(c,"notify")?hwnd:0;audio_lock(false);LOG("music: track %d (%s)",t,ok?SDL_strrchr(tr[t-2].path,'/')+1:"failed");return ok?0:277;}
    return 261;}
#define W(n,a) HLE("WIN32",n,a)
W(mciSendStringA,4){char r[128];u32 e=mci(GS(A(0)),r,sizeof r,A(3));if(g_verbose>1)LOG("mci: %s -> %u '%s'",GS(A(0)),e,r);if(A(1)&&A(2))snprintf(GS(A(1)),A(2),"%s",r);return e;}
// Music volume goes through the auxiliary "CD audio" device.
static u32 avol=0xffffffffu;
W(auxGetNumDevs,0){list();return ntr>0;}
W(auxGetDevCapsA,3){if(!ntr||A(0))return 2;u8 b[48]={0};strcpy((char*)b+8,"CD audio");b[40]=1;b[44]=3;u32 n=A(2);memcpy(G(A(1)),b,n<48?n:48);return 0;}
W(auxGetVolume,2){P32(A(1),avol);return 0;}
W(auxSetVolume,2){avol=A(1);gl=(float)(avol&0xffff)/65535;gr=(float)(avol>>16)/65535;VLOG("music: volume %08x",avol);return 0;}
