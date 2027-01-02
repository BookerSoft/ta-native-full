// Runtime interface: host services behind the Win32 API surface the game imports.
#pragma once
#include "cpu.h"
#define SDL_MAIN_HANDLED // plain main() everywhere
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdbool.h>
typedef u32 (*HleFn)(CPU*);
void hle_reg(const char*dll,const char*name,int nargs,HleFn fn);   // nargs<0: cdecl
u32 hle_addr(const char*dll,const char*name);                       // guest address of an API, 0 if absent
u32 hle_vtable(const char*cls,const char*const*names,const int*nargs,int n);
#define HLE(dll,name,n) static u32 h_##name(CPU*c); __attribute__((constructor)) static void r_##name(void){hle_reg(dll,#name,n,h_##name);} static u32 h_##name(CPU*c)
// COM method: argument 0 is `this`
#define COM(cls,name,n) static u32 m_##cls##_##name(CPU*c); __attribute__((constructor)) static void r_##cls##_##name(void){hle_reg(#cls,#name,n,m_##cls##_##name);} static u32 m_##cls##_##name(CPU*c)
#define A(n) R32(g_mem,c->esp+4+4*(n))
#define G(a) (g_mem+(u32)(a))
#define GS(a) ((char*)G(a))
#define P32(a,v) W32(g_mem,(a),(v))
#define L32(a) R32(g_mem,(a))
void code_changed(u32 a,u32 n); void code_rescan(void); // guest code was, or may have been, patched
GuestModule*mod_at(u32 a); GuestModule*mod_named(const char*n); int mod_list(GuestModule**o,int n); u32 mod_proc(u32 h,const char*name,u32 ord); bool hle_dll(const char*d);
u32 guest_raise(CPU*c,u32 code,u32 flags,u32 n,u32 args); void guest_unwind(CPU*c,u32 target,u32 rec);
u32 call_guest(CPU*c,u32 fn,int n,...);
void logf_(const char*fmt,...) __attribute__((format(printf,1,2)));
extern int g_verbose;
#define LOG(...) logf_(__VA_ARGS__)
#define VLOG(...) do{if(g_verbose)logf_(__VA_ARGS__);}while(0)
_Noreturn void rt_fatal(CPU*c,const char*fmt,...);
// memory
void mem_init(void); void mem_commit(u32 a,u32 n); bool mem_ok(u32 a,u32 n);
extern bool g_window; u32 galloc(u32 n); void gfree(u32 p); u32 gsize(u32 p); u32 gvalloc(u32 n);
u32 gstr(const char*s);
// threads: guest code runs under one lock, released around blocking work
void gil_lock(void); void gil_unlock(void); void gil_yield(void);
void ev_notify(void); void ev_wait(u32 ms);   // ev_wait: called with the lock held
CPU*cpu_new(u32 stack); bool on_main(void); extern CPU*g_cpu0;
u32 now_ms(void);
void win_key(u32 vk,bool down,bool rep);void keymap_poll(void);void keymap_reset(void);bool keymap_mouse(int button,bool down);bool keymap_cmd_p(void);void keymap_letgo(void);
enum{NBTN=7};typedef struct{u32 vk[4];int n;}Combo;                 // modifiers first, the key itself last
void keymap_get(Combo*seven,bool*cmdp);bool keymap_set(const Combo*seven,bool cmdp);bool keymap_usable(u32 vk);void combo_name(const Combo*c,char*o,size_t n,bool pretty);
// files
extern char g_gamedir[1024],g_userdir[1024];
bool host_path(const char*win,char*out,size_t n,bool write);
// registry
bool reg_get(const char*key,const char*val,u32*type,u8*buf,u32*len);
// guest-callable events
void event_set(u32 h);
// window system
void win_pump(CPU*c); void win_mode(int w,int h); void win_present(const u8*pix,int pitch,int w,int h,const u32*pal,int bpp); void win_flush(void);
// larger in-game text
void text_init(void);bool text_hook(CPU*c,u32 a);float text_scale(int h);bool text_ingame(void);
// How the picture of a battle is put together (see textscale.c): the shown size, the game's own size, the panel's scale and the map's.
typedef struct{bool on;int w,h,gw,gh;float p,ux,uy;}Layout;
Layout layout_mode(int gw,int gh);Layout layout_for(int w,int h);
enum{SC_MAP,SC_PANEL,SC_TEXT,SC_N};extern float sc_set[SC_N];void sc_load(void);void sc_save(void);float sc_limit(int i,int w,int h);float sc_least(int i,int w,int h);float sc_auto(int i,int h);
// The windows of the port itself: scaling (scaling.c) and mouse buttons (mousemenu.c). Positions are those of the shown picture.
extern bool ui_on;void ui_open(int w,int h);bool ui_open_mouse(void);void ui_key(u32 vk);void ui_keyup(u32 vk);void ui_moved(int x,int y);void ui_click(int button,bool down);void ui_reset(void);void ui_draw(SDL_Renderer*r,int w,int h);
typedef struct{int x,y,w,h;}UiRect;bool ui_over(UiRect r);void ui_box(int x,int y,int w,int h,u32 c);void ui_frame(int x,int y,int w,int h,u32 light,u32 dark);
void ui_text(int x,int y,const char*s,u32 tint);void ui_mid(int x,int w,int y,const char*s,u32 tint);void ui_button(UiRect r,const char*s);
enum{MM_W=440,MM_H=390};void mm_open(void);void mm_reset(void);void mm_key(u32 vk);void mm_keyup(u32 vk);void mm_button(int button,bool down);void mm_paint(void);
int font_glyph(u32 font,u8 c,int*w,int*h,int*dy,u8**px,u8*bg);u32 menu_font(void);u32 palette_color(u8 i);

u32 com_new(u32 vtbl,u32 extra);
// lobby launch
int lobby_args(char**a,int n); void shm_note(const char*name,const char*text); void lobby_shm(const char*name,u32 view,u32 n);
