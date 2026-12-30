#!/bin/sh
# mp3test.sh <workdir> <file.mp3>...: compares the decoder with ffmpeg (needs ffmpeg)
W=$1; shift; H=$(cd "$(dirname "$0")" && pwd); mkdir -p "$W"
cat > "$W/t.c" <<'C'
#include "mp3.h"
#include <stdio.h>
#include <stdlib.h>
int main(int c,char**v){FILE*f=fopen(v[1],"rb");fseek(f,0,2);long n=ftell(f);rewind(f);u8*d=malloc(n);fread(d,1,n,f);static Mp3 m;if(!mp3_open(&m,d,(u32)n))return puts("open failed"),1;
 u32 tot=mp3_samples(&m),cap=tot+4608;float*a=calloc(cap,8);u32 k=0;while(k+1152<=cap&&mp3_frame(&m,a+2*k))k+=1152;
 float*r=calloc(cap,8);u32 q=(u32)fread(r,8,cap,stdin);double best=1e9;int bo=0;
 for(int o=-2400;o<=2400;o++){double e=0;u32 cnt=0;for(u32 i=400000;i<420000&&i+2400<k&&i+2400<q;i++){double x=a[2*(i+o)]-r[2*i];e+=x*x;cnt++;}if(cnt&&e/cnt<best)best=e/cnt,bo=o;}
 double e=0,s=0,mx=0;u32 cnt=0;for(u32 i=3000;i<q&&i+bo<k;i++)for(int h=0;h<2;h++){double x=a[2*(i+bo)+h]-r[2*i+h];e+=x*x;s+=r[2*i+h]*r[2*i+h];if(fabs(x)>mx)mx=fabs(x);cnt++;}
 double db=10*log10((s+1e-30)/(e+1e-30));printf("%s: %u samples (ffmpeg %u), offset %d, SNR %.1f dB, largest error %.6f %s\n",v[1],k,q,bo,db,mx,db>80?"ok":"FAIL");return db<=80;}
C
cc -O2 -w -I"$H/../runtime" "$W/t.c" "$H/../runtime/mp3.c" -lm -o "$W/t" || exit 1
for f in "$@"; do (ffmpeg -v error -i "$f" -f f32le -ac 2 - | "$W/t" "$f") & done; wait
