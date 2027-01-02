// The mouse button window: Ctrl+M (or Cmd+M), in the menus and in battles. It sets which keys the middle and side buttons send, and
// writes them to the same file as the TA Forever client's "Mouse buttons" window (see keymap.c). It works at once, without a restart.
// A row is chosen by clicking its box or by pressing the button itself (or side button + click); the next key pressed is its key.
#include "rt.h"
enum{PAUSE=NBTN,
#ifdef __APPLE__
    ROWS=NBTN+1
#else
    ROWS=NBTN // Cmd is a Mac key; the setting is kept as it is
#endif
};
enum{B_CLEAR=100,B_CANCEL,B_OK,B_BOX=200,B_NONE=300};
static Combo val[NBTN];static bool cmdp,side[2],used[2],failed;static int row,cap=-1;static u32 mods,bad;
static const char*const label[]={"Middle button (wheel)","Back button (4)","Forward button (5)","Back + left click","Back + right click","Forward + left click","Forward + right click","Cmd+P is Pause"};
static UiRect place(int id){if(id==B_CLEAR)return (UiRect){20,MM_H-42,110,26};if(id==B_CANCEL)return (UiRect){MM_W-224,MM_H-42,96,26};if(id==B_OK)return (UiRect){MM_W-116,MM_H-42,96,26};
    int i=id%100,y=50+i*33;return id>=B_NONE?(UiRect){MM_W-48,y,28,26}:(UiRect){MM_W-218,y,166,26};}
static int hit(void){static const int b[]={B_CLEAR,B_CANCEL,B_OK};for(int i=0;i<3;i++)if(ui_over(place(b[i])))return b[i];for(int i=0;i<ROWS;i++){if(ui_over(place(B_BOX+i)))return B_BOX+i;if(i<NBTN&&ui_over(place(B_NONE+i)))return B_NONE+i;}return 0;}
void mm_open(void){keymap_get(val,&cmdp);row=0;cap=-1;mods=bad=0;failed=false;side[0]=side[1]=false;LOG("mouse button window opened");}
void mm_reset(void){mods=0;side[0]=side[1]=false;} // the game's window is no longer in front
static void capture(int i){row=i;cap=i;mods=bad=0;failed=false;}
static void done(bool keep){if(keep&&!keymap_set(val,cmdp)){failed=true;return;}ui_on=false;}
static void choose(int i){if(i==PAUSE){row=i;cap=-1;cmdp=!cmdp;}else capture(i);}
static void clear(int i){row=i;if(i<NBTN)val[i].n=0;}
static u32 modbit(u32 v){return v>=16&&v<=18?1u<<(v-16):0;}
static void take(u32 v){Combo c={0};static const u32 order[]={17,18,16};for(int k=0;k<3;k++)if(mods&modbit(order[k])&&order[k]!=v)c.vk[c.n++]=order[k];c.vk[c.n++]=v;val[cap]=c;cap=-1;mods=0;}
void mm_key(u32 v){failed=false;
    if(cap>=0){if(modbit(v)){mods|=modbit(v);return;}if(v==27){cap=-1;return;}if(v==189)v=109;if(v==187)v=107; // - and = are the game's speed keys: Minus and Plus
        if(!keymap_usable(v)){bad=v;return;}take(v);return;}
    if(v==27)done(false);else if(v==13)done(true);else if(v==38)row=(row+ROWS-1)%ROWS;else if(v==40||v==9)row=(row+1)%ROWS;else if(v==32)choose(row);else if(v==8||v==46)clear(row);}
void mm_keyup(u32 v){if(cap>=0&&mods&modbit(v))take(v);} // Shift, Ctrl or Alt alone
void mm_button(int b,bool down){failed=false;int s=b==4?0:b==5?1:-1;
    if(s>=0){if(down){side[s]=true;used[s]=false;}else if(side[s]){side[s]=false;if(!used[s])capture(1+s);}return;}
    if(!down)return;if(b==2){capture(0);return;}if(b!=1&&b!=3)return;
    for(s=0;s<2;s++)if(side[s]){used[s]=true;capture(3+2*s+(b==3));return;}
    if(b==3)return;int id=hit();cap=-1;
    if(id==B_OK)done(true);else if(id==B_CANCEL)done(false);else if(id==B_CLEAR){memset(val,0,sizeof val);cmdp=true;}else if(id>=B_NONE)clear(id-B_NONE);else if(id>=B_BOX)choose(id-B_BOX);}
void mm_paint(void){char b[96];ui_mid(0,MM_W,32,"MOUSE BUTTONS",0xffffffffu);
    for(int i=0;i<ROWS;i++){UiRect a=place(B_BOX+i);if(i==row)ui_box(10,a.y-3,MM_W-20,32,0xff2c332au);ui_text(20,a.y+19,label[i],i==row?0xffffffffu:0xffd8d4a8u);
        bool on=i==PAUSE?cmdp:val[i].n>0;ui_box(a.x,a.y,a.w,a.h,cap==i?0xff3a3408u:ui_over(a)?0xff1a1e16u:0xff080a06u);ui_frame(a.x,a.y,a.w,a.h,cap==i?0xffd8c040u:0xff1c1e1au,cap==i?0xffd8c040u:0xff6a6e64u);
        if(cap==i)snprintf(b,sizeof b,"Press a key");else if(i==PAUSE)snprintf(b,sizeof b,cmdp?"On":"Off");else combo_name(&val[i],b,sizeof b,true);
        ui_mid(a.x,a.w,a.y+19,b,cap==i?0xffffe860u:on?0xff90ff70u:0xff8a8e84u);if(i<NBTN)ui_button(place(B_NONE+i),"x");}
    const char*h=failed?"The settings could not be saved":bad&&cap>=0?"That key cannot be used, press another":cap>=0?"Press the key, also with Ctrl, Alt or Shift. Esc: no change":"Click a box or press the mouse button, then a key";
    ui_mid(0,MM_W,MM_H-54,h,failed||(bad&&cap>=0)?0xffff9070u:0xffb8b490u);ui_button(place(B_CLEAR),"Clear all");ui_button(place(B_CANCEL),"Cancel");ui_button(place(B_OK),"OK");}
