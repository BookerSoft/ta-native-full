// Mouse buttons as keys, and Cmd+P as Pause. Reads the settings of the TA Forever client's "Mouse buttons" window
// (taf-input.ini), like its helper for the original game (taf-input.c), but inside the game: no macOS permission is needed.
//   [mouse] middle, x1 (back), x2 (forward), x1_left, x1_right, x2_left, x2_right = "none", "f5", "ctrl+c", ...
//   [keys]  cmd_p_pause = 1
// A side button that has a combination with a click sends its own key when let go, if no click came in between.
#include "rt.h"
#include <sys/stat.h>
enum{MIDDLE,X1,X2,X1L,X1R,X2L,X2R,NBTN,PAUSE=NBTN,NMAP};
static const char*const names[NBTN]={"middle","x1","x2","x1_left","x1_right","x2_left","x2_right"};
typedef struct{u32 vk[4];int n;}Combo;                 // modifiers first, the key itself last
static Combo map[NMAP]={[PAUSE]={{19},1}};
static struct{bool on,ending;Combo c;u32 since,rep;}held[NMAP];
static bool side[2],used[2];static int chord[2]={-1,-1};static bool cmdp=true;
#define MINHOLD 60                                     // ms: the game reads Ctrl and Shift when it gets to the message, so do not let go too soon

static u32 name_vk(const char*s){
    static const struct{const char*n;u32 v;}t[]={{"pause",19},{"escape",27},{"esc",27},{"enter",13},{"return",13},{"space",32},{"tab",9},{"backspace",8},{"delete",46},{"insert",45},{"home",36},{"end",35},
        {"pageup",33},{"pagedown",34},{"up",38},{"down",40},{"left",37},{"right",39},{"shift",16},{"ctrl",17},{"control",17},{"alt",18},{"plus",107},{"numplus",107},{"minus",109},{"numminus",109}};
    for(size_t i=0;i<sizeof t/sizeof*t;i++)if(!SDL_strcasecmp(s,t[i].n))return t[i].v;
    if((s[0]=='f'||s[0]=='F')&&s[1]>='1'&&s[1]<='9'){int n=atoi(s+1);if(n<=12)return 0x6fu+(u32)n;}
    if(s[0]&&!s[1]){char c=s[0];if(c>='a'&&c<='z')return (u32)c-32;if((c>='A'&&c<='Z')||(c>='0'&&c<='9'))return (u32)c;
        static const char p[]=";=,-./`[\\]'";static const u8 v[]={186,187,188,189,190,191,192,219,220,221,222};const char*q=strchr(p,c);if(q)return v[q-p];}
    return 0;}
static bool ismod(u32 v){return v>=16&&v<=18;}
static Combo parse(const char*s){Combo c={0};char b[128];snprintf(b,sizeof b,"%s",s);if(!b[0]||!SDL_strcasecmp(b,"none"))return c;
    for(char*p=b;p;){char*e=strchr(p,'+');if(e)*e++=0;while(*p==' ')p++;char*z=p+strlen(p);while(z>p&&z[-1]==' ')*--z=0;
        u32 v=*p?name_vk(p):0;if(!v||c.n==4){LOG("keymap: \"%s\" is not a key name",s);c.n=0;return c;}
        if(ismod(v)&&c.n&&!ismod(c.vk[c.n-1])){c.vk[c.n]=c.vk[c.n-1];c.vk[c.n-1]=v;c.n++;}else c.vk[c.n++]=v;p=e;}
    return c;}
static void load(void){static char path[1024];static s64 seen=-1;static u32 next;u32 t=now_ms();if(path[0]&&(s32)(t-next)<0)return;next=t+1000;
    if(!path[0]){const char*e=getenv("TA_INPUT_INI"),*h=getenv("HOME");if(!h)h=getenv("USERPROFILE");snprintf(path,sizeof path,"%s%s",e?e:h?h:".",e?"":"/.taforever/mac-fixes/pausekey/taf-input.ini");}
    struct stat st;s64 now=stat(path,&st)?0:(s64)st.st_mtime*31+(s64)st.st_size+1;if(now==seen)return;seen=now;
    for(int i=0;i<NBTN;i++)map[i].n=0;cmdp=true;FILE*f=now?fopen(path,"r"):0;if(!f)return;
    char l[256],sec[32]="";int n=0;while(fgets(l,sizeof l,f)){l[strcspn(l,"\r\n")]=0;char*s=l;while(*s==' '||*s=='\t')s++;
        if(*s=='['){char*e=strchr(s,']');if(e){*e=0;snprintf(sec,sizeof sec,"%s",s+1);}continue;}
        char*v=strchr(s,'=');if(*s==';'||*s=='#'||!v)continue;char*e=v;*v++=0;while(e>s&&(e[-1]==' '||e[-1]=='\t'))*--e=0;while(*v==' '||*v=='\t')v++;
        for(e=v+strlen(v);e>v&&(e[-1]==' '||e[-1]=='\t');)*--e=0;
        if(!SDL_strcasecmp(sec,"keys")&&!SDL_strcasecmp(s,"cmd_p_pause"))cmdp=atoi(v)!=0;
        if(!SDL_strcasecmp(sec,"mouse"))for(int i=0;i<NBTN;i++)if(!SDL_strcasecmp(s,names[i])){map[i]=parse(v);n+=map[i].n>0;}}
    fclose(f);LOG("keymap: %d mouse buttons mapped, Cmd+P %s",n,cmdp?"pauses":"is left alone");}

static bool wanted(u32 v){SDL_Keymod m=SDL_GetModState();if((v==16&&(m&SDL_KMOD_SHIFT))||(v==17&&(m&SDL_KMOD_CTRL))||(v==18&&(m&SDL_KMOD_ALT)))return true;   // also held on the keyboard
    for(int i=0;i<NMAP;i++)if(held[i].on)for(int k=0;k<held[i].c.n;k++)if(held[i].c.vk[k]==v)return true;return false;}
static void up(int i){held[i].on=false;for(int k=held[i].c.n-1;k>=0;k--)if(!wanted(held[i].c.vk[k]))win_key(held[i].c.vk[k],false,false);}
static void press(int i){if(held[i].on)up(i);held[i].c=map[i];held[i].since=now_ms();held[i].rep=held[i].since+250;held[i].ending=false;held[i].on=true;
    for(int k=0;k<map[i].n;k++)win_key(map[i].vk[k],true,false);}
static void release(int i){if(held[i].on)held[i].ending=true;}

void keymap_poll(void){load();u32 t=now_ms();for(int i=0;i<NMAP;i++)if(held[i].on){
    if(held[i].ending){if(t-held[i].since>=MINHOLD)up(i);}
    else if((s32)(t-held[i].rep)>=0){u32 v=held[i].c.vk[held[i].c.n-1];held[i].rep=t+33;if(!ismod(v))win_key(v,true,true);}}}
void keymap_reset(void){memset(held,0,sizeof held);side[0]=side[1]=false;chord[0]=chord[1]=-1;}   // the game's window is no longer in front
// A mouse button (SDL's numbers) went down or up. Returns true if it was turned into a key, so that the game must not see it.
bool keymap_mouse(int b,bool down){load();
    if(b==1||b==3){int c=b==3;
        if(down){for(int s=0;s<2;s++)if(side[s]&&map[X1L+2*s+c].n){used[s]=true;chord[c]=X1L+2*s+c;press(chord[c]);return true;}return false;}
        if(chord[c]<0)return false;release(chord[c]);chord[c]=-1;return true;}
    int i=b==2?MIDDLE:b==4?X1:b==5?X2:-1;if(i<0)return false;
    if(i!=MIDDLE){int s=i-X1;
        if(down&&(map[X1L+2*s].n||map[X1R+2*s].n)){side[s]=true;used[s]=false;return true;}
        if(!down&&side[s]){side[s]=false;if(!used[s]&&map[i].n){press(i);release(i);}return true;}}
    if(down){if(!map[i].n)return false;press(i);return true;}
    if(!held[i].on)return false;release(i);return true;}
bool keymap_cmd_p(void){load();if(!cmdp)return false;press(PAUSE);release(PAUSE);return true;}
