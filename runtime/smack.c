// Smacker (SMK2/SMK4) movie player behind the smackw32 ordinals the game imports.
#include "rt.h"
typedef struct{const u8*p;u32 n,pos;}Bits;
static u32 bit(Bits*b){u32 v=b->pos>>3<b->n?(b->p[b->pos>>3]>>(b->pos&7))&1:0;b->pos++;return v;}
static u32 bits(Bits*b,int n){u32 v=0;for(int i=0;i<n;i++)v|=bit(b)<<i;return v;}
#define NODE 0x80000000u
typedef struct{u32 t[1024];u32 n;}Small;
static u32 stree(Bits*b,Small*s,int d){if(s->n>=1023||d>600)return 0;if(!bit(b)){s->t[s->n++]=bits(b,8);return 1;}u32 a=s->n++;u32 r=stree(b,s,d+1);s->t[a]=NODE|r;return r+1+stree(b,s,d+1);}
static void sread(Bits*b,Small*s){s->n=0;if(bit(b)){stree(b,s,0);bit(b);}else{s->t[0]=0;s->n=1;}}
static u32 sget(Bits*b,const Small*s){u32 i=0;while(s->t[i]&NODE&&i<1023){if(bit(b))i+=s->t[i]&~NODE;i++;if(i>=1024)return 0;}return s->t[i]&255;}
typedef struct{u32*t;u32 n,cap,last[3];}Big;
typedef struct{Big*g;Small*lo,*hi;u32 esc[3];}Bctx;
static u32 btree(Bits*b,Bctx*x,int d){Big*g=x->g;if(g->n>=g->cap||d>600)return 0;if(!bit(b)){u32 v=sget(b,x->lo);v|=sget(b,x->hi)<<8;for(int i=0;i<3;i++)if(v==x->esc[i]){g->last[i]=g->n;v=0;break;}g->t[g->n++]=v;return 1;}
    u32 a=g->n++;u32 r=btree(b,x,d+1);g->t[a]=NODE|r;return r+1+btree(b,x,d+1);}
static void bread(Bits*b,Big*g,u32 size){g->cap=size/4+16;g->t=calloc(g->cap+4,4);g->n=0;for(int i=0;i<3;i++)g->last[i]=~0u;static Small lo,hi;
    if(bit(b)){sread(b,&lo);sread(b,&hi);Bctx x={g,&lo,&hi,{0}};for(int i=0;i<3;i++)x.esc[i]=bits(b,16);btree(b,&x,0);bit(b);}else g->n=1;
    for(int i=0;i<3;i++)if(g->last[i]==~0u)g->last[i]=g->n++;}
static u32 bget(Bits*b,Big*g){u32 i=0;while(g->t[i]&NODE){if(bit(b))i+=g->t[i]&~NODE;i++;if(i>=g->cap)return 0;}u32 v=g->t[i];if(v!=g->t[g->last[0]]){g->t[g->last[2]]=g->t[g->last[1]];g->t[g->last[1]]=g->t[g->last[0]];g->t[g->last[0]]=v;}return v;}
typedef struct{u8*d;u32 n;int w,h,dbl,frames;u32 ms100,rate[7];bool v4;u32*fsz;u8*ft;u32*foff;Big mmap,mclr,full,type;u8*pix;u8 pal[768];u32 frame,t0;u32 dst;int dx,dy,dp,dh;bool rev;bool sent;SDL_AudioStream*au;bool sound;}Movie;
static Movie*mv[8];
static Movie*M_(u32 h){return h?mv[L32(h+1024)&7]:0;}
static u32 u4(const u8*p){u32 v;memcpy(&v,p,4);return v;}
static void audio(Movie*m,u32 rate,const u8*p,u32 n){static Small t[4];if(!m->sound||!(rate&0x40000000u))return;bool wide=(rate&0x20000000u)!=0,st=(rate&0x10000000u)!=0;
    if(!m->au){SDL_AudioSpec w={wide?SDL_AUDIO_S16LE:SDL_AUDIO_U8,st?2:1,(int)(rate&0xffffff)};m->au=SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,&w,0,0);if(!m->au){m->sound=false;return;}SDL_ResumeAudioStreamDevice(m->au);}
    if(!(rate&0x80000000u)){SDL_PutAudioStreamData(m->au,p,(int)n);return;}
    if(n<5)return;u32 un=u4(p);if(un>1<<22)return;Bits b={p+4,n-4,0};if(!bit(&b))return;u32 s=bit(&b),w=bit(&b);for(u32 i=0;i<(1u<<(s+w));i++)sread(&b,&t[i]);u8*o=malloc(un+8);u32 k=0;
    if(w){s16 pr[2];for(int i=(int)s;i>=0;i--){u32 v=bits(&b,16);pr[i]=(s16)((v>>8)|(v<<8));}for(u32 i=0;i<=s;i++){memcpy(o+k,&pr[i],2);k+=2;}for(u32 i=0;k+2<=un;i++){u32 c=i&s;u32 v=sget(&b,&t[2*c]);v|=sget(&b,&t[2*c+1])<<8;pr[c]=(s16)(pr[c]+(s16)v);memcpy(o+k,&pr[c],2);k+=2;}}
    else{u8 pr[2];for(int i=(int)s;i>=0;i--)pr[i]=(u8)bits(&b,8);for(u32 i=0;i<=s;i++)o[k++]=pr[i];for(u32 i=0;k<un;i++){u32 c=i&s;pr[c]=(u8)(pr[c]+sget(&b,&t[c]));o[k++]=pr[c];}}
    SDL_PutAudioStreamData(m->au,o,(int)k);free(o);}
static bool decode(Movie*m){const u8*p=m->d+m->foff[m->frame],*e=p+(m->fsz[m->frame]&~3u);if(e>m->d+m->n)return false;u8 ft=m->ft[m->frame];bool np=false;
    if(ft&1){const u8*q=p+1,*pe=p+p[0]*4;u8 old[768];memcpy(old,m->pal,768);u32 i=0;while(i<256&&q<pe){u8 t=*q++;if(t&0x80)i+=(t&0x7f)+1u;else if(t&0x40){u32 o=*q++,c=(t&0x3f)+1u;while(c--&&i<256&&o<256){memcpy(m->pal+3*i++,old+3*o++,3);}}else{u8 v[3]={t,(u8)(q[0]&63),(u8)(q[1]&63)};q+=2;for(int k=0;k<3;k++)m->pal[3*i+(u32)k]=(u8)((v[k]<<2)|(v[k]>>4));i++;}}p=pe;np=true;}
    for(int i=0;i<7;i++)if(ft&(2<<i)){u32 n=u4(p);if(n<4||n>(u32)(e-p))return np;audio(m,m->rate[i],p+4,n-4);p+=n;}
    Bits b={p,(u32)(e-p),0};Big*all[4]={&m->mmap,&m->mclr,&m->full,&m->type};for(int i=0;i<4;i++)for(int k=0;k<3;k++)all[i]->t[all[i]->last[k]]=0;
    int bw=m->w/4,nb=bw*(m->h/4),k=0;while(k<nb&&(b.pos>>3)<b.n){u32 t=bget(&b,&m->type);int r=(t>>2)&63;r=r<59?r+1:128<<(r-59);int mode=0;if((t&3)==1&&m->v4){if(bit(&b))mode=1;else if(bit(&b))mode=2;}
        if((t&3)==2){k+=r;continue;}
        for(;r--&&k<nb;k++){u8*o=m->pix+(k/bw)*4*m->w+(k%bw)*4;int w=m->w;switch(t&3){
            case 0:{u32 c=bget(&b,&m->mclr),mp=bget(&b,&m->mmap);for(int y=0;y<4;y++)for(int x=0;x<4;x++,mp>>=1)o[y*w+x]=(u8)(mp&1?c>>8:c);break;}
            case 1:if(mode==0)for(int y=0;y<4;y++){u32 a=bget(&b,&m->full);o[y*w+2]=(u8)a;o[y*w+3]=(u8)(a>>8);a=bget(&b,&m->full);o[y*w]=(u8)a;o[y*w+1]=(u8)(a>>8);}
                else if(mode==1)for(int y=0;y<4;y+=2){u32 a=bget(&b,&m->full);for(int z=0;z<2;z++){u8*q=o+(y+z)*w;q[0]=q[1]=(u8)a;q[2]=q[3]=(u8)(a>>8);}}
                else for(int y=0;y<4;y+=2){u32 a=bget(&b,&m->full),a2=bget(&b,&m->full);for(int z=0;z<2;z++){u8*q=o+(y+z)*w;q[0]=(u8)a;q[1]=(u8)(a>>8);q[2]=(u8)a2;q[3]=(u8)(a2>>8);}}break;
            case 3:for(int y=0;y<4;y++)memset(o+y*w,(int)(t>>8)&255,4);break;}}}
    return np;}
static u32 smk_open(CPU*c){char p[1100];if(A(0)<0x10000||!host_path(GS(A(0)),p,sizeof p,false)){LOG("movie not found");return 0;}FILE*f=fopen(p,"rb");if(!f)return 0;fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);u8*d=malloc((size_t)n+8);bool ok=n>104&&fread(d,1,(size_t)n,f)==(size_t)n;fclose(f);
    int s;for(s=1;s<8&&mv[s];s++);if(!ok||s==8||memcmp(d,"SMK",3)){LOG("%s is not a Smacker movie",p);free(d);return 0;}
    Movie*m=calloc(1,sizeof*m);m->d=d;m->n=(u32)n;m->v4=d[3]=='4';m->w=(int)u4(d+4);m->h=(int)u4(d+8);m->frames=(int)u4(d+12);m->dbl=u4(d+20)&6?2:1; /* line-doubled or interlaced: the library reports the full height */ s32 r=(s32)u4(d+16);m->ms100=r>0?(u32)r*100:r<0?(u32)-r:10000;int nf=m->frames+(int)(u4(d+20)&1);for(int i=0;i<7;i++)m->rate[i]=u4(d+72+4*i);
    if(m->w<=0||m->h<=0||m->w>4096||m->h>4096||nf<=0||104+(s64)nf*5>n){free(d);free(m);return 0;}
    m->fsz=(u32*)malloc(4*(size_t)nf);memcpy(m->fsz,d+104,4*(size_t)nf);m->ft=d+104+4*nf;u32 ts=u4(d+52),o=104+5*(u32)nf;Bits b={d+o,ts,0};bread(&b,&m->mmap,u4(d+56));bread(&b,&m->mclr,u4(d+60));bread(&b,&m->full,u4(d+64));bread(&b,&m->type,u4(d+68));
    o+=ts;m->foff=malloc(4*(size_t)nf);for(int i=0;i<nf;i++){m->foff[i]=o;o+=m->fsz[i]&~3u;}m->pix=calloc(1,(size_t)(m->w*(m->h+4)));m->sound=(A(1)&0xfe000)!=0;mv[s]=m;m->t0=now_ms();
    u32 h=galloc(1040);memcpy(G(h),d,104);P32(h+16,m->ms100/100);P32(h+8,(u32)(m->h*m->dbl));P32(h+1024,(u32)s);LOG("movie %s %dx%d, %d frames",p,m->w,m->h,m->frames);return h;}
static u32 smk_close(CPU*c){Movie*m=M_(A(0));if(!m)return 0;if(m->au)SDL_DestroyAudioStream(m->au);mv[L32(A(0)+1024)&7]=0;free(m->d);free(m->fsz);free(m->foff);free(m->pix);free(m->mmap.t);free(m->mclr.t);free(m->full.t);free(m->type.t);free(m);gfree(A(0));return 0;}
static u32 smk_do(CPU*c){u32 h=A(0);Movie*m=M_(h);if(!m)return 0;if((int)m->frame<m->frames){bool np=decode(m);P32(h+104,np);if(np)memcpy(G(h+108),m->pal,768);}
    int H=m->h*m->dbl;if(m->dst&&m->dx+m->w<=m->dp)for(int y=0;y<H;y++){u32 a=m->dst+(u32)((m->dy+(m->rev?H-1-y:y))*m->dp+m->dx);if(mem_ok(a,(u32)m->w))memcpy(G(a),m->pix+y/m->dbl*m->w,(size_t)m->w);}m->sent=false;return 0;}
static u32 smk_next(CPU*c){Movie*m=M_(A(0));if(m){m->frame++;if((int)m->frame>=m->frames)m->frame=0;P32(A(0)+884,m->frame);if(!m->frame)m->t0=now_ms();}return 0;}
static u32 smk_wait(CPU*c){Movie*m=M_(A(0));win_flush();if(!m)return 0;u32 due=(u32)((u64)m->frame*m->ms100/100);if(now_ms()-m->t0<due){gil_unlock();SDL_Delay(1);gil_lock();return 1;}return 0;}
static u32 smk_tobuf(CPU*c){Movie*m=M_(A(0));if(m){m->dx=(int)A(1);m->dy=(int)A(2);m->dp=(int)A(3);m->dh=(int)A(4);m->dst=A(5);m->rev=A(6)&1;}return 0;}
static u32 smk_rect(CPU*c){u32 h=A(0);Movie*m=M_(h);if(!m||m->sent)return 0;m->sent=true;P32(h+896,0);P32(h+900,0);P32(h+904,(u32)m->w);P32(h+908,(u32)(m->h*m->dbl));return 1;}
static u32 smk_sound(CPU*c){Movie*m=M_(A(0));if(m){m->sound=A(1)!=0;if(m->au){if(A(1))SDL_ResumeAudioStreamDevice(m->au);else SDL_PauseAudioStreamDevice(m->au);}}return 0;}
static u32 smk_goto(CPU*c){Movie*m=M_(A(0));if(m){m->frame=A(1)?A(1)-1:0;m->t0=now_ms()-(u32)((u64)m->frame*m->ms100/100);}return 0;}
static u32 zero(CPU*c){(void)c;return 0;} static u32 one(CPU*c){(void)c;return 1;}
__attribute__((constructor)) static void reg(void){static const struct{const char*n;int a;HleFn f;}t[]={{"#14",3,smk_open},{"#18",1,smk_close},{"#19",1,smk_do},{"#21",1,smk_next},{"#32",1,smk_wait},{"#23",7,smk_tobuf},{"#28",2,smk_rect},{"#17",2,smk_sound},{"#27",2,smk_goto},{"#2",6,zero},{"#5",3,zero},{"#15",1,zero},{"#20",2,zero},{"#25",4,zero},{"#38",1,one}};
    for(unsigned i=0;i<sizeof t/sizeof*t;i++)hle_reg("smackw32",t[i].n,t[i].a,t[i].f);}
