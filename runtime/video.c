// user32, gdi32 and DirectDraw on top of an SDL3 window.
#include "rt.h"
#define U(n,a) HLE("USER32",n,a)
#define D(n,a) HLE("GDI32",n,a)
static SDL_Window*win;static SDL_Renderer*ren;static SDL_Texture*tex;static int tw,th,modew=640,modeh=480,modebpp=8;
static Layout lay={false,640,480,640,480,1,1,1};static bool split;static float pw=128; // see pointed
static int mx=320,my=240;static u8 keyst[256],keyhit[256];static bool active=true;
// ---- windows
typedef struct{u32 h,proc,style,ex,parent,inst,id,user;int x,y,w,hh;bool vis;char cls[64],title[128];}Wnd;
static Wnd wnds[64];static int nw;static u32 mainwnd,focus;
static struct{char name[64];u32 proc;}classes[32];static int ncls;
static Wnd*wget(u32 h){return h>=0x100&&h<0x100+(u32)nw&&wnds[h-0x100].h?&wnds[h-0x100]:0;}
typedef struct{u32 h,m,w,l,t;int x,y;}Msg;static Msg mq[1024];static u32 qh,qt;static bool quitting;static u32 quitcode;
static void post(u32 h,u32 m,u32 w,u32 l){if(qt-qh>=1024)return;mq[qt++&1023]=(Msg){h,m,w,l,now_ms(),mx,my};}
static u32 sendm(CPU*c,u32 h,u32 m,u32 w,u32 l){Wnd*o=wget(h);return o&&o->proc?call_guest(c,o->proc,4,h,m,w,l):0;}
static struct{u32 h,id,ms,next,proc;}timers[16];
static u32 vk(SDL_Keycode s){if(s>='a'&&s<='z')return (u32)s-32;if(s>='0'&&s<='9')return (u32)s;if(s>=SDLK_F1&&s<=SDLK_F12)return 0x70+(u32)(s-SDLK_F1);
    switch(s){case SDLK_RETURN:case SDLK_KP_ENTER:return 13;case SDLK_ESCAPE:return 27;case SDLK_BACKSPACE:return 8;case SDLK_TAB:return 9;case SDLK_SPACE:return 32;case SDLK_LEFT:return 37;case SDLK_UP:return 38;case SDLK_RIGHT:return 39;case SDLK_DOWN:return 40;
    case SDLK_LSHIFT:case SDLK_RSHIFT:return 16;case SDLK_LCTRL:case SDLK_RCTRL:return 17;case SDLK_LALT:case SDLK_RALT:return 18;case SDLK_PAUSE:return 19;case SDLK_CAPSLOCK:return 20;case SDLK_PAGEUP:return 33;case SDLK_PAGEDOWN:return 34;case SDLK_END:return 35;case SDLK_HOME:return 36;case SDLK_INSERT:return 45;case SDLK_DELETE:return 46;
    case SDLK_SEMICOLON:return 186;case SDLK_EQUALS:return 187;case SDLK_COMMA:return 188;case SDLK_MINUS:return 189;case SDLK_PERIOD:return 190;case SDLK_SLASH:return 191;case SDLK_GRAVE:return 192;case SDLK_LEFTBRACKET:return 219;case SDLK_BACKSLASH:return 220;case SDLK_RIGHTBRACKET:return 221;case SDLK_APOSTROPHE:return 222;
    case SDLK_KP_0:return 96;case SDLK_KP_MULTIPLY:return 106;case SDLK_KP_PLUS:return 107;case SDLK_KP_MINUS:return 109;case SDLK_KP_PERIOD:return 110;case SDLK_KP_DIVIDE:return 111;case SDLK_PRINTSCREEN:return 44;case SDLK_NUMLOCKCLEAR:return 144;}
    if(s>=SDLK_KP_1&&s<=SDLK_KP_9)return 97+(u32)(s-SDLK_KP_1);return 0;}
static u32 btns(void){return (keyst[1]?1u:0)|(keyst[2]?2u:0)|(keyst[4]?16u:0)|(keyst[16]?4u:0)|(keyst[17]?8u:0);}
static void mouse(int b,bool down,bool dbl){static const u32 v[4]={0,1,4,2},m[4]={0,0x201,0x207,0x204};if(b<1||b>3)return;keyst[v[b]]=down;if(down)keyhit[v[b]]=1;post(mainwnd,m[b]+(down?(dbl?2:0):1),btns(),((u32)my<<16)|(u16)mx);}
// A button press or release: for the port's own window, a key, or the game's. What went down in the window is not let go in the game.
static void click(int b,bool down,bool dbl){static u32 mine;u32 bit=1u<<(b&31);if(ui_on&&down){mine|=bit;ui_click(b,true);return;}if(!down&&mine&bit){mine&=~bit;if(ui_on)ui_click(b,false);return;}if(!keymap_mouse(b,down))mouse(b,down,dbl);}
static void key(u32 v,bool down,bool rep,u32 sc){if(!v)return;if(ui_on&&down){if(!rep||(v>=37&&v<=40))ui_key(v);return;}if(ui_on)ui_keyup(v);bool alt=keyst[18]||v==18;keyst[v]=down;if(down)keyhit[v]=1;u32 l=1|(sc<<16)|(down?(rep?0x40000000u:0):0xC0000000u)|(alt?0x20000000u:0);post(mainwnd,(alt&&v!=18?0x104:0x100)+(down?0:1),v,l);}
// Ctrl+S (or Cmd+S) in the menus opens the scaling window. While a battle is being loaded its sizes must not change.
static bool scaling(void){u32 g=L32(0x511de8);if(ui_on||lay.on||text_ingame()||!g||!mem_ok(g+0x391f5,4)||L32(g+0x391f5)==0x497f40)return false;ui_open((int)L32(g+0x37f1b),(int)L32(g+0x37f1f));ui_moved(mx,my);return true;}
// Ctrl+M (or Cmd+M) opens the mouse button window, in battles too: the game goes on behind it.
static int atx,aty; // where the pointer is on the shown picture
static bool mousemenu(void){u32 g=L32(0x511de8);if(ui_on||!g||!mem_ok(g+0x391f5,4)||L32(g+0x391f5)==0x497f40)return false;if(!ui_open_mouse())return false;keymap_letgo();ui_moved(atx,aty);return true;}
// A key press made by keymap.c, with the character message that typing it would give.
void win_key(u32 v,bool down,bool rep){key(v,down,rep,0);if(!down)return;u32 ch=0;bool sh=keyst[16],ct=keyst[17];
    if(v>='A'&&v<='Z')ch=ct?v-64:sh?v:v+32;else if(v==13||v==27||v==8||v==9)ch=v;else if(ct)return;else if(v==32||(v>='0'&&v<='9'&&!sh))ch=v;else if(v==107)ch='+';else if(v==109)ch='-';
    if(ch)post(mainwnd,keyst[18]?0x106:0x102,ch,1);}
// A battle's picture (see textscale.c): the side panel and the map, each magnified. split is set once the battle is on the screen;
// before that the whole picture is fitted in. A position in the picture becomes the game's own; while a button is held, the side
// it was pressed on counts.
static SDL_FRect fit(void){float f=(float)lay.w/(float)lay.gw,g=(float)lay.h/(float)lay.gh;if(g<f)f=g;SDL_FRect r={((float)lay.w-(float)lay.gw*f)/2,((float)lay.h-(float)lay.gh*f)/2,(float)lay.gw*f,(float)lay.gh*f};return r;}
static SDL_FRect onmap(float x,float y,float w,float h){SDL_FRect r={pw+(x-128)*lay.ux,y*lay.uy,w*lay.ux,h*lay.uy};return r;}
static bool in(const SDL_FRect*r,float x,float y){return x>=r->x&&x<r->x+r->w&&y>=r->y&&y<r->y+r->h;}
static void moved(int x,int y);
// The game's open windows, topmost first: next one, then a list of controls, the first of which has the window's position and
// size. Some start in the panel and reach past it (options, save). Those are magnified with it, from the same corner. Windows
// on top of them are shown as they are. Returns the windows that matter, topmost first.
typedef struct{int x,y,w,h;bool big;}Box;
static int boxes(Box*b,int max){int n=0,last=0;u32 g=L32(0x511de8),q=g&&mem_ok(g+0x531,4)?L32(g+0x531):0;
    for(int i=0;q&&i<16&&n<max&&mem_ok(q,8);i++,q=L32(q)){u32 c=L32(q+4);if(!c||!mem_ok(c,0x1b))break;
        Box v={(s16)R16(g_mem,c+0x13),(s16)R16(g_mem,c+0x15),(s16)R16(g_mem,c+0x17),(s16)R16(g_mem,c+0x19),false};if(v.w<=0||v.h<=0||v.y<0)continue;
        v.big=v.x>=0&&v.x<128&&v.x+v.w>128&&(float)(v.x+v.w)*lay.p<=(float)lay.w&&(float)(v.y+v.h)*lay.p<=(float)lay.h;b[n++]=v;if(v.big)last=n;}
    return last;}
static bool inpanel(float x,float y){if(x<pw)return true;Box b[16];int n=boxes(b,16);
    for(int i=0;i<n;i++){Box v=b[i];SDL_FRect a=onmap((float)v.x,(float)v.y,(float)v.w,(float)v.h),m={(float)v.x*lay.p,(float)v.y*lay.p,(float)v.w*lay.p,(float)v.h*lay.p};if(!v.big){if(in(&a,x,y))return false;}else if(in(&a,x,y)||in(&m,x,y))return true;}
    return false;}
static void pointed(int px,int py){static bool panel;atx=px;aty=py;if(ui_on){ui_moved(px,py);return;}if(!lay.on){moved(px,py);return;}float x=(float)px+.5f,y=(float)py+.5f;
    if(!split){SDL_FRect f=fit();moved((int)((x-f.x)*(float)lay.gw/f.w),(int)((y-f.y)*(float)lay.gh/f.h));return;}
    if(!(keyst[1]||keyst[2]||keyst[4]))panel=inpanel(x,y);if(panel){moved((int)(x/lay.p),(int)(y/lay.p));return;}
    // the outermost pixels stay the outermost ones, for scrolling at the edge
    int gx=x>=pw?128+(int)((x-pw)/lay.ux):px<2?0:128,gy=(int)(y/lay.uy);moved(px>=lay.w-1?lay.gw-1:gx,py>=lay.h-1?lay.gh-1:gy);}
static void moved(int x,int y){if(x<0)x=0;if(y<0)y=0;if(x>=modew)x=modew-1;if(y>=modeh)y=modeh-1;mx=x;my=y;post(mainwnd,0x200,btns(),((u32)my<<16)|(u16)mx);}

// ---- scripted input, for unattended tests: TA_SCRIPT=file with "<ms> move|click|rclick|down|up|key|text|shot|quit args"
typedef struct{u32 t;char op[12],arg[200];}Step;static Step*script;static int ns,sp_;static u32*lastpix;static int lpw,lph;
static void shot(const char*f);
static void keydown(SDL_Keycode k,SDL_Keymod mod,bool rep,u32 sc){if(k==SDLK_RETURN&&(mod&SDL_KMOD_ALT)){if(!rep)SDL_SetWindowFullscreen(win,!(SDL_GetWindowFlags(win)&SDL_WINDOW_FULLSCREEN));return;}
        if(k==SDLK_P&&(mod&SDL_KMOD_GUI)&&!ui_on&&(rep||keymap_cmd_p()))return;
        if(k==SDLK_S&&(mod&(SDL_KMOD_CTRL|SDL_KMOD_GUI))&&scaling())return;
        if(k==SDLK_M&&(mod&(SDL_KMOD_CTRL|SDL_KMOD_GUI))&&!rep&&mousemenu())return;
        if(ui_on){if(!(mod&SDL_KMOD_GUI))key(vk(k),true,rep,sc);return;}
        key(vk(k),true,rep,sc);
        {u32 v=vk(k);if(v==13||v==27||v==8||v==9)post(mainwnd,0x102,v,1);else if((mod&SDL_KMOD_CTRL)&&v>='A'&&v<='Z')post(mainwnd,0x102,v-64,1);}}
static void shot(const char*f);
static void run_script(void){static bool init;if(!init){init=true;const char*p=getenv("TA_SCRIPT");FILE*f=p?fopen(p,"r"):0;char l[300];while(f&&fgets(l,sizeof l,f)){Step s={0};if(sscanf(l,"%u %11s %199[^\r\n]",&s.t,s.op,s.arg)<2)continue;script=realloc(script,sizeof(Step)*(size_t)(ns+1));script[ns++]=s;}if(f)fclose(f);}
    while(sp_<ns&&script[sp_].t<=now_ms()){Step*s=&script[sp_++];int x=mx,y=my;sscanf(s->arg,"%d %d",&x,&y);
        if(!strcmp(s->op,"move"))pointed(x,y);else if(!strcmp(s->op,"down")){pointed(x,y);click(1,true,false);}else if(!strcmp(s->op,"up")){pointed(x,y);click(1,false,false);}
        else if(!strcmp(s->op,"rdown")){pointed(x,y);click(3,true,false);}else if(!strcmp(s->op,"rup")){pointed(x,y);click(3,false,false);}
        else if(!strcmp(s->op,"key")){bool was=ui_on;key((u32)x,true,false,0);if(!was&&(x==13||x==27||x==8))post(mainwnd,0x102,(u32)x,1);key((u32)x,false,false,0);}else if(!strcmp(s->op,"text")){for(char*p=s->arg;*p;p++)post(mainwnd,0x102,(u8)*p,1);}
        else if(!strcmp(s->op,"btn"))click(x,y!=0,false);else if(!strcmp(s->op,"hold"))key((u32)x,true,false,0);else if(!strcmp(s->op,"let"))key((u32)x,false,false,0);else if(!strcmp(s->op,"cmdp"))keymap_cmd_p();else if(!strcmp(s->op,"ctrl"))keydown((SDL_Keycode)x,SDL_KMOD_LCTRL,false,0);else if(!strcmp(s->op,"shot"))shot(s->arg);else if(!strcmp(s->op,"quit")){extern void rt_exit(u32);LOG("script finished");rt_exit(0);}}}
void win_post(u32 h,u32 m,u32 w,u32 l){post(h,m,w,l);}
void music_poll(void);
static bool dirty;
void win_pump(CPU*c){(void)c;if(!on_main())return;text_init();if(ui_on)dirty=true;win_flush();music_poll();run_script();keymap_poll();SDL_Event e;while(SDL_PollEvent(&e)){
    if(ns&&e.type>=SDL_EVENT_KEY_DOWN&&e.type<SDL_EVENT_JOYSTICK_AXIS_MOTION)continue;
    if(e.type>=SDL_EVENT_WINDOW_FIRST&&e.type<=SDL_EVENT_WINDOW_LAST)dirty=true;
    if(ren)SDL_ConvertEventToRenderCoordinates(ren,&e); // from window positions to the game's own pixels
    switch(e.type){
    case SDL_EVENT_QUIT:post(mainwnd,0x10,0,0);break;
    case SDL_EVENT_MOUSE_MOTION:pointed((int)floorf(e.motion.x),(int)floorf(e.motion.y));break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:pointed((int)floorf(e.button.x),(int)floorf(e.button.y));click(e.button.button,true,e.button.clicks==2);break;
    case SDL_EVENT_MOUSE_BUTTON_UP:pointed((int)floorf(e.button.x),(int)floorf(e.button.y));click(e.button.button,false,false);break;
    case SDL_EVENT_MOUSE_WHEEL:{static float part;part+=e.wheel.y;int n=(int)part;part-=(float)n;if(n)post(mainwnd,0x20a,(u32)(n*120)<<16,((u32)my<<16)|(u16)mx);}break; // touchpads scroll by fractions
    case SDL_EVENT_KEY_DOWN:keydown(e.key.key,e.key.mod,e.key.repeat,e.key.scancode);break;
    case SDL_EVENT_KEY_UP:key(vk(e.key.key),false,false,e.key.scancode);break;
    case SDL_EVENT_TEXT_INPUT:if(!ui_on&&!(SDL_GetModState()&(SDL_KMOD_CTRL|SDL_KMOD_GUI)))for(const char*p=e.text.text;*p;p++)if((u8)*p<128)post(mainwnd,(SDL_GetModState()&SDL_KMOD_ALT)?0x106:0x102,(u8)*p,1);break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:memset(keyst,0,256);keymap_reset();ui_reset();break;}}
    u32 t=now_ms();for(int i=0;i<16;i++)if(timers[i].ms&&(s32)(t-timers[i].next)>=0){timers[i].next=t+timers[i].ms;post(timers[i].h,0x113,timers[i].id,timers[i].proc);}}

U(RegisterClassA,1){u32 p=A(0);if(ncls<32){u32 n=L32(p+36);snprintf(classes[ncls].name,64,"%s",n>0xffff?GS(n):"atom");classes[ncls++].proc=L32(p+4);}return 0xC000+(u32)ncls;}
U(CreateWindowExA,12){if(nw==64)return 0;Wnd*w=&wnds[nw];memset(w,0,sizeof*w);w->h=0x100+(u32)nw++;u32 cl=A(1);snprintf(w->cls,64,"%s",cl>0xffff?GS(cl):"atom");if(A(2))snprintf(w->title,128,"%s",GS(A(2)));
    for(int i=0;i<ncls;i++)if(!SDL_strcasecmp(classes[i].name,w->cls)||(cl<=0xffff&&cl==0xC001+(u32)i))w->proc=classes[i].proc;
    w->ex=A(0);w->style=A(3);w->x=(s32)A(4)==INT32_MIN?0:(int)A(4);w->y=(s32)A(5)==INT32_MIN?0:(int)A(5);w->w=(int)A(6);w->hh=(int)A(7);if(w->w<=0||w->w>16384)w->w=640;if(w->hh<=0||w->hh>16384)w->hh=480;w->parent=A(8);w->id=A(9);w->inst=A(10);
    LOG("window '%s' class '%s' %dx%d",w->title,w->cls,w->w,w->hh);if(!mainwnd&&!w->parent)mainwnd=focus=w->h;
    u32 cs=galloc(48),h=w->h;P32(cs,A(11));P32(cs+4,A(10));P32(cs+8,A(9));P32(cs+12,A(8));P32(cs+16,(u32)w->hh);P32(cs+20,(u32)w->w);P32(cs+24,(u32)w->y);P32(cs+28,(u32)w->x);P32(cs+32,A(3));P32(cs+36,A(2));P32(cs+40,A(1));P32(cs+44,A(0));
    sendm(c,h,0x81,0,cs);if(sendm(c,h,1,0,cs)==~0u){w->h=0;gfree(cs);return 0;}gfree(cs);if(A(3)&0x10000000)w->vis=true;
    if(h==mainwnd){sendm(c,h,0x1c,1,0);sendm(c,h,6,1,0);sendm(c,h,7,0,0);}return h;}
U(DestroyWindow,1){Wnd*w=wget(A(0));if(!w)return 0;sendm(c,A(0),2,0,0);w->h=0;if(mainwnd==A(0))mainwnd=0;return 1;}
U(DefWindowProcA,4){switch(A(1)){case 0x81:return 1;case 0x10:{u32 h=A(0);Wnd*w=wget(h);if(w){sendm(c,h,2,0,0);w->h=0;}return 0;}case 0x14:return 1;case 0x20:return 1;}return 0;}
static void putmsg(u32 p,Msg*m){P32(p,m->h);P32(p+4,m->m);P32(p+8,m->w);P32(p+12,m->l);P32(p+16,m->t);P32(p+20,(u32)m->x);P32(p+24,(u32)m->y);}
static bool nextmsg(u32 p,u32 lo,u32 hi,bool rm){for(u32 i=qh;i!=qt;i++){Msg m=mq[i&1023];if((lo||hi)&&(m.m<lo||m.m>hi))continue;putmsg(p,&m);if(rm){for(u32 j=i;j!=qh;j--)mq[j&1023]=mq[(j-1)&1023];qh++;}return true;}
    if(quitting){Msg m={0,0x12,quitcode,0,now_ms(),mx,my};putmsg(p,&m);if(rm)quitting=false;return true;}return false;}
bool win_queued(void){return qh!=qt||quitting;}
// The game polls in a tight loop; when idle, give the core back for a millisecond at a time.
U(PeekMessageA,5){static u32 last;gil_yield();win_pump(c);bool r=nextmsg(A(0),A(2),A(3),A(4)&1);if(!r&&on_main()&&now_ms()!=last){win_flush();gil_unlock();SDL_Delay(1);gil_lock();last=now_ms();}return r;}
U(GetMessageA,4){for(;;){win_pump(c);if(nextmsg(A(0),A(2),A(3),true))return L32(A(0)+4)!=0x12;gil_unlock();SDL_Delay(2);gil_lock();}}
U(TranslateMessage,1){return 1;}
U(DispatchMessageA,1){u32 p=A(0);if(L32(p+4)==0x113&&L32(p+12))return call_guest(c,L32(p+12),4,L32(p),0x113,L32(p+8),now_ms());return sendm(c,L32(p),L32(p+4),L32(p+8),L32(p+12));}
U(PostMessageA,4){post(A(0),A(1),A(2),A(3));return 1;}
U(SendMessageA,4){return sendm(c,A(0),A(1),A(2),A(3));}
U(PostQuitMessage,1){quitting=true;quitcode=A(0);return 0;}
U(IsDialogMessageA,2){return 0;}
U(SetTimer,4){for(int i=0;i<16;i++)if(!timers[i].ms||(timers[i].h==A(0)&&timers[i].id==A(1))){timers[i].h=A(0);timers[i].id=A(1)?A(1):(u32)i+100;timers[i].ms=A(2)?A(2):1;timers[i].next=now_ms()+timers[i].ms;timers[i].proc=A(3);return timers[i].id;}return 0;}
U(KillTimer,2){for(int i=0;i<16;i++)if(timers[i].h==A(0)&&timers[i].id==A(1))timers[i].ms=0;return 1;}
U(ShowWindow,2){Wnd*w=wget(A(0));if(!w)return 0;bool o=w->vis;w->vis=A(1)!=0;if(w->vis&&!o)sendm(c,A(0),5,0,((u32)w->hh<<16)|(u32)w->w);return o;}
U(UpdateWindow,1){sendm(c,A(0),15,0,0);return 1;}
U(SetWindowPos,7){Wnd*w=wget(A(0));if(w){u32 f=A(6);if(!(f&2)){w->x=(int)A(2);w->y=(int)A(3);}if(!(f&1)){w->w=(int)A(4);w->hh=(int)A(5);}}return 1;}
static void rect(u32 p,int l,int t,int r,int b){P32(p,(u32)l);P32(p+4,(u32)t);P32(p+8,(u32)r);P32(p+12,(u32)b);}
U(GetClientRect,2){Wnd*w=wget(A(0));if(w&&A(0)!=mainwnd)rect(A(1),0,0,w->w,w->hh);else rect(A(1),0,0,modew,modeh);return 1;}
U(GetWindowRect,2){Wnd*w=wget(A(0));if(w&&A(0)!=mainwnd)rect(A(1),w->x,w->y,w->x+w->w,w->y+w->hh);else rect(A(1),0,0,modew,modeh);return 1;}
U(GetWindowPlacement,2){u32 p=A(1);memset(G(p),0,44);P32(p,44);P32(p+8,1);rect(p+28,0,0,modew,modeh);return 1;}
U(ClientToScreen,2){return 1;}
U(OffsetRect,3){u32 p=A(0);for(u32 i=0;i<4;i++)P32(p+4*i,L32(p+4*i)+(i&1?A(2):A(1)));return 1;}
U(GetWindowLongA,2){Wnd*w=wget(A(0));if(!w)return 0;switch((s32)A(1)){case -4:return w->proc;case -6:return w->inst;case -8:return w->parent;case -12:return w->id;case -16:return w->style;case -20:return w->ex;case -21:return w->user;}return 0;}
U(SetWindowLongA,3){Wnd*w=wget(A(0));if(!w)return 0;u32*p=0;switch((s32)A(1)){case -4:p=&w->proc;break;case -16:p=&w->style;break;case -20:p=&w->ex;break;case -21:p=&w->user;break;}if(!p)return 0;u32 o=*p;*p=A(2);return o;}
U(GetFocus,0){return focus;}
U(SetFocus,1){u32 o=focus;focus=A(0);return o;}
U(SetForegroundWindow,1){return 1;}
U(GetParent,1){Wnd*w=wget(A(0));return w?w->parent:0;}
U(GetDesktopWindow,0){return 0x10;}
U(IsIconic,1){return 0;} U(IsZoomed,1){return 0;} U(IsWindowVisible,1){Wnd*w=wget(A(0));return w&&w->vis;}
U(EnableWindow,2){return 0;}
U(EnumWindows,2){return 1;}
U(GetClassNameA,3){Wnd*w=wget(A(0));if(!w||!A(2))return 0;snprintf(GS(A(1)),A(2),"%s",w->cls);return (u32)strlen(GS(A(1)));}
U(MessageBoxA,4){const char*t=A(1)?GS(A(1)):"",*h=A(2)?GS(A(2)):"";LOG("MessageBox [%s] %s",h,t);u32 ty=A(3)&15;if(on_main()&&!getenv("TA_SCRIPT")){if(ty==0)SDL_ShowSimpleMessageBox(0,h,t,win);else{SDL_MessageBoxButtonData b[2]={{SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT,1,ty==4||ty==3?"Yes":"OK"},{SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT,0,ty==4||ty==3?"No":"Cancel"}};SDL_MessageBoxData d={0,win,h,t,2,b,0};int r=0;SDL_ShowMessageBox(&d,&r);return r==1?(ty==4||ty==3?6:1):(ty==4||ty==3?7:2);}}return ty==4||ty==3?6:ty==5||ty==2?2:1;}
U(MessageBeep,1){return 1;}
U(LoadCursorA,2){return 0x6001;} U(LoadIconA,2){return 0x6002;}
U(SystemParametersInfoA,4){return 1;}
U(RegisterHotKey,4){return 1;}
U(GetSystemMetrics,1){switch(A(0)){case 0:return (u32)modew;case 1:return (u32)modeh;case 19:case 23:return 1;case 43:return 3;}return 0;}
U(GetCursorPos,1){gil_yield();P32(A(0),(u32)mx);P32(A(0)+4,(u32)my);return 1;}
U(SetCursorPos,2){mx=(int)A(0);my=(int)A(1);if(on_main()&&win&&SDL_GetMouseFocus()==win){float x,y,a=(float)mx+.5f,b=(float)my+.5f;if(lay.on&&!split){SDL_FRect f=fit();a=f.x+a*f.w/(float)lay.gw;b=f.y+b*f.h/(float)lay.gh;}else if(lay.on&&mx<128){a*=lay.p;b*=lay.p;}else if(lay.on){SDL_FRect f=onmap(a,b,0,0);a=f.x;b=f.y;}SDL_RenderCoordinatesToWindow(ren,a,b,&x,&y);SDL_WarpMouseInWindow(win,x,y);}return 1;}
U(GetAsyncKeyState,1){gil_yield();u32 k=A(0)&255;u32 r=(keyst[k]?0x8000u:0)|(keyhit[k]?1u:0);keyhit[k]=0;return r?(r&0x8000?r|0xffff0000u:r):0;}
U(GetKeyState,1){u32 k=A(0)&255;if(k==20)return (SDL_GetModState()&SDL_KMOD_CAPS)?1:0;return keyst[k]?0xffff8000u:0;}
U(IsCharAlphaA,1){u32 h=A(0)&255;return (h>='A'&&h<='Z')||(h>='a'&&h<='z')||h>=0xc0;}
U(OpenClipboard,1){return 1;} U(CloseClipboard,0){return 1;}
U(GetClipboardData,1){if(A(0)!=1||!on_main())return 0;char*t=SDL_GetClipboardText();u32 r=t&&*t?gstr(t):0;SDL_free(t);return r;}
static u32 gfmt(char*o,u32 cap,const char*f,CPU*c,u32 ap){u32 k=0;(void)c;
#define PC(x) do{if(k+1<cap)o[k++]=(char)(x);}while(0)
    for(;*f;f++){if(*f!='%'){PC(*f);continue;}if(*++f=='%'){PC('%');continue;}char sp[24]="%",b[600];int n=1;while(*f&&strchr("-+ 0#.123456789",*f)&&n<16)sp[n++]=*f++;while(*f=='l'||*f=='h')f++;if(!*f)break;
        u32 v=L32(ap);ap+=4;if(*f=='s'){sp[n++]='s';sp[n]=0;snprintf(b,sizeof b,sp,v?GS(v):"(null)");}else if(*f=='c'){b[0]=(char)v;b[1]=0;}else{sp[n++]=*f=='i'?'d':*f=='p'?'x':*f;sp[n]=0;if(!strchr("duxXo",sp[n-1]))continue;snprintf(b,sizeof b,sp,v);}
        for(char*p=b;*p;p++)PC(*p);}
    o[k]=0;return k;}
U(wsprintfA,-1){return gfmt(GS(A(0)),1024,GS(A(1)),c,c->esp+12);}
U(DialogBoxIndirectParamA,5){LOG("dialog box requested: skipped");return ~0u;} U(CreateDialogIndirectParamA,5){LOG("dialog requested: skipped");return 0;}
U(GetDlgItem,2){return 0;} U(GetDlgItemTextA,4){if(A(3))W8(g_mem,A(2),0);return 0;} U(SetDlgItemTextA,3){return 0;} U(SendDlgItemMessageA,5){return 0;} U(CheckDlgButton,3){return 0;}

// ---- presentation
#ifdef __APPLE__
// Cmd+M is also "Minimize" in the Window menu that SDL makes. The menu item stays, only its key is taken away.
#include <dlfcn.h>
static void free_cmd_m(void){void*(*m)()=dlsym(RTLD_DEFAULT,"objc_msgSend"),*(*cls)(const char*)=dlsym(RTLD_DEFAULT,"objc_getClass"),*(*sel)(const char*)=dlsym(RTLD_DEFAULT,"sel_registerName");if(!m||!cls||!sel)return;
    #define M(T,o,s,...) ((T)m)(o,sel(s),##__VA_ARGS__)
    typedef void*(*F0)(void*,void*);typedef void*(*F1)(void*,void*,void*);typedef long(*FL)(void*,void*);typedef void*(*FI)(void*,void*,long);
    void*app=cls("NSApplication")?M(F0,cls("NSApplication"),"sharedApplication"):0,*w=app?M(F0,app,"windowsMenu"):0;long n=w?M(FL,w,"numberOfItems"):0;
    for(long i=0;i<n;i++){void*it=M(FI,w,"itemAtIndex:",i),*k=M(F0,it,"keyEquivalent");const char*s=k?(const char*)M(F0,k,"UTF8String"):0;
        if(s&&!strcmp(s,"m")){void*none=M(F0,cls("NSString"),"string");M(F1,it,"setKeyEquivalent:",none);VLOG("Cmd+M taken from the Window menu");}}
    #undef M
}
#endif
static void need_window(void){if(win||!on_main())return;int s=1;SDL_Rect b;if(SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(),&b))while(modew*(s+1)<=b.w&&modeh*(s+1)<=b.h)s++;
    const char*fe=getenv("TA_FULLSCREEN");bool full=!g_window&&!(fe&&!strcmp(fe,"0")); // full screen unless --window or TA_FULLSCREEN=0
    win=SDL_CreateWindow("Total Annihilation",modew*s,modeh*s,SDL_WINDOW_RESIZABLE|(getenv("TA_HIDDEN")?SDL_WINDOW_HIDDEN:0)|(full?SDL_WINDOW_FULLSCREEN:0)|SDL_WINDOW_HIGH_PIXEL_DENSITY);
    ren=SDL_CreateRenderer(win,!strcmp(SDL_GetCurrentVideoDriver(),"dummy")?SDL_SOFTWARE_RENDERER:0);if(!ren)ren=SDL_CreateRenderer(win,SDL_SOFTWARE_RENDERER);if(!ren){LOG("no renderer: %s",SDL_GetError());return;}
    #ifdef __APPLE__
    free_cmd_m();
    #endif
    SDL_HideCursor();SDL_StartTextInput(win);int ww,wh;SDL_GetWindowSize(win,&ww,&wh);LOG("video driver %s, renderer %s, %s %dx%d",SDL_GetCurrentVideoDriver(),SDL_GetRendererName(ren),SDL_GetWindowFlags(win)&SDL_WINDOW_FULLSCREEN?"full screen":"window",ww,wh);}
typedef struct{int w,h,bpp,pitch;u32 bits,caps,pal,back,ck,clip,obj,dc;bool hasck;int refs;}Surf;
static Surf surfs[2048];static int nsurf;static u32 primary;static bool dirty;static u32 lastpres;
static Surf*S(u32 o){u32 i=o?L32(o+8):0;return i?&surfs[i]:0;}
static u32 argb[256],pal_id;
u32 palette_color(u8 i){return argb[i];}
static void loadpal(u32 pal){if(!pal)return;for(u32 i=0;i<256;i++){u32 v=L32(pal+16+4*i);argb[i]=0xff000000u|((v&255)<<16)|(v&0xff00)|((v>>16)&255);}}
// The picture, with the resource bar and the unit information bar magnified in a game. A bar has its normal size while the
// mouse is at it, so that the cursor and the map behind the larger bar can be seen.
static void grow(SDL_FRect s,SDL_FRect d){float k=d.w/s.w,l=d.h/s.h;int n=(int)ceilf((k>l?k:l)-.01f);if(n<2||n>3||(fabsf(d.w-s.w*(float)n)<.5f&&fabsf(d.h-s.h*(float)n)<.5f)){SDL_RenderTexture(ren,tex,&s,&d);return;}
    // first to the next whole size, then smoothly down, which keeps small print sharp
    static struct{SDL_Texture*t;int w,h;}big[4];int w=(int)ceilf(s.w)*n,h=(int)ceilf(s.h)*n;SDL_Texture*t=big[n].t;
    if(!t||big[n].w<w||big[n].h<h){if(t)SDL_DestroyTexture(t);if(big[n].w<w)big[n].w=w;if(big[n].h<h)big[n].h=h;t=big[n].t=SDL_CreateTexture(ren,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_TARGET,big[n].w,big[n].h);if(!t){SDL_RenderTexture(ren,tex,&s,&d);return;}SDL_SetTextureScaleMode(t,SDL_SCALEMODE_LINEAR);SDL_SetTextureBlendMode(t,SDL_BLENDMODE_NONE);}
    SDL_FRect m={0,0,s.w*(float)n,s.h*(float)n};SDL_Texture*o=SDL_GetRenderTarget(ren);SDL_SetRenderTarget(ren,t);SDL_RenderTexture(ren,tex,&s,&m);SDL_SetRenderTarget(ren,o);SDL_RenderTexture(ren,t,&m,&d);}
static void black(SDL_FRect r){SDL_SetRenderDrawColor(ren,0,0,0,255);SDL_RenderFillRect(ren,&r);}
static void side(void){const float p=lay.p;float n=ceilf((float)lay.h/p);if(n>(float)lay.gh)n=(float)lay.gh;SDL_FRect s={0,0,128,n},d={0,0,pw,n*p};grow(s,d);Box b[16];
    for(int i=boxes(b,16)-1;i>=0;i--){Box v=b[i];if(v.big){ // first cover the game's own, smaller or elsewhere
            float w=(float)(v.x+v.w-128),y=(float)v.y,h=(float)v.h;black(onmap(128,y,w,h));SDL_FRect a={128,y,w,h},m={pw,y*p,w*p,h*p};grow(a,m);}
        else{SDL_FRect a={(float)v.x,(float)v.y,(float)v.w,(float)v.h};grow(a,onmap(a.x,a.y,a.w,a.h));}}}
static void draw(void){SDL_SetRenderDrawColor(ren,0,0,0,255);SDL_RenderClear(ren);bool game=text_ingame();if(lay.on&&game)split=true;float gw=(float)lay.gw,gh=(float)lay.gh;
    if(!lay.on)SDL_RenderTexture(ren,tex,0,0);else if(!split){SDL_FRect s={0,0,gw,gh};grow(s,fit());}
    else{SDL_FRect s={128,0,gw-128,gh};grow(s,onmap(128,0,gw-128,gh));}
    float k=text_scale(lay.h),W=(float)lay.w-pw,H=32*k,n=W/k;if(n>896)n=896;if(n>gw-128)n=gw-128;
    if(game&&lay.h>=768&&k>lay.uy*1.03f)for(int i=0;i<2;i++){float y=(float)my*lay.uy;if(mx>=128&&(i?y>=(float)lay.h-H-8:y<H+8))continue;SDL_FRect s={128,i?gh-32:0,n,32},d={pw,i?(float)lay.h-H:0,n*k,H};grow(s,d);}
    if(split)side();if(ui_on)ui_draw(ren,lay.w,lay.h);}
static void present(void){Surf*s=S(primary);if(!s||!s->bits)return;need_window();if(!ren)return;
    static int lw,lh;if(!tex||tw!=s->w||th!=s->h||lw!=lay.w||lh!=lay.h){lw=lay.w;lh=lay.h;if(tex)SDL_DestroyTexture(tex);tw=s->w;th=s->h;tex=SDL_CreateTexture(ren,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,tw,th);SDL_SetTextureScaleMode(tex,SDL_SCALEMODE_NEAREST);SDL_SetRenderLogicalPresentation(ren,lw,lh,SDL_LOGICAL_PRESENTATION_LETTERBOX);lastpix=realloc(lastpix,(size_t)(tw*th*4));lpw=tw;lph=th;}
    loadpal(s->pal);for(int y=0;y<th;y++){u32*d=lastpix+y*tw;u32 a=s->bits+(u32)(y*s->pitch);if(s->bpp==8){const u8*p=G(a);for(int x=0;x<tw;x++)d[x]=argb[p[x]];}else if(s->bpp==16)for(int x=0;x<tw;x++){u32 v=R16(g_mem,a+2*(u32)x);d[x]=0xff000000u|((v>>11)*255/31<<16)|(((v>>5)&63)*255/63<<8)|((v&31)*255/31);}else for(int x=0;x<tw;x++)d[x]=0xff000000u|L32(a+4*(u32)x);}
    SDL_UpdateTexture(tex,0,lastpix,tw*4);draw();SDL_RenderPresent(ren);}
static void shot(const char*f){if(!lastpix||!ren||!tex)return;SDL_Texture*t=SDL_CreateTexture(ren,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_TARGET,lay.w,lay.h);SDL_SetRenderTarget(ren,t);draw();SDL_Surface*s=SDL_RenderReadPixels(ren,0);SDL_SetRenderTarget(ren,0);
    if(s)SDL_SaveBMP(s,f);SDL_DestroySurface(s);SDL_DestroyTexture(t);LOG("shot %s %dx%d",f,lay.w,lay.h);}
void win_flush(void){if(dirty&&on_main()&&now_ms()-lastpres>=8){dirty=false;present();lastpres=now_ms();}}
static void touch(u32 o){if(o==primary){dirty=true;win_flush();}}

// ---- DirectDraw
#define N(...) (const char*const[]){__VA_ARGS__}
static u32 vt_dd,vt_surf,vt_pal,vt_clip;
static void ddinit(void){if(vt_dd)return;
    vt_dd=hle_vtable("DD",N("QueryInterface","AddRef","Release","Compact","CreateClipper","CreatePalette","CreateSurface","DuplicateSurface","EnumDisplayModes","EnumSurfaces","FlipToGDISurface","GetCaps","GetDisplayMode","GetFourCCCodes","GetGDISurface","GetMonitorFrequency","GetScanLine","GetVerticalBlankStatus","Initialize","RestoreDisplayMode","SetCooperativeLevel","SetDisplayMode","WaitForVerticalBlank","GetAvailableVidMem"),0,24);
    vt_surf=hle_vtable("DDS",N("QueryInterface","AddRef","Release","AddAttachedSurface","AddOverlayDirtyRect","Blt","BltBatch","BltFast","DeleteAttachedSurface","EnumAttachedSurfaces","EnumOverlayZOrders","Flip","GetAttachedSurface","GetBltStatus","GetCaps","GetClipper","GetColorKey","GetDC","GetFlipStatus","GetOverlayPosition","GetPalette","GetPixelFormat","GetSurfaceDesc","Initialize","IsLost","Lock","ReleaseDC","Restore","SetClipper","SetColorKey","SetOverlayPosition","SetPalette","Unlock","UpdateOverlay","UpdateOverlayDisplay","UpdateOverlayZOrder"),0,36);
    vt_pal=hle_vtable("DDP",N("QueryInterface","AddRef","Release","GetCaps","GetEntries","Initialize","SetEntries"),0,7);
    vt_clip=hle_vtable("DDC",N("QueryInterface","AddRef","Release","GetClipList","GetHWnd","Initialize","IsClipListChanged","SetClipList","SetHWnd"),0,9);}
HLE("DDRAW",DirectDrawCreate,3){ddinit();P32(A(1),com_new(vt_dd,0));return 0;}
COM(DD,QueryInterface,3){P32(A(2),A(0));P32(A(0)+4,L32(A(0)+4)+1);return 0;}
COM(DD,AddRef,1){u32 r=L32(A(0)+4)+1;P32(A(0)+4,r);return r;}
COM(DD,Release,1){u32 r=L32(A(0)+4);if(r)P32(A(0)+4,--r);return r;}
COM(DD,Compact,1){return 0;}
COM(DD,CreateClipper,4){P32(A(2),com_new(vt_clip,16));return 0;}
COM(DD,CreatePalette,5){u32 p=com_new(vt_pal,1024);memcpy(G(p+16),G(A(2)),(A(1)&4)?1024:64);P32(A(3),p);return 0;}
static void descout(Surf*s,u32 d){u32 sz=L32(d);memset(G(d),0,sz>108?108:sz);P32(d,sz);P32(d+4,0x100f);P32(d+8,(u32)s->h);P32(d+12,(u32)s->w);P32(d+16,(u32)s->pitch);P32(d+36,s->bits);P32(d+72,32);
    P32(d+76,s->bpp==8?0x60:0x40);P32(d+84,(u32)s->bpp);if(s->bpp==16){P32(d+88,0xf800);P32(d+92,0x7e0);P32(d+96,31);}else if(s->bpp>16){P32(d+88,0xff0000);P32(d+92,0xff00);P32(d+96,255);}P32(d+104,s->caps);}
static u32 mksurf(int w,int h,int bpp,u32 caps){int i;for(i=1;i<nsurf&&surfs[i].refs;i++);if(i>=nsurf){if(i==2048)return 0;nsurf=i+1;}Surf*s=&surfs[i];memset(s,0,sizeof*s);s->w=w;s->h=h;s->bpp=bpp;s->pitch=(w*bpp/8+7)&~7;s->bits=galloc((u32)(s->pitch*h)+64);if(!s->bits)return 0;s->caps=caps;s->refs=1;u32 o=com_new(vt_surf,0);P32(o+8,(u32)i);s->obj=o;return o;}
COM(DD,CreateSurface,4){u32 d=A(1),f=L32(d+4),caps=(f&1)?L32(d+104):0x40;int w=(f&4)?(int)L32(d+12):modew,h=(f&2)?(int)L32(d+8):modeh,bpp=(f&0x1000)&&L32(d+84)?(int)L32(d+84):modebpp;if(caps&0x200){w=modew;h=modeh;bpp=modebpp;}
    u32 o=mksurf(w,h,bpp,caps|((caps&0x200)?0x8000000|0x10000000|0x4000:(caps&0x800)?0:0x10000000|0x4000));if(!o)return 0x8007000e;VLOG("surface %dx%dx%d caps %x",w,h,bpp,caps);if(caps&0x200)primary=o;
    if((f&0x20)&&L32(d+20)){u32 b=mksurf(w,h,bpp,(S(o)->caps&~0x200u)|4);S(o)->back=b;S(b)->back=o;}P32(A(2),o);return 0;}
// The usual modes, then the real pixels of every screen (on a Retina screen more than its size in points). A MacBook with a camera
// housing shows a full-screen window below it, in an area of 16:10, so that size is offered too. The game has room for 100 modes.
static u16 modes[48][2]={{640,480},{800,600},{1024,768},{1152,864},{1280,720},{1280,800},{1280,960},{1280,1024},{1366,768},{1440,900},{1600,900},{1600,1200},{1680,1050},{1920,1080},{1920,1200},{2560,1440}};
static u32 nmodes=16;
static void addmode(int w,int h){w&=~7;h&=~1;if(w<1024||h<720||w>8192||h>8192||nmodes==sizeof modes/4)return;u32 at=0;for(;at<nmodes;at++){int a=modes[at][0],b=modes[at][1];if(a==w&&b==h)return;if(a>w||(a==w&&b>h))break;}
    memmove(modes+at+1,modes+at,(nmodes++-at)*sizeof*modes);modes[at][0]=(u16)w;modes[at][1]=(u16)h;LOG("screen mode %dx%d added",w,h);}
static void addscreen(int w,int h){addmode(w,h);if(h*16>w*10&&h*16<w*10+w/2)addmode(w,w*10/16);}
static void screenmodes(void){static bool done;if(done)return;done=true;int n=0,w,h;const char*e=getenv("TA_SCREEN");if(e&&sscanf(e,"%dx%d",&w,&h)==2){addscreen(w,h);return;} // for tests: another screen's size
    SDL_DisplayID*d=SDL_GetDisplays(&n);for(int i=0;d&&i<n;i++){const SDL_DisplayMode*m=SDL_GetDesktopDisplayMode(d[i]);if(!m)continue;float k=m->pixel_density>0?m->pixel_density:1;addscreen((int)lroundf((float)m->w*k),(int)lroundf((float)m->h*k));}SDL_free(d);}
COM(DD,EnumDisplayModes,5){screenmodes();u32 cb=A(4),x=A(3);u32 d=galloc(108);for(u32 i=0;i<nmodes;i++){Surf s={.w=modes[i][0],.h=modes[i][1],.bpp=8,.pitch=modes[i][0]};P32(d,108);descout(&s,d);P32(d+4,0x4100e|8);if(!call_guest(c,cb,2,d,x))break;}gfree(d);return 0;}
COM(DD,EnumSurfaces,5){return 0;} COM(DD,FlipToGDISurface,1){return 0;}
COM(DD,GetCaps,3){for(int k=1;k<3;k++){u32 p=A(k);if(!p)continue;u32 n=L32(p);if(n<64||n>400)n=316;memset(G(p),0,n);P32(p,n);P32(p+4,0x4|0x40|0x400000|0x4000000|0x10000000);P32(p+12,0x200);P32(p+60,64<<20);P32(p+64,60<<20);}return 0;}
COM(DD,GetDisplayMode,2){Surf s={.w=modew,.h=modeh,.bpp=modebpp,.pitch=modew*modebpp/8};descout(&s,A(1));return 0;}
COM(DD,GetMonitorFrequency,2){P32(A(1),60);return 0;} COM(DD,GetScanLine,2){P32(A(1),now_ms()*30%500);return 0;} COM(DD,GetVerticalBlankStatus,2){P32(A(1),now_ms()%16<2);return 0;}
COM(DD,Initialize,2){return 0x88760005;} COM(DD,RestoreDisplayMode,1){return 0;} COM(DD,SetCooperativeLevel,3){return 0;}
static u32 setmode(int w,int h,int bpp){LOG("display mode %dx%dx%d",w,h,bpp);if(w<=0||h<=0||w>8192||h>8192||(bpp!=8&&bpp!=16&&bpp!=32))return 0x88760064;modew=w;modeh=h;modebpp=bpp;split=false;lay=layout_mode(w,h);pw=128*lay.p;if(lay.on)LOG("picture %dx%d, side panel at %d%%, map at %d%%",lay.w,lay.h,(int)(lay.p*100),(int)(lay.uy*100+.5f));if(mx>=w)mx=w-1;if(my>=h)my=h-1;return 0;}
static u32 ddver=1;
// A mode switch reaches the window as messages: the new size, and the mouse move that follows any change under the pointer. The
// Community Patch copies the match's options each time a message comes in, so a match would start with stale ones without them.
COM(DD,SetDisplayMode,4){(void)ddver;u32 w=A(1),h=A(2),b=A(3),r=setmode((int)w,(int)h,(int)b);if(!r&&mainwnd){post(mainwnd,0x7e,b,h<<16|(w&0xffff));moved(mx,my);}return r;}
COM(DD,WaitForVerticalBlank,3){win_flush();gil_unlock();SDL_Delay(1);gil_lock();return 0;}
COM(DD,GetAvailableVidMem,4){if(A(2))P32(A(2),64<<20);if(A(3))P32(A(3),60<<20);return 0;}

COM(DDS,QueryInterface,3){P32(A(2),A(0));S(A(0))->refs++;return 0;} COM(DDS,AddRef,1){return (u32)++S(A(0))->refs;}
COM(DDS,Release,1){Surf*s=S(A(0));if(!s||!s->refs)return 0;if(--s->refs)return (u32)s->refs;if(A(0)==primary){primary=0;if(s->back&&S(s->back)){Surf*b=S(s->back);gfree(b->bits);P32(s->back+8,0);memset(b,0,sizeof*b);}}gfree(s->bits);memset(s,0,sizeof*s);P32(A(0)+8,0);return 0;}
COM(DDS,AddAttachedSurface,2){S(A(0))->back=A(1);return 0;} COM(DDS,DeleteAttachedSurface,3){S(A(0))->back=0;return 0;}
static bool clipr(int*x,int*y,int*sx,int*sy,int*w,int*h,Surf*d,Surf*s){if(*x<0){*sx-=*x;*w+=*x;*x=0;}if(*y<0){*sy-=*y;*h+=*y;*y=0;}if(*sx<0){*x-=*sx;*w+=*sx;*sx=0;}if(*sy<0){*y-=*sy;*h+=*sy;*sy=0;}if(*x+*w>d->w)*w=d->w-*x;if(*y+*h>d->h)*h=d->h-*y;if(*sx+*w>s->w)*w=s->w-*sx;if(*sy+*h>s->h)*h=s->h-*sy;return *w>0&&*h>0;}
static void blit(Surf*d,int x,int y,Surf*s,int sx,int sy,int w,int h,bool key,u32 ck){if(!clipr(&x,&y,&sx,&sy,&w,&h,d,s))return;int B=d->bpp/8;for(int j=0;j<h;j++){int k=d==s&&y>sy?h-1-j:j;u32 a=d->bits+(u32)((y+k)*d->pitch+x*B),b=s->bits+(u32)((sy+k)*s->pitch+sx*B);if(!key)memmove(G(a),G(b),(size_t)(w*B));else for(int i=0;i<w;i++){if(B==1){u8 v=R8(g_mem,b+(u32)i);if(v!=(u8)ck)W8(g_mem,a+(u32)i,v);}else if(B==2){u16 v=R16(g_mem,b+2*(u32)i);if(v!=(u16)ck)W16(g_mem,a+2*(u32)i,v);}}}}
COM(DDS,Blt,6){Surf*d=S(A(0)),*s=S(A(2));u32 dr=A(1),sr=A(3),f=A(4),fx=A(5);int x=0,y=0,w=d->w,h=d->h;if(dr){x=(int)L32(dr);y=(int)L32(dr+4);w=(int)L32(dr+8)-x;h=(int)L32(dr+12)-y;}
    if(f&0x400){u32 v=L32(fx+80);if(x<0){w+=x;x=0;}if(y<0){h+=y;y=0;}if(x+w>d->w)w=d->w-x;if(y+h>d->h)h=d->h-y;for(int j=0;j<h;j++)for(int i=0;i<w;i++){u32 a=d->bits+(u32)((y+j)*d->pitch+(x+i)*d->bpp/8);if(d->bpp==8)W8(g_mem,a,(u8)v);else if(d->bpp==16)W16(g_mem,a,(u16)v);else P32(a,v);}}
    else if(s){int sx=0,sy=0,sw=s->w,sh=s->h;if(sr){sx=(int)L32(sr);sy=(int)L32(sr+4);sw=(int)L32(sr+8)-sx;sh=(int)L32(sr+12)-sy;}bool k=(f&0x8000)!=0;if(sw==w&&sh==h)blit(d,x,y,s,sx,sy,w,h,k,s->ck);
        else if(w>0&&h>0)for(int j=0;j<h;j++)for(int i=0;i<w;i++)blit(d,x+i,y+j,s,sx+i*sw/w,sy+j*sh/h,1,1,k,s->ck);}
    touch(A(0));return 0;}
COM(DDS,BltFast,6){Surf*d=S(A(0)),*s=S(A(3));int sx=0,sy=0,w=s->w,h=s->h;u32 r=A(4);if(r){sx=(int)L32(r);sy=(int)L32(r+4);w=(int)L32(r+8)-sx;h=(int)L32(r+12)-sy;}blit(d,(int)A(1),(int)A(2),s,sx,sy,w,h,A(5)&1,s->ck);touch(A(0));return 0;}
COM(DDS,Flip,3){Surf*p=S(A(0)),*b=S(A(1)?A(1):p->back);if(b){u32 t=p->bits;p->bits=b->bits;b->bits=t;}touch(A(0));return 0;}
COM(DDS,GetAttachedSurface,3){u32 b=S(A(0))->back;if(!b)return 0x887600ff;S(b)->refs++;P32(A(2),b);return 0;}
COM(DDS,GetBltStatus,2){return 0;} COM(DDS,GetFlipStatus,2){return 0;} COM(DDS,GetCaps,2){P32(A(1),S(A(0))->caps);return 0;}
COM(DDS,GetClipper,2){u32 v=S(A(0))->clip;P32(A(1),v);return v?0:0x887600cd;} COM(DDS,SetClipper,2){S(A(0))->clip=A(1);return 0;}
COM(DDS,GetColorKey,3){Surf*s=S(A(0));if(!s->hasck)return 0x887600d7;P32(A(2),s->ck);P32(A(2)+4,s->ck);return 0;} COM(DDS,SetColorKey,3){Surf*s=S(A(0));s->hasck=A(2)!=0;if(A(2))s->ck=L32(A(2));return 0;}
COM(DDS,GetPalette,2){u32 p=S(A(0))->pal;if(!p)return 0x8876023c;P32(p+4,L32(p+4)+1);P32(A(1),p);return 0;} COM(DDS,SetPalette,2){S(A(0))->pal=A(1);if(A(1))P32(A(1)+4,L32(A(1)+4)+1);touch(A(0));return 0;}
COM(DDS,GetPixelFormat,2){u32 d=galloc(108);P32(d,108);descout(S(A(0)),d);memcpy(G(A(1)),G(d+72),32);gfree(d);return 0;}
COM(DDS,GetSurfaceDesc,2){descout(S(A(0)),A(1));return 0;} COM(DDS,IsLost,1){return 0;} COM(DDS,Restore,1){return 0;}
COM(DDS,Lock,5){Surf*s=S(A(0));u32 d=A(2),r=A(1);if(!L32(d))P32(d,108);descout(s,d);if(r)P32(d+36,s->bits+L32(r+4)*(u32)s->pitch+L32(r)*(u32)s->bpp/8);return 0;}
COM(DDS,Unlock,2){touch(A(0));return 0;}
COM(DDP,QueryInterface,3){P32(A(2),A(0));return 0;} COM(DDP,AddRef,1){u32 r=L32(A(0)+4)+1;P32(A(0)+4,r);return r;} COM(DDP,Release,1){u32 r=L32(A(0)+4);if(r)P32(A(0)+4,--r);return r;}
COM(DDP,GetCaps,2){P32(A(1),0x44);return 0;} COM(DDP,GetEntries,5){memcpy(G(A(4)),G(A(0)+16+4*A(2)),4*A(3));return 0;}
COM(DDP,SetEntries,5){if(A(2)+A(3)>256)return 0x80070057;memcpy(G(A(0)+16+4*A(2)),G(A(4)),4*A(3));Surf*s=S(primary);if(s&&s->pal==A(0))touch(primary);return 0;}
COM(DDC,QueryInterface,3){P32(A(2),A(0));return 0;} COM(DDC,AddRef,1){return 1;} COM(DDC,Release,1){return 0;} COM(DDC,SetHWnd,3){return 0;} COM(DDC,SetClipList,3){return 0;} COM(DDC,GetHWnd,2){P32(A(1),mainwnd);return 0;} COM(DDC,IsClipListChanged,2){P32(A(1),0);return 0;}

// ---- GDI: device contexts over surfaces and DIB sections
typedef struct{int t;u32 bits,sel,pal;int w,h,bpp,pitch;u32 ct[256];u32 fg,bg,font,brush,sp;bool trans;int fh;}Gdi;enum{G_DC=1,G_DIB,G_PAL,G_STOCK,G_FONT,G_BRUSH};
static Gdi gdi[512];static int ngdi=1;static u32 gnew(int t){int i;for(i=1;i<ngdi&&gdi[i].t;i++);if(i==512)return 0;if(i==ngdi)ngdi++;memset(&gdi[i],0,sizeof(Gdi));gdi[i].t=t;return 0x5000+(u32)i;}
static Gdi*gg(u32 h){return h>0x5000&&h<0x5000+(u32)ngdi&&gdi[h-0x5000].t?&gdi[h-0x5000]:0;}
COM(DDS,GetDC,2){Surf*s=S(A(0));u32 h=gnew(G_DC);Gdi*g=gg(h);if(!g)return 0x80004005;g->bits=s->bits;g->w=s->w;g->h=s->h;g->bpp=s->bpp;g->pitch=s->pitch;g->sp=s->pal;P32(A(1),h);return 0;}
COM(DDS,ReleaseDC,2){Gdi*g=gg(A(1));if(g)g->t=0;touch(A(0));return 0;}
U(GetDC,1){return gnew(G_DC);} U(ReleaseDC,2){Gdi*g=gg(A(1));if(g)g->t=0;return 1;}
U(BeginPaint,2){u32 h=gnew(G_DC);memset(G(A(1)),0,64);P32(A(1),h);rect(A(1)+8,0,0,modew,modeh);return h;} U(EndPaint,2){Gdi*g=gg(L32(A(1)));if(g)g->t=0;return 1;}
D(CreateCompatibleDC,1){return gnew(G_DC);} D(DeleteDC,1){Gdi*g=gg(A(0));if(g)g->t=0;return 1;}
D(CreateDIBSection,6){u32 bi=A(1);int w=(int)L32(bi+4),h=(int)L32(bi+8),bpp=R16(g_mem,bi+14);u32 o=gnew(G_DIB);Gdi*g=gg(o);if(!g)return 0;g->w=w;g->h=h<0?-h:h;g->bpp=bpp;g->pitch=((w*bpp+31)/32)*4;g->bits=galloc((u32)(g->pitch*g->h));if(A(3))P32(A(3),g->bits);if(bpp==8)memcpy(g->ct,G(bi+40),1024);return o;}
D(SelectObject,2){Gdi*d=gg(A(0)),*o=gg(A(1));if(!d||!o)return 0x5fff;if(o->t==G_FONT){u32 p=d->font;d->font=A(1);return p?p:0x5fff;}if(o->t==G_BRUSH){u32 p=d->brush;d->brush=A(1);return p?p:0x5fff;}if(o->t==G_DIB){u32 p=d->sel;d->sel=A(1);d->bits=o->bits;d->w=o->w;d->h=o->h;d->bpp=o->bpp;d->pitch=o->pitch;return p?p:0x5fff;}return 0x5fff;}
D(DeleteObject,1){Gdi*g=gg(A(0));if(g){if(g->t==G_DIB)gfree(g->bits);g->t=0;}return 1;}
D(BitBlt,9){Gdi*d=gg(A(0)),*s=gg(A(5));if(d&&s&&d->bits&&s->bits&&d->bpp==s->bpp){Surf a={.w=d->w,.h=d->h,.bpp=d->bpp,.pitch=d->pitch,.bits=d->bits},b={.w=s->w,.h=s->h,.bpp=s->bpp,.pitch=s->pitch,.bits=s->bits};blit(&a,(int)A(1),(int)A(2),&b,(int)A(6),(int)A(7),(int)A(3),(int)A(4),false,0);}return 1;}
D(PatBlt,6){return 1;}
// Text for the few GDI-drawn labels: a 5x7 font, columns from left, bit 0 at the top, scaled to the requested height.
static const u8 font5[95][5]={{0,0,0,0,0},{0,0,95,0,0},{0,7,0,7,0},{20,127,20,127,20},{36,42,127,42,18},{35,19,8,100,98},{54,73,85,34,80},{0,5,3,0,0},{0,28,34,65,0},{0,65,34,28,0},{20,8,62,8,20},{8,8,62,8,8},{0,80,48,0,0},{8,8,8,8,8},{0,96,96,0,0},{32,16,8,4,2},
{62,81,73,69,62},{0,66,127,64,0},{66,97,81,73,70},{33,65,69,75,49},{24,20,18,127,16},{39,69,69,69,57},{60,74,73,73,48},{1,113,9,5,3},{54,73,73,73,54},{6,73,73,41,30},{0,54,54,0,0},{0,86,54,0,0},{8,20,34,65,0},{20,20,20,20,20},{0,65,34,20,8},{2,1,81,9,6},
{50,73,121,65,62},{126,17,17,17,126},{127,73,73,73,54},{62,65,65,65,34},{127,65,65,34,28},{127,73,73,73,65},{127,9,9,9,1},{62,65,73,73,122},{127,8,8,8,127},{0,65,127,65,0},{32,64,65,63,1},{127,8,20,34,65},{127,64,64,64,64},{127,2,12,2,127},{127,4,8,16,127},{62,65,65,65,62},
{127,9,9,9,6},{62,65,81,33,94},{127,9,25,41,70},{70,73,73,73,49},{1,1,127,1,1},{63,64,64,64,63},{31,32,64,32,31},{63,64,56,64,63},{99,20,8,20,99},{7,8,112,8,7},{97,81,73,69,67},{0,127,65,65,0},{2,4,8,16,32},{0,65,65,127,0},{4,2,1,2,4},{64,64,64,64,64},
{0,1,2,4,0},{32,84,84,84,120},{127,72,68,68,56},{56,68,68,68,32},{56,68,68,72,127},{56,84,84,84,24},{8,126,9,1,2},{12,82,82,82,62},{127,8,4,4,120},{0,68,125,64,0},{32,64,68,61,0},{127,16,40,68,0},{0,65,127,64,0},{124,4,24,4,120},{124,8,4,4,120},{56,68,68,68,56},
{124,20,20,20,8},{8,20,20,24,124},{124,8,4,4,8},{72,84,84,84,32},{4,63,68,64,32},{60,64,64,32,124},{28,32,64,32,28},{60,64,48,64,60},{68,40,16,40,68},{12,80,80,80,60},{68,100,84,76,68},{0,8,54,65,0},{0,0,127,0,0},{0,65,54,8,0},{16,8,8,16,8}};
static int fsize(Gdi*d){Gdi*f=gg(d->font);int h=f?f->fh:13;h=h/9;return h<1?1:h;}
static u32 pix(Gdi*d,u32 rgb){if(d->bpp==16)return ((rgb&0xf8)<<8)|((rgb>>5)&0x7e0)|((rgb>>19)&31);if(d->bpp!=8)return ((rgb&255)<<16)|(rgb&0xff00)|((rgb>>16)&255);u32 pal=d->sp?d->sp:S(primary)?S(primary)->pal:0;Gdi*o=gg(d->sel);int best=1<<30;u32 b=0;
    for(u32 i=0;i<256;i++){u32 v;if(o){v=o->ct[i];v=((v>>16)&255)|(v&0xff00)|((v&255)<<16);}else v=pal?L32(pal+16+4*i):i*0x10101;int r=(int)(v&255)-(int)(rgb&255),g=(int)((v>>8)&255)-(int)((rgb>>8)&255),l=(int)((v>>16)&255)-(int)((rgb>>16)&255),e=r*r+g*g+l*l;if(e<best){best=e;b=i;}}return b;}
static void gfill(Gdi*d,int l,int t,int r,int b,u32 v){if(!d->bits)return;if(l<0)l=0;if(t<0)t=0;if(r>d->w)r=d->w;if(b>d->h)b=d->h;for(int y=t;y<b;y++)for(int x=l;x<r;x++){u32 a=d->bits+(u32)(y*d->pitch+x*d->bpp/8);if(d->bpp==8)W8(g_mem,a,(u8)v);else if(d->bpp==16)W16(g_mem,a,(u16)v);else P32(a,v);}}
static void gtext(Gdi*d,int x,int y,const char*s,int n){int z=fsize(d);u32 f=pix(d,d->fg);if(!d->trans)gfill(d,x,y,x+6*z*n,y+9*z,pix(d,d->bg));for(int i=0;i<n;i++,x+=6*z){u8 ch=(u8)s[i];if(ch<32||ch>126)continue;for(int q=0;q<5;q++)for(int r=0;r<7;r++)if(font5[ch-32][q]>>r&1)gfill(d,x+q*z,y+(r+1)*z,x+(q+1)*z,y+(r+2)*z,f);}}
D(TextOutA,5){Gdi*d=gg(A(0));VLOG("TextOut %.*s",(int)A(4),GS(A(3)));if(d)gtext(d,(int)A(1),(int)A(2),GS(A(3)),(int)A(4));return 1;}
D(GetTextExtentPoint32A,4){Gdi*d=gg(A(0));int z=d?fsize(d):1;P32(A(3),A(2)*6*(u32)z);P32(A(3)+4,9*(u32)z);return 1;}
D(SetTextColor,2){Gdi*d=gg(A(0));if(!d)return ~0u;u32 o=d->fg;d->fg=A(1);return o;} D(SetBkColor,2){Gdi*d=gg(A(0));if(!d)return ~0u;u32 o=d->bg;d->bg=A(1);return o;} D(SetBkMode,2){Gdi*d=gg(A(0));if(!d)return 0;bool o=d->trans;d->trans=A(1)==1;return o?1:2;}
D(CreateFontA,14){u32 h=gnew(G_FONT);Gdi*g=gg(h);if(g){int v=(s32)A(0);g->fh=v<0?-v:v?v:13;}return h;}
D(CreateSolidBrush,1){u32 h=gnew(G_BRUSH);Gdi*g=gg(h);if(g)g->fg=A(0);return h;}
U(FillRect,3){Gdi*d=gg(A(0)),*b=gg(A(2));u32 r=A(1);if(d)gfill(d,(int)L32(r),(int)L32(r+4),(int)L32(r+8),(int)L32(r+12),pix(d,b?b->fg:0));return 1;}
U(DrawTextExA,6){Gdi*d=gg(A(0));const char*s=GS(A(1));int n=(int)A(2);if(n<0)n=(int)strlen(s);u32 r=A(3),f=A(4);if(!d)return 0;int z=fsize(d),h=9*z,l=(int)L32(r),t=(int)L32(r+4),R=(int)L32(r+8),B=(int)L32(r+12),y=t,lines=1,wide=0;for(int i=0;i<n;i++)if(s[i]=='\n')lines++;if(f&0x20){lines=1;if(f&4)y=t+(B-t-h)/2;else if(f&8)y=B-h;}
    for(int i=0;i<=n;){int j=i;while(j<n&&(s[j]!='\n'||(f&0x20)))j++;int k=j-i;if(k&&s[j-1]=='\r')k--;int w=6*z*k;if(w>wide)wide=w;int x=f&1?l+(R-l-w)/2:f&2?R-w:l;if(!(f&0x400))gtext(d,x,y,s+i,k);y+=h;i=j+1;if(f&0x20)break;}
    if(f&0x400){P32(r+8,(u32)(l+wide));P32(r+12,(u32)(t+h*lines));}return (u32)(h*lines);} D(GetStockObject,1){return 0x5ffe;}
D(SetDIBColorTable,4){Gdi*d=gg(A(0));Gdi*o=d?gg(d->sel):0;if(o&&A(1)+A(2)<=256)memcpy(o->ct+A(1),G(A(3)),4*A(2));return A(2);}
D(CreatePalette,1){u32 h=gnew(G_PAL);Gdi*g=gg(h);u32 n=R16(g_mem,A(0)+2);if(n>256)n=256;if(g)memcpy(g->ct,G(A(0)+4),4*n);return h;}
D(GetPaletteEntries,4){Gdi*g=gg(A(0));if(g&&A(3)&&A(1)+A(2)<=256)memcpy(G(A(3)),g->ct+A(1),4*A(2));return A(2);} D(GetSystemPaletteEntries,4){if(A(3))for(u32 i=0;i<A(2);i++)P32(A(3)+4*i,(A(1)+i)*0x10101u);return A(2);}
D(RealizePalette,1){return 0;} D(SelectPalette,3){return 0x5ffd;}

// ---- user32 calls made by tdraw.dll and tplayx.dll
U(GetForegroundWindow,0){return mainwnd;} U(GetWindowThreadProcessId,2){if(A(1))P32(A(1),0x1234);return g_cpu0->tid;} U(GetKeyboardLayout,1){return 0x04090409;} U(GetKeyboardType,1){return A(0)==0?4:A(0)==2?12:0;}
U(MapVirtualKeyA,2){return A(0);}
U(GetKeyNameTextA,3){static const struct{u8 v;const char*n;}k[]={{8,"Backspace"},{9,"Tab"},{13,"Enter"},{16,"Shift"},{17,"Ctrl"},{18,"Alt"},{19,"Pause"},{20,"Caps Lock"},{27,"Esc"},{32,"Space"},{33,"Page Up"},{34,"Page Down"},{35,"End"},{36,"Home"},{37,"Left"},{38,"Up"},{39,"Right"},{40,"Down"},{45,"Insert"},{46,"Delete"},{192,"`"}};
    u32 v=(A(0)>>16)&255;char b[16]="";if((v>='0'&&v<='9')||(v>='A'&&v<='Z'))snprintf(b,16,"%c",(int)v);else if(v>=0x70&&v<0x88)snprintf(b,16,"F%u",v-0x6f);else for(size_t i=0;i<sizeof k/sizeof*k;i++)if(k[i].v==v)snprintf(b,16,"%s",k[i].n);if(!A(2))return 0;snprintf(GS(A(1)),A(2),"%s",b);return (u32)strlen(GS(A(1)));}
U(CharNextA,1){return *GS(A(0))?A(0)+1:A(0);} U(CharToOemA,2){memmove(G(A(1)),G(A(0)),strlen(GS(A(0)))+1);return 1;}
U(CharUpperBuffA,2){for(u32 i=0;i<A(1);i++){u8 v=R8(g_mem,A(0)+i);if(v>='a'&&v<='z')W8(g_mem,A(0)+i,(u8)(v-32));}return A(1);} U(CharLowerBuffA,2){for(u32 i=0;i<A(1);i++){u8 v=R8(g_mem,A(0)+i);if(v>='A'&&v<='Z')W8(g_mem,A(0)+i,(u8)(v+32));}return A(1);}
#define I(n,a) HLE("IMM32",n,a)
I(ImmAssociateContext,2){return 0;} I(ImmEscapeA,4){return 0;} I(ImmGetCandidateListA,4){return 0;} I(ImmGetCompositionStringA,4){return 0;} I(ImmIsIME,1){return 0;} I(ImmNotifyIME,4){return 0;}
