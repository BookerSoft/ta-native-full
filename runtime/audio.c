// DirectSound mixer on SDL audio, winmm (volume/CD) and Smacker entry points.
#include "rt.h"
typedef struct{bool used,play,loop;u32 bits,len,rate,ch,bps;double pos,step;float l,r;s32 vol,pan;int refs;u32 share;}Buf;
static Buf bufs[1024];static SDL_AudioStream*dev;static int outrate=44100;
void music_mix(float*o,int frames,int rate);
static void mix(float*f,int fr){memset(f,0,(size_t)fr*8);
    for(int i=1;i<1024;i++){Buf*b=&bufs[i];if(!b->used||!b->play)continue;u32 al=b->ch*b->bps/8,cnt=b->len/al;if(!cnt){b->play=false;continue;}
        for(int k=0;k<fr;k++){u32 p=(u32)b->pos;if(p>=cnt){if(!b->loop){b->play=false;b->pos=0;break;}b->pos=fmod(b->pos,cnt);p=(u32)b->pos;}
            u32 q=p+1<cnt?p+1:b->loop?0:p;float t=(float)(b->pos-p),v[2];for(u32 h=0;h<2;h++){u32 hc=b->ch==2?h:0;float x,y;if(b->bps==8){x=((int)g_mem[b->bits+p*al+hc]-128)/128.f;y=((int)g_mem[b->bits+q*al+hc]-128)/128.f;}else{x=(s16)R16(g_mem,b->bits+p*al+2*hc)/32768.f;y=(s16)R16(g_mem,b->bits+q*al+2*hc)/32768.f;}v[h]=x+(y-x)*t;}
            f[2*k]+=v[0]*b->l;f[2*k+1]+=v[1]*b->r;b->pos+=b->step;}}
    music_mix(f,fr,outrate);
    for(int k=0;k<fr*2;k++)f[k]=f[k]>1?1:f[k]<-1?-1:f[k];}
// SDL calls this with the stream locked, and asks for as much as the device is about to play.
static void SDLCALL feed(void*u,SDL_AudioStream*s,int need,int total){(void)u;(void)total;static float f[2*1024];while(need>0){int fr=need/8+(need%8!=0);if(fr>1024)fr=1024;mix(f,fr);if(!SDL_PutAudioStreamData(s,f,fr*8))return;need-=fr*8;}}
#define LK() SDL_LockAudioStream(dev)
#define UL() SDL_UnlockAudioStream(dev)
static Buf*B(u32 o){return &bufs[L32(o+8)];}
static void gain(Buf*b){float v=b->vol<=-10000?0:powf(10,(float)b->vol/2000);b->l=v*(b->pan>0?powf(10,-(float)b->pan/2000):1);b->r=v*(b->pan<0?powf(10,(float)b->pan/2000):1);}
void audio_open(void){if(dev)return;SDL_AudioSpec w={SDL_AUDIO_F32,2,outrate};dev=SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,&w,feed,0);if(!dev){LOG("no audio device: %s",SDL_GetError());return;}LOG("audio driver %s",SDL_GetCurrentAudioDriver());SDL_ResumeAudioStreamDevice(dev);}
void audio_lock(bool on){if(on)LK();else UL();}
#define N(...) (const char*const[]){__VA_ARGS__}
static u32 vt_ds,vt_b;
HLE("DSOUND",DirectSoundCreate,3){if(!vt_ds){vt_ds=hle_vtable("DS",N("QueryInterface","AddRef","Release","CreateSoundBuffer","GetCaps","DuplicateSoundBuffer","SetCooperativeLevel","Compact","GetSpeakerConfig","SetSpeakerConfig","Initialize"),0,11);
        vt_b=hle_vtable("DSB",N("QueryInterface","AddRef","Release","GetCaps","GetCurrentPosition","GetFormat","GetVolume","GetPan","GetFrequency","GetStatus","Initialize","Lock","Play","SetCurrentPosition","SetFormat","SetVolume","SetPan","SetFrequency","Stop","Unlock","Restore"),0,21);
        }audio_open();if(!dev)return 0x88780078;
    P32(A(1),com_new(vt_ds,0));return 0;}
COM(DS,QueryInterface,3){return 0x80004002;} COM(DS,AddRef,1){return 2;} COM(DS,Release,1){return 0;}
static u32 mkbuf(void){for(u32 i=1;i<1024;i++)if(!bufs[i].used){Buf*b=&bufs[i];memset(b,0,sizeof*b);b->refs=1;u32 o=com_new(vt_b,0);P32(o+8,i);return o;}return 0;}
COM(DS,CreateSoundBuffer,4){u32 d=A(1),f=L32(d+16);LK();u32 o=mkbuf();if(!o){UL();return 0x8007000e;}Buf*b=B(o);b->rate=22050;b->ch=2;b->bps=16;if(f){b->ch=R16(g_mem,f+2);b->rate=L32(f+4);b->bps=R16(g_mem,f+14);}if(!b->ch)b->ch=1;if(b->bps!=8)b->bps=16;b->len=L32(d+8);b->bits=galloc(b->len+16);if(b->bps==8)memset(G(b->bits),128,b->len);b->step=(double)b->rate/outrate;gain(b);b->used=true;UL();P32(A(2),o);return 0;}
COM(DS,DuplicateSoundBuffer,3){LK();u32 o=mkbuf();if(!o){UL();return 0x8007000e;}Buf*b=B(o),*s=B(A(1));*b=*s;b->refs=1;b->play=false;b->pos=0;b->share=s->share?s->share:s->bits;s->share=b->share;UL();P32(A(2),o);return 0;}
COM(DS,GetCaps,2){u32 p=A(1),n=L32(p);if(n>96)n=96;memset(G(p),0,n);P32(p,n);P32(p+4,0xf5f);P32(p+8,100);P32(p+12,100000);return 0;}
COM(DS,SetCooperativeLevel,3){return 0;} COM(DS,Compact,1){return 0;} COM(DS,GetSpeakerConfig,2){P32(A(1),4);return 0;} COM(DS,SetSpeakerConfig,2){return 0;} COM(DS,Initialize,2){return 0;}
COM(DSB,QueryInterface,3){P32(A(2),0);return 0x80004002;} COM(DSB,AddRef,1){return (u32)++B(A(0))->refs;}
COM(DSB,Release,1){Buf*b=B(A(0));if(--b->refs>0)return (u32)b->refs;LK();b->used=b->play=false;bool sh=false;if(b->share)for(int i=1;i<1024;i++)if(bufs[i].used&&bufs[i].share==b->share)sh=true;if(!sh)gfree(b->bits);UL();P32(A(0)+8,0);return 0;}
COM(DSB,GetCaps,2){u32 p=A(1);P32(p+4,0xe0);P32(p+8,B(A(0))->len);P32(p+12,0);P32(p+16,0);return 0;}
COM(DSB,GetCurrentPosition,3){Buf*b=B(A(0));u32 al=b->ch*b->bps/8,p=((u32)b->pos*al)%(b->len?b->len:1);if(A(1))P32(A(1),p);if(A(2))P32(A(2),b->play?(p+(b->rate/50)*al)%b->len:p);return 0;}
COM(DSB,GetFormat,4){Buf*b=B(A(0));if(A(1)&&A(2)>=16){u32 p=A(1);W16(g_mem,p,1);W16(g_mem,p+2,(u16)b->ch);P32(p+4,b->rate);P32(p+8,b->rate*b->ch*b->bps/8);W16(g_mem,p+12,(u16)(b->ch*b->bps/8));W16(g_mem,p+14,(u16)b->bps);}if(A(3))P32(A(3),18);return 0;}
COM(DSB,GetVolume,2){P32(A(1),(u32)B(A(0))->vol);return 0;} COM(DSB,GetPan,2){P32(A(1),(u32)B(A(0))->pan);return 0;} COM(DSB,GetFrequency,2){P32(A(1),B(A(0))->rate);return 0;}
COM(DSB,GetStatus,2){Buf*b=B(A(0));P32(A(1),b->play?(b->loop?5:1):0);return 0;} COM(DSB,Initialize,3){return 0;}
COM(DSB,Lock,8){Buf*b=B(A(0));u32 o=A(1),n=A(2);if(A(7)&1){u32 al=b->ch*b->bps/8;o=((u32)b->pos*al)%b->len;}if((A(7)&2)||n>b->len)n=b->len;if(o>=b->len)return 0x80070057;u32 a=n<b->len-o?n:b->len-o;P32(A(3),b->bits+o);P32(A(4),a);if(A(5))P32(A(5),n>a?b->bits:0);if(A(6))P32(A(6),n-a);return 0;}
COM(DSB,Unlock,5){return 0;} COM(DSB,Restore,1){return 0;}
COM(DSB,Play,4){LK();Buf*b=B(A(0));b->loop=A(3)&1;b->play=true;UL();return 0;} COM(DSB,Stop,1){LK();B(A(0))->play=false;UL();return 0;}
COM(DSB,SetCurrentPosition,2){LK();Buf*b=B(A(0));b->pos=A(1)/(b->ch*b->bps/8);UL();return 0;} COM(DSB,SetFormat,2){return 0;}
COM(DSB,SetVolume,2){Buf*b=B(A(0));b->vol=(s32)A(1);gain(b);return 0;} COM(DSB,SetPan,2){Buf*b=B(A(0));b->pan=(s32)A(1);gain(b);return 0;}
COM(DSB,SetFrequency,2){Buf*b=B(A(0));if(A(1))b->rate=A(1);b->step=(double)b->rate/outrate;return 0;}
// winmm; CD music is in music.c
#define W(n,a) HLE("WIN32",n,a)
W(waveOutGetNumDevs,0){return 1;}
static u32 wvol=0xffffffffu;W(waveOutGetVolume,2){P32(A(1),wvol);return 0;} W(waveOutSetVolume,2){wvol=A(1);return 0;} W(PlaySoundA,3){return 1;}
W(timeGetTime,0){gil_yield();return now_ms()+1000000;} W(timeBeginPeriod,1){return 0;} W(timeEndPeriod,1){return 0;} W(timeGetDevCaps,2){P32(A(0),1);P32(A(0)+4,1000000);return 0;}
