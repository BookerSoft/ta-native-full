// The scaling window: Ctrl+S in the menus. It sets how large the map with its units, the side panel and the text are in battles.
// It is drawn over the menu with the game's own font and never reaches the game itself.
#include "rt.h"
enum{WD=400,HT=264,ROWS=SC_N,B_DEF=100,B_CANCEL,B_OK,B_LESS=200,B_MORE=300};
bool ui_on;static u32 px[WD*HT];static float val[SC_N];static int row,bw,bh,zoom=1,ox,oy,mx,my;static u32 font;
static const float steps[]={0,1,1.25f,1.5f,1.75f,2,2.25f,2.5f,2.75f,3};enum{NS=sizeof steps/sizeof*steps};
typedef struct{int x,y,w,h;}R;
static R place(int id){if(id==B_DEF)return (R){20,222,110,26};if(id==B_CANCEL)return (R){176,222,96,26};if(id==B_OK)return (R){284,222,96,26};int i=id%100,y=56+i*40;return id>=B_MORE?(R){352,y,28,26}:(R){200,y,28,26};}
static int hit(void){static const int b[]={B_DEF,B_CANCEL,B_OK};int x=(mx-ox)/zoom,y=(my-oy)/zoom;for(int k=0;k<3+2*ROWS;k++){int id=k<3?b[k]:k<3+ROWS?B_LESS+k-3:B_MORE+k-3-ROWS;R r=place(id);if(x>=r.x&&x<r.x+r.w&&y>=r.y&&y<r.y+r.h)return id;}return 0;}
void ui_open(int w,int h){sc_load();memcpy(val,sc_set,sizeof val);bw=w;bh=h;row=0;font=menu_font();ui_on=true;LOG("scaling window opened, battles at %dx%d",w,h);}
static void step(int i,int d){float m=sc_limit(i,bw,bh);if(i==SC_TEXT)m=3;row=i;
    if(d>0){for(int k=0;k<NS;k++)if(steps[k]>val[i]+.01f&&steps[k]<=m+.01f){val[i]=steps[k];return;}}
    else for(int k=NS-1;k>=0;k--)if(steps[k]<val[i]-.01f){val[i]=steps[k];return;}}
static void done(bool keep){ui_on=false;if(!keep)return;memcpy(sc_set,val,sizeof val);sc_save();LOG("scaling: map %g, panel %g, text %g (0: automatic)",val[0],val[1],val[2]);}
void ui_key(u32 v){if(v==27)done(false);else if(v==13)done(true);else if(v==38)row=(row+ROWS-1)%ROWS;else if(v==40||v==9)row=(row+1)%ROWS;else if(v==37)step(row,-1);else if(v==39)step(row,1);}
// what: 0 the mouse moved, 1 the left button went down where it is
void ui_mouse(int x,int y,int what){if(!what){mx=x;my=y;return;}int id=hit();if(id==B_OK)done(true);else if(id==B_CANCEL)done(false);else if(id==B_DEF)memset(val,0,sizeof val);else if(id>=B_MORE)step(id-B_MORE,1);else if(id>=B_LESS)step(id-B_LESS,-1);}
static void box(int x,int y,int w,int h,u32 c){for(int j=y<0?0:y;j<y+h&&j<HT;j++)for(int i=x<0?0:x;i<x+w&&i<WD;i++)px[j*WD+i]=c;}
static void frame(int x,int y,int w,int h,u32 light,u32 dark){box(x,y,w,1,light);box(x,y,1,h,light);box(x,y+h-1,w,1,dark);box(x+w-1,y,1,h,dark);}
// The font's own shades are kept and tinted. Without a font nothing is written but the window still works.
static int text(int x,int y,const char*s,u32 tint,bool put){for(;*s;s++){int w,h,dy;u8*p,bg;if(*s==' '){x+=5;continue;}if(!font_glyph(font,(u8)*s,&w,&h,&dy,&p,&bg)){x+=5;continue;}
        if(put)for(int j=0;j<h;j++)for(int i=0;i<w;i++){u8 v=p[j*w+i];int X=x+i,Y=y-12-dy+j;if(v==bg||X<0||Y<0||X>=WD||Y>=HT)continue;u32 c=palette_color(v),l=((c>>16&255)*2+(c>>8&255)*5+(c&255))/8;l=l*5/4;if(l>255)l=255;px[Y*WD+X]=0xff000000u|((tint>>16&255)*l/255<<16)|((tint>>8&255)*l/255<<8)|((tint&255)*l/255);}
        free(p);x+=w+1;}return x;}
static void mid(int x,int w,int y,const char*s,u32 t){text(x+(w-text(0,0,s,0,false))/2,y,s,t,true);}
static void button(int id,const char*s){R r=place(id);bool on=hit()==id;box(r.x,r.y,r.w,r.h,on?0xff5c6058:0xff43473fu);frame(r.x,r.y,r.w,r.h,0xff8d9286u,0xff1c1e1au);mid(r.x,r.w,r.y+19,s,on?0xffffffffu:0xffe8e4b8u);}
void ui_draw(SDL_Renderer*r,int w,int h){static SDL_Texture*t;static SDL_Renderer*tr;if(!t||tr!=r){tr=r;t=SDL_CreateTexture(r,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,WD,HT);if(!t)return;SDL_SetTextureScaleMode(t,SDL_SCALEMODE_NEAREST);}
    zoom=h/480;if(zoom<1)zoom=1;ox=(w-WD*zoom)/2;oy=(h-HT*zoom)/2;static const char*const name[SC_N]={"Map and units","Side panel","Text and bars"};char b[80];
    for(int y=0;y<HT;y++)for(int x=0;x<WD;x++)px[y*WD+x]=(y&1)?0xff1b1d19u:0xff20221eu;
    frame(0,0,WD,HT,0xffa0a498u,0xff50534cu);frame(3,3,WD-6,HT-6,0xff50534cu,0xffa0a498u);mid(0,WD,32,"DISPLAY SCALING",0xffffffffu);
    for(int i=0;i<ROWS;i++){R a=place(B_LESS+i),c=place(B_MORE+i);if(i==row)box(10,a.y-5,WD-20,36,0xff2c332au);text(20,a.y+19,name[i],i==row?0xffffffffu:0xffd8d4a8u,true);button(B_LESS+i,"-");button(B_MORE+i,"+");
        int x=a.x+a.w+4,n=c.x-x-4;box(x,a.y,n,a.h,0xff080a06u);frame(x,a.y,n,a.h,0xff1c1e1au,0xff6a6e64u);float m=i==SC_TEXT?3:sc_limit(i,bw,bh),v=val[i]>0?val[i]:sc_auto(i,bh);if(v>m)v=m;
        snprintf(b,sizeof b,val[i]>0?"%.4gx":"Auto  %.4gx",(double)((float)(int)(v*100+.5f)/100));mid(x,n,a.y+19,b,0xff90ff70u);}
    snprintf(b,sizeof b,"For battles at %d x %d, from the next one",bw,bh);mid(0,WD,200,b,0xffb8b490u);button(B_DEF,"All auto");button(B_CANCEL,"Cancel");button(B_OK,"OK");
    SDL_UpdateTexture(t,0,px,WD*4);SDL_FRect d={(float)ox,(float)oy,(float)(WD*zoom),(float)(HT*zoom)};SDL_RenderTexture(r,t,0,&d);
    float z=(float)zoom,x=(float)mx,y=(float)my;SDL_FColor o={0,0,0,1},f={.8f,.9f,1,1}; // the game's pointer stays under the window
    SDL_Vertex v[6]={{{x-z,y-2*z},o,{0,0}},{{x-z,y+18*z},o,{0,0}},{{x+14*z,y+13*z},o,{0,0}},{{x,y},f,{0,0}},{{x,y+15*z},f,{0,0}},{{x+11*z,y+11*z},f,{0,0}}};SDL_RenderGeometry(r,0,v,6,0,0);}
