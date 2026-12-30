#pragma once
#include "cpu.h"
#include <stdbool.h>
typedef struct{const u8*d;u32 n,start,pos,rate;int nres,vo[2];u8 res[4096],sfl[2][22],sfs[2][13][3];float ov[2][32][18],v[2][1024];}Mp3;
bool mp3_open(Mp3*m,const u8*d,u32 n);      // d must stay valid
int mp3_frame(Mp3*m,float*out);             // decodes 1152 interleaved stereo frames; 0 at the end
u32 mp3_samples(Mp3*m); void mp3_seek(Mp3*m,u32 sample);
