// MPEG-1 Layer III decoder for the game's music files. Written from the standard; tests/mp3test.sh compares it with ffmpeg.
#include "mp3.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "mp3tab.h"
typedef struct{const u16*c;const u8*l;int w;s16*tree;}Huf;   // tree[2*n+bit]: >0 child, <=0 leaf -value
static Huf H[34];static bool ready;
static float D[512],cs[8],ca[8],mdct36[18][36],mdct12[6][12],win[4][36],synth[64][32],p43[8207];
static const u8 linb[32]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1,2,3,4,6,8,10,13,4,5,6,7,8,9,11,13};
static const u16 SL[3][23]={{0,4,8,12,16,20,24,30,36,44,52,62,74,90,110,134,162,196,238,288,342,418,576},{0,4,8,12,16,20,24,30,36,42,50,60,72,88,106,128,156,190,230,276,330,384,576},{0,4,8,12,16,20,24,30,36,44,54,66,82,102,126,156,194,240,296,364,448,550,576}};
static const u8 SS[3][14]={{0,4,8,12,16,22,30,40,52,66,84,106,136,192},{0,4,8,12,16,22,28,38,50,64,80,100,126,192},{0,4,8,12,16,22,30,42,58,78,104,138,180,192}};
static const u8 slen[2][16]={{0,0,0,0,3,1,1,1,2,2,2,3,3,3,4,4},{0,1,2,3,0,1,2,3,1,2,3,1,2,3,2,3}},pretab[22]={0,0,0,0,0,0,0,0,0,0,0,1,1,1,1,2,2,3,3,3,2,0};
static const u16 rates[3]={44100,48000,32000},kbps[15]={0,32,40,48,56,64,80,96,112,128,160,192,224,256,320};
static void hset(int t,const u16*c,const u8*l,int w,int n){s16*T=calloc((size_t)n*4+8,2);int nn=1;
    for(int i=0;i<n;i++){int p=0;for(int b=l[i]-1;b>=0;b--){int k=2*p+((c[i]>>b)&1);if(!b)T[k]=(s16)-(i+1);else{if(!T[k])T[k]=(s16)nn++;p=T[k];}}}H[t]=(Huf){c,l,w,T};}
static void init(void){if(ready)return;ready=true;
#define HT(t,w) hset(t,hc##t,hl##t,w,(int)sizeof hl##t);
    HT(1,2)HT(2,3)HT(3,3)HT(5,4)HT(6,4)HT(7,6)HT(8,6)HT(9,6)HT(10,8)HT(11,8)HT(12,8)HT(13,16)HT(15,16)HT(16,16)HT(24,16)HT(32,16)HT(33,16)
    for(int i=17;i<24;i++)H[i]=H[16];for(int i=25;i<32;i++)H[i]=H[24];
    for(int i=0;i<=256;i++){float v=(float)dwin[i]/65536;D[i]=v;if(i&63)v=-v;if(i)D[512-i]=v;}
    static const double ci[8]={-0.6,-0.535,-0.33,-0.185,-0.095,-0.041,-0.0142,-0.0037};for(int i=0;i<8;i++){double s=sqrt(1+ci[i]*ci[i]);cs[i]=(float)(1/s);ca[i]=(float)(ci[i]/s);}
    for(int k=0;k<18;k++)for(int i=0;i<36;i++)mdct36[k][i]=(float)cos(M_PI/72*(2*i+19)*(2*k+1));
    for(int k=0;k<6;k++)for(int i=0;i<12;i++)mdct12[k][i]=(float)cos(M_PI/24*(2*i+7)*(2*k+1));
    for(int i=0;i<36;i++){win[0][i]=(float)sin(M_PI/36*(i+.5));win[1][i]=(float)(i<18?sin(M_PI/36*(i+.5)):i<24?1:i<30?sin(M_PI/12*(i-18+.5)):0);win[3][i]=(float)(i<6?0:i<12?sin(M_PI/12*(i-6+.5)):i<18?1:sin(M_PI/36*(i+.5)));if(i<12)win[2][i]=(float)sin(M_PI/12*(i+.5));}
    for(int i=0;i<64;i++)for(int k=0;k<32;k++)synth[i][k]=(float)cos((16+i)*(2*k+1)*M_PI/64);
    for(int i=0;i<8207;i++)p43[i]=(float)pow(i,4.0/3);}
typedef struct{const u8*p;u32 pos,end;}Bits;
static u32 gb(Bits*b,int n){u32 v=0;while(n--){v<<=1;if(b->pos<b->end)v|=(b->p[b->pos>>3]>>(7-(b->pos&7)))&1;b->pos++;}return v;}
static int huf(Bits*b,const Huf*h){int p=0;for(int i=0;i<24;i++){int v=h->tree[2*p+(int)gb(b,1)];if(v<0)return -v-1;if(!v)return 0;p=v;}return 0;}
typedef struct{int p23,big,gain,sfc,ws,bt,mix,tab[3],sbg[3],r0,r1,pre,sfs,c1;}Gr;
static int header(const u8*h,int*ri,int*kb,int*mode,int*ext,int*len){if(h[0]!=0xff||(h[1]&0xfe)!=0xfa)return 0;int b=h[2]>>4,r=(h[2]>>2)&3;if(!b||b==15||r==3)return 0;*ri=r;*kb=kbps[b];*mode=h[3]>>6;*ext=(h[3]>>4)&3;*len=144000*kbps[b]/rates[r]+((h[2]>>1)&1);return 1;}
static u32 sync(Mp3*m,u32 p){int a,b,c,d,l,l2;for(;p+4<=m->n;p++){if(!header(m->d+p,&a,&b,&c,&d,&l))continue;if(p+(u32)l+4<=m->n&&!header(m->d+p+l,&a,&b,&c,&d,&l2))continue;return p;}return m->n;}
bool mp3_open(Mp3*m,const u8*d,u32 n){init();memset(m,0,sizeof*m);m->d=d;m->n=n;if(n>10&&!memcmp(d,"ID3",3))m->start=10+((u32)(d[6]&127)<<21|(u32)(d[7]&127)<<14|(u32)(d[8]&127)<<7|(d[9]&127));m->start=sync(m,m->start);m->pos=m->start;if(m->start>=n)return false;
    int r,k,md,e,l;header(d+m->start,&r,&k,&md,&e,&l);m->rate=rates[r];u32 p=m->start+(u32)(4+((d[m->start+1]&1)?0:2)+(md==3?17:32));if(p+4<n&&(!memcmp(d+p,"Xing",4)||!memcmp(d+p,"Info",4)))m->pos=m->start+=(u32)l;return true;}
u32 mp3_samples(Mp3*m){u32 p=m->start,c=0;int r,k,md,e,l;while(p+4<=m->n){if(!header(m->d+p,&r,&k,&md,&e,&l)){p=sync(m,p+1);continue;}p+=(u32)l;if(p<=m->n)c++;}return c*1152;}
void mp3_seek(Mp3*m,u32 s){u32 f=s/1152,p=m->start;int r,k,md,e,l;f=f>4?f-4:0;while(f&&p+4<=m->n){if(!header(m->d+p,&r,&k,&md,&e,&l)){p=sync(m,p+1);continue;}p+=(u32)l;f--;}m->pos=p;m->nres=0;memset(m->ov,0,sizeof m->ov);memset(m->v,0,sizeof m->v);
    float t[2304];for(int i=0;i<4&&s/1152>=4;i++)mp3_frame(m,t);}
static void band(Mp3*m,int ch,const float*S,float*out){float*V=m->v[ch];int o=m->vo[ch]=(m->vo[ch]-64)&1023;
    for(int i=0;i<64;i++){float a=0;for(int k=0;k<32;k++)a+=synth[i][k]*S[k];V[o+i]=a;}
    for(int j=0;j<32;j++){float a=0;for(int i=0;i<8;i++)a+=V[(o+128*i+j)&1023]*D[64*i+j]+V[(o+128*i+96+j)&1023]*D[64*i+32+j];out[2*j+ch]=a;}}
int mp3_frame(Mp3*m,float*out){ // 1152 interleaved stereo frames, 0 at the end
    int ri,kb,mode,ext,len;while(m->pos+4<=m->n&&!header(m->d+m->pos,&ri,&kb,&mode,&ext,&len))m->pos=sync(m,m->pos+1);
    if(m->pos+4>m->n||m->pos+(u32)len>m->n)return 0;
    const u8*f=m->d+m->pos;m->pos+=(u32)len;m->rate=rates[ri];int nch=mode==3?1:2,hs=4+((f[1]&1)?0:2),ss=nch==1?17:32;if(len<hs+ss)return 1152;
    Bits b={f+hs,0,(u32)ss*8};u32 back=gb(&b,9);gb(&b,nch==1?5:3);u8 scfsi[2][4];Gr G[2][2];
    for(int c=0;c<nch;c++)for(int i=0;i<4;i++)scfsi[c][i]=(u8)gb(&b,1);
    for(int g=0;g<2;g++)for(int c=0;c<nch;c++){Gr*q=&G[g][c];memset(q,0,sizeof*q);q->p23=(int)gb(&b,12);q->big=(int)gb(&b,9);q->gain=(int)gb(&b,8);q->sfc=(int)gb(&b,4);q->ws=(int)gb(&b,1);
        if(q->ws){q->bt=(int)gb(&b,2);q->mix=(int)gb(&b,1);for(int i=0;i<2;i++)q->tab[i]=(int)gb(&b,5);for(int i=0;i<3;i++)q->sbg[i]=(int)gb(&b,3);q->r0=q->bt==2&&!q->mix?8:7;q->r1=36;}
        else{for(int i=0;i<3;i++)q->tab[i]=(int)gb(&b,5);q->r0=(int)gb(&b,4);q->r1=(int)gb(&b,3);}
        q->pre=(int)gb(&b,1);q->sfs=(int)gb(&b,1);q->c1=(int)gb(&b,1);}
    // bit reservoir
    int body=len-hs-ss;bool ok=back<=(u32)m->nres;if(ok)memmove(m->res,m->res+m->nres-back,back);u32 have=ok?back:0;if(!ok){int keep=m->nres;if(keep>511)memmove(m->res,m->res+keep-511,511),keep=511;memcpy(m->res+keep,f+hs+ss,(size_t)body);m->nres=keep+body;memset(out,0,2304*sizeof(float));return 1152;}
    memcpy(m->res+have,f+hs+ss,(size_t)body);m->nres=(int)have+body;b=(Bits){m->res,0,(u32)m->nres*8};
    for(int g=0;g<2;g++){static _Thread_local float x[2][576];static _Thread_local int is[576];u8 sfl[2][22],sfs[2][13][3];int top[2]={0,0};
        for(int c=0;c<nch;c++){Gr*q=&G[g][c];u32 end=b.pos+(u32)q->p23;u8*L=m->sfl[c];u8(*W)[3]=m->sfs[c];int s1=slen[0][q->sfc],s2=slen[1][q->sfc];bool sh=q->ws&&q->bt==2;
            if(sh){int k=0;if(q->mix){for(int i=0;i<8;i++)L[i]=(u8)gb(&b,s1);k=3;}for(int i=k;i<12;i++)for(int w=0;w<3;w++)W[i][w]=(u8)gb(&b,i<6?s1:s2);W[12][0]=W[12][1]=W[12][2]=0;}
            else{static const u8 e[5]={0,6,11,16,21};for(int k=0;k<4;k++)if(!g||!scfsi[c][k])for(int i=e[k];i<e[k+1];i++)L[i]=(u8)gb(&b,k<2?s1:s2);L[21]=0;}
            memcpy(sfl[c],L,22);memcpy(sfs[c],W,39);
            int i=0,R[3];if(q->ws){R[0]=36;R[1]=576;}else{R[0]=SL[ri][q->r0+1];int z=q->r0+q->r1+2;R[1]=SL[ri][z>22?22:z];}R[2]=576;int big=q->big*2;if(big>576)big=576;
            for(int r=0;r<3;r++){const Huf*h=&H[q->tab[r]];int lb=linb[q->tab[r]];for(;i<R[r]&&i<big;i+=2){int u=0,v=0;if(h->tree){int t=huf(&b,h);u=t/h->w;v=t%h->w;if(u==15&&lb)u+=(int)gb(&b,lb);if(u&&gb(&b,1))u=-u;if(v==15&&lb)v+=(int)gb(&b,lb);if(v&&gb(&b,1))v=-v;}is[i]=u;is[i+1]=v;}}
            const Huf*h=&H[32+q->c1];while(i+4<=576&&b.pos<end){int t=huf(&b,h),v[4];for(int k=0;k<4;k++){v[k]=(t>>(3-k))&1;if(v[k]&&gb(&b,1))v[k]=-1;}if(b.pos>end)break;for(int k=0;k<4;k++)is[i++]=v[k];}
            top[c]=i;while(i<576)is[i++]=0;b.pos=end;
            // requantise
            float mult=q->sfs?1.f:.5f;int lim=!sh?576:q->mix?36:0,k=0;for(int j=0;j<lim;j++){while(j>=SL[ri][k+1])k++;int a=abs(is[j]);x[c][j]=a?(is[j]<0?-1.f:1.f)*p43[a>8206?8206:a]*exp2f((float)(q->gain-210)/4-mult*(float)(L[k]+(q->pre?pretab[k]:0))):0;}
            if(sh)for(int s=q->mix?3:0;s<13;s++){int lo=SS[ri][s],n=SS[ri][s+1]-lo;for(int w=0;w<3;w++){float gn=exp2f((float)(q->gain-210-8*q->sbg[w])/4-mult*(float)W[s][w]);for(int j=0;j<n;j++){int v=is[3*lo+w*n+j],a=abs(v);x[c][3*(lo+j)+w]=(v<0?-1.f:1.f)*p43[a>8206?8206:a]*gn;}}}
        }
        if(nch==2&&mode==1&&ext){Gr*q=&G[g][1];bool sh=q->ws&&q->bt==2,ms=ext&2;u8 pos[576];memset(pos,7,576); // 7: no intensity coding
            if(ext&1){int last=top[1];while(last>0&&x[1][last-1]==0&&!sh)last--;
                if(!sh){for(int k=0;k<22;k++)if(SL[ri][k]>=last)memset(pos+SL[ri][k],k<21?sfl[1][k]:sfl[1][20],(size_t)(SL[ri][k+1]-SL[ri][k]));}
                else for(int w=0;w<3;w++)for(int s=12;s>=(q->mix?3:0);s--){int lo=SS[ri][s],n=SS[ri][s+1]-lo;bool z=true;for(int j=0;j<n;j++)if(x[1][3*(lo+j)+w]!=0)z=false;if(!z)break;for(int j=0;j<n;j++)pos[3*(lo+j)+w]=sfs[1][s<12?s:11][w];}}
            for(int i=0;i<576;i++){if(pos[i]<7){float t=tanf((float)pos[i]*(float)(M_PI/12)),l=x[0][i];if(pos[i]==6){x[0][i]=l;x[1][i]=0;}else{x[0][i]=l*t/(1+t);x[1][i]=l/(1+t);}}
                else if(ms){float a=x[0][i],d=x[1][i];x[0][i]=(a+d)*.70710678f;x[1][i]=(a-d)*.70710678f;}}}
        for(int c=0;c<nch;c++){Gr*q=&G[g][c];bool sh=q->ws&&q->bt==2;int sb=sh?(q->mix?2:0):32;float*X=x[c],T[32][18];
            for(int s=1;s<sb;s++)for(int i=0;i<8;i++){float u=X[18*s-1-i],d=X[18*s+i];X[18*s-1-i]=u*cs[i]-d*ca[i];X[18*s+i]=d*cs[i]+u*ca[i];}
            for(int s=0;s<32;s++){float o[36]={0};const float*I=X+18*s;int bt=q->ws&&!(q->mix&&s<2)?q->bt:0;
                if(bt==2)for(int w=0;w<3;w++)for(int i=0;i<12;i++){float a=0;for(int k=0;k<6;k++)a+=I[3*k+w]*mdct12[k][i];o[6+6*w+i]+=a*win[2][i];}
                else for(int i=0;i<36;i++){float a=0;for(int k=0;k<18;k++)a+=I[k]*mdct36[k][i];o[i]=a*win[bt][i];}
                for(int i=0;i<18;i++){T[s][i]=o[i]+m->ov[c][s][i];if(s&i&1)T[s][i]=-T[s][i];m->ov[c][s][i]=o[18+i];}}
            for(int i=0;i<18;i++){float S[32];for(int s=0;s<32;s++)S[s]=T[s][i];band(m,c,S,out+2*(g*576+i*32)+0);}}
    }
    if(nch==1)for(int i=0;i<1152;i++)out[2*i+1]=out[2*i];
    return 1152;}
