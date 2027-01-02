// Larger in-game text at high resolutions. Chat is drawn with enlarged copies of the game's fonts; the resource bar
// and the unit information bar are magnified when the picture is shown (see present in video.c). Nothing here
// touches the simulation. Size: TA_TEXT_SCALE, else the number in <user folder>/text-scale.txt, else by height.
#include "rt.h"
#define GAME 0x511de8u     // pointer to the game's main structure
#define GUI  0x51fba4u     // pointer to the interface state; +0x14 is the current picture font
#define FNT  0x391f9u      // in the main structure: the .FNT font, whose height sets the chat's line spacing
#define CHAT 0x464060u     // draws the chat lines
#define LOGO 0x467c00u     // draws a player's logo in a rectangle
#define TEXT 0x4a50e0u     // draws one line with the picture font
#define LOAD 0x497f40u     // loads a battle and switches to its display mode
#define SAVE 0x430f00u     // saves the settings, among them the display mode
#define WIDE 0x37f1bu      // in the main structure: the chosen display mode's width and height
static u32 lastchat;static bool inchat;
// ---- sizes: 0 is automatic. A number from 1 to 3 in a file of the user folder, or in the environment, which comes first.
float sc_set[SC_N];
static const char*const sc_env[SC_N]={"TA_MAP_SCALE","TA_PANEL_SCALE","TA_TEXT_SCALE"},*const sc_file[SC_N]={"map-scale.txt","panel-scale.txt","text-scale.txt"};
void sc_load(void){static bool done;if(done)return;done=true;for(int i=0;i<SC_N;i++){const char*e=getenv(sc_env[i]);char b[32]="",p[1100];if(!e){snprintf(p,sizeof p,"%s/%s",g_userdir,sc_file[i]);FILE*f=fopen(p,"r");if(f){if(!fgets(b,sizeof b,f))b[0]=0;fclose(f);}e=b;}
        float v=(float)atof(e);sc_set[i]=v>0?v<1?1:v>3?3:v:0;}}
void sc_save(void){for(int i=0;i<SC_N;i++){char p[1100];snprintf(p,sizeof p,"%s/%s",g_userdir,sc_file[i]);FILE*f=fopen(p,"w");if(!f){LOG("cannot write %s",p);continue;}if(sc_set[i]>0)fprintf(f,"%g\n",sc_set[i]);else fputs("auto\n",f);fclose(f);}}
float sc_auto(int i,int h){if(h>=2000)return i==SC_TEXT?3:2;return i==SC_MAP?h>=1440?1.5f:1:i==SC_PANEL?h>=1080?1.5f:1:h>=1440?2:h>=1080?1.5f:1;}
// The panel's 480 lines have to fit, and the game needs 1024 by 720 pixels of its own.
float sc_limit(int i,int w,int h){float m=3,v;if(w<1024||h<768||w>8192)return 1;if(i==SC_PANEL){v=(float)h/480;if(v<m)m=v;v=1+(float)(w-1024)/128;if(v<m)m=v;}
    else if(i==SC_MAP){v=(float)h/720;if(v<m)m=v;v=(float)(w-192)/896;if(v<m)m=v;}return m<1?1:m;}
// On screens above 2560 by 1440 the game's own picture stays within 2560 by 1200: where a map is smaller than the view, the original
// reads outside its tiles and crashes. Lava Run, 1280 high, is the first: its view may not reach 1184, the picture less the bars' 64.
float sc_least(int i,int w,int h){float a=(float)w/2560,b=h>1440?(float)h/1200:1,m=sc_limit(i,w,h);if(i!=SC_MAP)return 1;if(b>a)a=b;if(a<1)a=1;return a>m?m:a;}
static float size(int i,int w,int h){sc_load();float v=sc_set[i]>0?sc_set[i]:sc_auto(i,h),m=sc_limit(i,w,h),n=sc_least(i,w,h);return v>m?m:v<n?n:v;}
// ---- larger side panel and map. The panel is 128 pixels wide in dozens of places in the game, so it keeps that size there, and
// so does everything on the map. A battle is given a smaller display mode than the chosen one, and the picture is put together
// from the panel and the map, each magnified (see draw and pointed in video.c). The game never sees the larger size, and the
// chosen mode is put back whenever the settings are saved.
static Layout lay;
Layout layout_for(int w,int h){Layout l={false,w,h,w,h,1,1,1};float p=size(SC_PANEL,w,h),u=size(SC_MAP,w,h);l.p=(float)((int)(128*p)&~7)/128;int mw=w-(int)(128*l.p);
    if((float)mw/u<896)u=(float)mw/896;if(u<1.03f)u=1;if(l.p<=1&&u<=1)return l;l.on=true;
    l.gw=128+(u>1?((int)((float)mw/u)+7)&~7:mw);l.gh=u>1?(int)lroundf((float)h/u):h;l.ux=(float)mw/(float)(l.gw-128);l.uy=(float)h/(float)l.gh;return l;}
// The layout for a display mode that the game has just set.
Layout layout_mode(int gw,int gh){if(lay.on&&lay.gw==gw&&lay.gh==gh)return lay;Layout l={false,gw,gh,gw,gh,1,1,1};return l;}
float text_scale(int h){sc_load();return sc_set[SC_TEXT]>0?sc_set[SC_TEXT]:sc_auto(SC_TEXT,h);}
// How much larger the chat has to be drawn: what the magnified map does not do already.
static float chat_scale(void){float k=text_scale(lay.h)/lay.uy;return k<1.05f?1:k;}
// True while a game is on the screen: the chat is drawn in every frame of it, and nowhere else.
bool text_ingame(void){return lastchat&&now_ms()-lastchat<1500;}
// One round of Scale2x: doubles a picture and rounds its corners.
static u8*twice(const u8*s,int w,int h,u8 bg){u8*d=malloc((size_t)(4*w*h)+1);
    #define P(x,y) ((x)<0||(y)<0||(x)>=w||(y)>=h?bg:s[(y)*w+(x)])
    for(int y=0;y<h;y++)for(int x=0;x<w;x++){u8 p=P(x,y),a=P(x,y-1),b=P(x+1,y),c=P(x-1,y),e=P(x,y+1);u8*q=d+4*w*y+2*x;
        q[0]=c==a&&c!=e&&a!=b?a:p;q[1]=a==b&&a!=c&&b!=e?b:p;q[2*w]=e==c&&e!=b&&c!=a?c:p;q[2*w+1]=b==e&&b!=a&&e!=c?e:p;}
    #undef P
    return d;}
static u8*resize(const u8*s,int w,int h,int W,int H,u8 bg){u8*t=twice(s,w,h,bg),*u=twice(t,2*w,2*h,bg),*o=malloc((size_t)(W*H)+1);
    for(int y=0;y<H;y++)for(int x=0;x<W;x++)o[y*W+x]=u[(2*y+1)*2*h/H*4*w+(2*x+1)*2*w/W];
    free(t);free(u);return o;}
static int sc(int v,float k){return (int)lroundf((float)v*k);}
// .FNT: height, unknown, baseline (signed), first character, 16-bit offsets to {width, bits without padding}
static u32 big_fnt(u32 f,float k){const u8*s=G(f);int h=s[0],first=s[3],n=256-first,H=sc(h,k);if(!h||H>255)return 0;
    u8*o=calloc(1,65536+64);u32 at=4+2*(u32)n;o[0]=(u8)H;o[1]=s[1];o[2]=(u8)(s8)sc((s8)s[2],k);o[3]=(u8)first;
    for(int i=0;i<n;i++){u32 g=R16(s,4+2*(u32)i);if(!g)continue;int w=s[g],W=sc(w,k);if(W>255)W=255;u32 nb=(u32)(W*H+7)/8;if(at+1+nb>65535){free(o);return 0;}
        W16(o,4+2*(u32)i,(u16)at);o[at++]=(u8)W;if(!w)continue;
        u8*a=malloc((size_t)(w*h));for(int b=0;b<w*h;b++)a[b]=s[g+1+(u32)b/8]>>(7-b%8)&1;
        u8*z=resize(a,w,h,W,H,0);for(int b=0;b<W*H;b++)if(z[b])o[at+(u32)b/8]|=(u8)(128>>b%8);
        at+=nb;free(a);free(z);}
    u32 r=galloc(at);memcpy(G(r),o,at);free(o);return r;}
// Picture font: {..., +0xc: sequence}. Sequence: 16-bit count, at 0x28 {frame, duration} for each character. Frame: 16-bit
// width, height, x and y offset; transparent color, compression, number of parts; at 0x10 the pixels.
static bool frame_ok(u32 f){return mem_ok(f,24)&&!R8(g_mem,f+10);}
static u8*pixels(u32 f,int w,int h){u32 d=L32(f+16);u8 bg=R8(g_mem,f+8),*o=malloc((size_t)(w*h)+1);memset(o,bg,(size_t)(w*h));
    if(!R8(g_mem,f+9)){if(mem_ok(d,(u32)(w*h)))memcpy(o,G(d),(size_t)(w*h));return o;}
    for(int y=0;y<h;y++){if(!mem_ok(d,2))break;u32 n=R16(g_mem,d),p=d+2,e=p+n;if(!mem_ok(d,n+2))break;int x=0;d=e;
        while(p<e&&x<w){u8 m=R8(g_mem,p++);int c;if(m&1)x+=m>>1;else if(m&2){c=(m>>2)+1;u8 v=R8(g_mem,p++);while(c--&&x<w)o[y*w+x++]=v;}else{c=(m>>2)+1;while(c--&&x<w)o[y*w+x++]=R8(g_mem,p++);}}}
    return o;}
// One character of a picture font, for the scaling window. The caller frees the pixels.
int font_glyph(u32 font,u8 c,int*w,int*h,int*dy,u8**px,u8*bg){u32 s=mem_ok(font,16)?L32(font+12):0;if(!s||!mem_ok(s,0x28)||c>=R16(g_mem,s)||!mem_ok(s+0x28+8*(u32)c,4))return 0;u32 f=L32(s+0x28+8*(u32)c);if(!f||!frame_ok(f))return 0;
    *w=R16(g_mem,f);*h=R16(g_mem,f+2);*dy=(s16)R16(g_mem,f+6);*bg=R8(g_mem,f+8);if(!*w||!*h||*w>200||*h>200)return 0;*px=pixels(f,*w,*h);return 1;}
u32 menu_font(void){u32 g=mem_ok(GUI,4)?L32(GUI):0;return g&&mem_ok(g+0x14,4)?L32(g+0x14):0;}
static u32 big_gaf(u32 font,float k){u32 s=mem_ok(font,16)?L32(font+12):0;if(!s||!mem_ok(s,0x28))return 0;int n=R16(g_mem,s);if(n<1||n>256||!mem_ok(s,0x28+8*(u32)n))return 0;
    for(int i=0;i<n;i++){u32 f=L32(s+0x28+8*(u32)i);if(f&&!frame_ok(f))return 0;}
    u32 nf=galloc(16),ns=galloc(0x28+8*(u32)n);memcpy(G(nf),G(font),12);P32(nf+12,ns);memcpy(G(ns),G(s),0x28+8*(size_t)n);
    for(int i=0;i<n;i++){u32 f=L32(s+0x28+8*(u32)i);if(!f)continue;int w=R16(g_mem,f),h=R16(g_mem,f+2),W=sc(w,k),H=sc(h,k);if(!w||!h||w>200||h>200)continue;
        u8 bg=R8(g_mem,f+8),*a=pixels(f,w,h),*z=resize(a,w,h,W,H,bg);u32 g=galloc(24+(u32)(W*H));memcpy(G(g),G(f),24);W16(g_mem,g,(u16)W);W16(g_mem,g+2,(u16)H);
        W16(g_mem,g+4,(u16)sc((s16)R16(g_mem,f+4),k));W16(g_mem,g+6,(u16)sc((s16)R16(g_mem,f+6),k));W8(g_mem,g+9,0);P32(g+16,g+24);memcpy(G(g+24),z,(size_t)(W*H));P32(ns+0x28+8*(u32)i,g);free(a);free(z);}
    return nf;}
// Enlarged copies, made once for each font and size.
static struct{u32 from,to,pc;}made[48];static u32 nmade;
static u32 big(u32 f,float k,bool gaf){u32 pc=(u32)sc(100,k);for(u32 i=0;i<nmade;i++)if(made[i].from==f&&made[i].pc==pc)return made[i].to;
    if(nmade==48)return f;u32 r=gaf?big_gaf(f,k):big_fnt(f,k);LOG("text: %s font at %u%%%s",gaf?"chat":"line",pc,r?"":" failed");made[nmade].from=f;made[nmade].pc=pc;made[nmade++].to=r?r:f;return r?r:f;}
// These functions of the game are marked as patched, so that calls to them arrive here through rt_patched.
static const u32 hook[]={CHAT,LOGO,TEXT,LOAD,SAVE};enum{NH=sizeof hook/sizeof*hook};
static Fn hf[NH];static u32 hn[NH];static GuestModule*hm;
void text_init(void){if(!hm){hm=mod_named("totala");if(!hm||!hm->ov)return;for(u32 i=0;i<NH;i++)for(u32 k=0;k<hm->nfn;k++)if(hm->fn[k].addr==hook[i]){hf[i]=hm->fn[k].fn;hn[i]=k;}}
    if(hm->ov)for(u32 i=0;i<NH;i++)if(hf[i]&&!hm->ov[hn[i]])hm->ov[hn[i]]=2;}
bool text_hook(CPU*c,u32 a){u32 i=0;while(i<NH&&hook[i]!=a)i++;if(i==NH||hm->ov[hn[i]]!=2)return false; // 1: patched by a DLL
    float k=chat_scale();u32 g=L32(GAME),gui=L32(GUI),of=0,op=0;bool on=false,saving=false;static bool loading;static u32 cw,ch;int dy=sc(32,k)-32;
    if(a==LOAD){bool all=true;for(u32 j=0;j<NH;j++)if(hook[j]==SAVE&&(!hf[j]||hm->ov[hn[j]]!=2))all=false;
        cw=g?L32(g+WIDE):0;ch=g?L32(g+WIDE+4):0;lay=(Layout){false,(int)cw,(int)ch,(int)cw,(int)ch,1,1,1};if(all&&cw)lay=layout_for((int)cw,(int)ch);if(lay.on){P32(g+WIDE,(u32)lay.gw);P32(g+WIDE+4,(u32)lay.gh);loading=true;}}
    else if(a==SAVE){if(loading&&L32(g+WIDE)==(u32)lay.gw&&L32(g+WIDE+4)==(u32)lay.gh){saving=true;P32(g+WIDE,cw);P32(g+WIDE+4,ch);}}
    else if(a==CHAT){lastchat=now_ms();if(k>1&&g&&gui){on=inchat=true;op=L32(g+FNT);of=L32(gui+0x14);if(op)P32(g+FNT,big(op,k,false));if(of)P32(gui+0x14,big(of,k,true));}}
    else if(inchat&&a==TEXT)P32(c->esp+16,A(3)+(u32)dy);
    else if(inchat&&a==LOGO){u32 r=A(2);P32(r+4,L32(r+4)+(u32)dy);P32(r+12,L32(r+12)+(u32)dy);}
    hm->ov[hn[i]]=0;hf[i](c);hm->ov[hn[i]]=2;
    if(saving){P32(g+WIDE,(u32)lay.gw);P32(g+WIDE+4,(u32)lay.gh);}
    if(a==LOAD&&loading){loading=false;if(L32(g+WIDE)==(u32)lay.gw&&L32(g+WIDE+4)==(u32)lay.gh){P32(g+WIDE,cw);P32(g+WIDE+4,ch);}}
    if(on){inchat=false;P32(g+FNT,op);P32(gui+0x14,of);}
    return true;}
