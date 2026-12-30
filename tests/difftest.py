#!/usr/bin/env python3
"""Differential test: each instruction form runs natively (x86_64) and through lift.py on random state.
Needs clang able to target x86_64 and a host (or Rosetta) able to run it."""
import sys,os,subprocess,random,itertools
H=os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0,H+'/../recomp')
from lift import *
wd=sys.argv[1]; os.makedirs(wd,exist_ok=True)
A=[]  # (asm text, undefined flag mask)
OF,CF,AF,PF,ZF,SF=0x800,1,0x10,4,0x40,0x80
r={32:('eax','ecx'),16:('ax','cx'),8:('al','ch')}
for n in(32,16,8):
    a,b=r[n]; pt={32:'dword',16:'word',8:'byte'}[n]
    for m in 'add sub cmp and or xor test adc sbb'.split():
        A.append((f'{m} {a}, {b}',0)); A.append((f'{m} {pt} ptr [rsi+8], {b}',0)); A.append((f'{m} {a}, 0x71',0))
        if n==8: A.append((f'{m} ah, bl',0))
    for m in 'inc dec neg not'.split(): A.append((f'{m} {a}',0)); A.append((f'{m} {pt} ptr [rsi+4]',0))
    for m in 'shl shr sar rol ror rcl rcr'.split():
        for k in(1,3,7): A.append((f'{m} {a}, {k}',0 if k==1 else OF))
        A.append((f'{m} {a}, cl',OF|(CF if n<32 else 0)))
    for m in('mul','imul'): A.append((f'{m} {b}',SF|ZF|PF))
    A.append((f'xchg {a}, {b}',0)); A.append((f'xchg {pt} ptr [rsi+4], {a}',0))
    if n>8: A.append((f'imul {a}, {b}',SF|ZF|PF)); A.append((f'imul {a}, {b}, 0x35',SF|ZF|PF))
    s={8:'b',16:'w',32:'d'}[n]
    for d in('cld','std'):
        for x in(f'rep movs{s}',f'rep stos{s}',f'movs{s}',f'stos{s}',f'repne scas{s}',f'repe scas{s}',f'repe cmps{s}',f'repne cmps{s}',f'lods{s}',f'scas{s}'):
            A.append((f'and ecx, 7; {d}; {x}; cld',0))
A+= [(f'{m} eax, ecx, {k}',OF) for m in('shld','shrd') for k in(1,9,'cl')]
A+= [(f'movsx eax, {x}',0) for x in('cl','cx','ch')]+[(f'movzx eax, {x}',0) for x in('cl','cx','bh')]+[('movsx ax, cl',0),('movzx dx, ch',0)]
A+= [(x,0) for x in('cdq','cwde','cwd','cbw','lahf','sahf','cmc','clc','stc','bswap eax','lea eax, [ecx+edx*4+0x1234]','bt eax, ecx','bts eax, ecx')]
A[-2]=(A[-2][0],OF|SF|ZF|PF); A[-1]=(A[-1][0],OF|SF|ZF|PF)
for cc in 'o no b ae e ne be a s ns p np l ge le g'.split(): A+=[(f'set{cc} al',0),(f'cmov{cc} eax, edx',0),(f'cmp eax, ecx; set{cc} dl',0),(f'cmp al, ch; set{cc} dl',0),(f'add ax, cx; set{cc} dl',0)]
A+=[('mov edx, 0; or ecx, 1; div ecx',OF|SF|ZF|PF|CF),('cdq; or ecx, 1; and eax,0x7fffffff; cdq; idiv ecx',OF|SF|ZF|PF|CF),('xor edx, edx; or cx, 1; div cx',OF|SF|ZF|PF|CF),
    ('and ax, 0x7f; or cl, 1; idiv cl',OF|SF|ZF|PF|CF),('and eax, 0xff; or cl, 1; div cl',OF|SF|ZF|PF|CF),('and ax,0x7fff; cwd; or cx,1; idiv cx',OF|SF|ZF|PF|CF)]
for m in('bt','bts','btr','btc'): A+=[(f'movsx eax, al; {m} dword ptr [rsi], eax',OF|SF|ZF|PF),(f'{m} dword ptr [rsi+4], 7',OF|SF|ZF|PF)]
# x87: load two finite doubles, operate, store
P='fninit; mov word ptr [rsi+40], 0x27f; fldcw word ptr [rsi+40]; fild dword ptr [rsi]; fild dword ptr [rsi+4]; fld qword ptr [rsi+48]; '
E_='; fstp qword ptr [rsi+16]; fstp qword ptr [rsi+24]'
for m in 'fadd fmul fsub fsubr fdiv fdivr'.split():
    A+=[(P+f'{m} st(0), st(1)'+E_,0),(P+f'{m} st(2), st(0)'+E_+'; fstp qword ptr [rsi+32]',0),(P+f'{m}p st(1), st(0)'+E_,0),(P+f'{m} dword ptr [rsi+56]'+E_,0),(P+f'{m} qword ptr [rsi+48]'+E_,0)]
    A+=[(P+f'fi{m[1:]} dword ptr [rsi+4]'+E_,0),(P+f'fi{m[1:]} word ptr [rsi+4]'+E_,0)]
for m in('fcom st(1)','fcomp st(1)','fcompp','fcom dword ptr [rsi+56]','fcomp qword ptr [rsi+48]','fucom st(1)','fucompp','ftst'): A.append((P+m+'; fnstsw ax; and eax, 0x4500; fninit',0))
for m in('fchs','fabs','fxch st(1)','fxch st(2)','fld st(1)','fst st(1)','fstp st(2)','fld1','fldz','fldpi','fabs; fsqrt','frndint','fild qword ptr [rsi]; fistp qword ptr [rsi+32]'): A.append((P+m+E_,0))
for cw in(0x27f,0x67f,0xa7f,0xe7f): A.append((P+f'mov word ptr [rsi+40], {cw}; fldcw word ptr [rsi+40]; fist dword ptr [rsi+32]; fistp qword ptr [rsi+16]; fistp word ptr [rsi+24]; fninit',0))
A.append((P+'fstp dword ptr [rsi+16]; fstp st(0); fstp st(0)',0))
# xadd, cmpxchg, bit scans. After a cmpxchg only ZF is compared: Rosetta derives the others from dest-acc, Intel says acc-dest
for a,b,pt in(('eax','ecx','dword'),('ax','cx','word'),('al','ch','byte')):
    X=OF|CF|SF|PF; A+=[(f'xadd {a}, {b}',0),(f'xadd {pt} ptr [rsi+4], {b}',0),(f'cmpxchg {b}, {a.replace("a","d",1)}',X),(f'cmpxchg {pt} ptr [rsi+4], {b}',X),(f'mov {a}, {pt} ptr [rsi+4]; cmpxchg {pt} ptr [rsi+4], {b}',X)]
A+=[(f'or ecx, 0x100; {m} eax, ecx',CF|OF|SF|PF) for m in('bsf','bsr')]
# SSE/SSE2: xmm0 and xmm1 from memory, results back to memory. "raw" bits for integer forms, finite numbers for float ones
Q='movups xmm0, xmmword ptr [rsi]; movups xmm1, xmmword ptr [rsi+72]; '; Fq=Q+'cvtdq2ps xmm0, xmm0; cvtdq2ps xmm1, xmm1; '; Dq=Q+'cvtdq2pd xmm0, xmm0; cvtdq2pd xmm1, xmm1; '; W_='; movups xmmword ptr [rsi+16], xmm0'
ints=[f'p{o}{w}' for o in('add','sub') for w in 'bwdq']+[f'pcmp{o}{w}' for o in('eq','gt') for w in 'bwd']+'pand pandn por pxor andps andpd andnps andnpd orps xorps xorpd movaps movdqa movlhps movhlps movq movss movsd unpcklps unpckhps unpcklpd unpckhpd punpcklbw punpckhbw punpcklwd punpckhwd punpckldq punpckhdq punpcklqdq punpckhqdq packuswb packssdw pmullw pmaddwd pmuludq'.split()
A+=[(Q+f'{m} xmm0, xmm1'+W_,0) for m in ints]+[(Q+f'movaps xmm2, xmm1; {m} xmm2, xmm0; movaps xmm0, xmm2'+W_,0) for m in ints[:20]]
A+=[(Q+f'{m} xmm0, {k}'+W_,0) for m in('psrlw','psrld','psrlq','psllw','pslld','psllq','psraw','psrad','psrldq','pslldq') for k in(0,3,15,40)]
A+=[(Q+f'movd xmm1, ecx; pcmpeqd xmm3, xmm3; psrlq xmm3, 58; pand xmm1, xmm3; {m} xmm0, xmm1'+W_,0) for m in('psrlw','psrld','psrlq','psllw','pslld','psllq','psraw','psrad')]
A+=[(Q+f'{m} xmm0, xmm1, {k}'+W_,0) for m in('pshufd','pshuflw','pshufhw','shufps','shufpd') for k in(0,0x1b,0xd8,0x72)]
A+=[(Q+f'pinsrw xmm0, ecx, {k}; pextrw eax, xmm0, {7-k}'+W_,0) for k in(0,5)]+[(Q+x+W_,0) for x in('movmskps eax, xmm0','movmskpd eax, xmm0','pmovmskb eax, xmm0','movd xmm0, ecx; movd edx, xmm1','movss xmm0, dword ptr [rsi+4]','movsd xmm0, qword ptr [rsi+8]','movq xmm0, qword ptr [rsi+8]; movq qword ptr [rsi+32], xmm1','movlps xmm0, qword ptr [rsi+8]; movhps xmm0, qword ptr [rsi]; movhpd qword ptr [rsi+32], xmm1; movlpd qword ptr [rsi+40], xmm1','movss dword ptr [rsi+4], xmm1; movsd qword ptr [rsi+32], xmm1','movdqu xmmword ptr [rsi+32], xmm1')]
for t,q in(('ps',Fq),('ss',Fq),('pd',Dq),('sd',Dq)):
    A+=[(q+f'{m}{t} xmm0, xmm1'+W_,0) for m in('add','sub','mul','min','max')]+[(q+f'pcmpeqd xmm2, xmm2; psrld xmm2, 31; cvtdq2p{t[1]} xmm2, xmm2; orp{t[1]} xmm1, xmm2; div{t} xmm0, xmm1'+W_,0),(q+f'mulp{t[1]} xmm0, xmm0; sqrt{t} xmm0, xmm0'+W_,0)]
    A+=[(q+f'cmp{c}{t} xmm0, xmm1'+W_,0) for c in 'eq lt le unord neq nlt nle ord'.split()]+[(Q+f'cmp{c}{t} xmm0, xmm1'+W_,0) for c in('lt','unord','nle')]
A+=[(q+f'{m} xmm0, xmm1; set{c} al; setp dl',0) for q,m in((Fq,'comiss'),(Fq,'ucomiss'),(Dq,'comisd'),(Dq,'ucomisd'),(Q,'ucomiss'),(Q,'comisd')) for c in('a','b','e')]
A+=[(Fq+'cvtps2pd xmm0, xmm1'+W_,0),(Dq+'cvtpd2ps xmm0, xmm1'+W_,0),(Fq+'cvttps2dq xmm0, xmm1'+W_,0),(Fq+'cvtps2dq xmm0, xmm1'+W_,0),(Dq+'cvttpd2dq xmm0, xmm1'+W_,0),(Dq+'cvtpd2dq xmm0, xmm1'+W_,0),(Dq+'cvtsd2ss xmm0, xmm1'+W_,0),(Fq+'cvtss2sd xmm0, xmm1'+W_,0),(Q+'cvtsi2sd xmm0, ecx; cvtsi2ss xmm1, dword ptr [rsi+4]; movhlps xmm0, xmm1'+W_,0),
     (Fq+'cvttss2si eax, xmm0; cvtss2si edx, xmm1',0),(Dq+'cvttsd2si eax, xmm0; cvtsd2si edx, xmm1',0),(Dq+'mov ecx, 0x3fe00000; movd xmm2, ecx; psllq xmm2, 32; addsd xmm0, xmm2; cvttsd2si eax, xmm0; cvtsd2si edx, xmm0',0)]
src=['.intel_syntax noprefix\n.text\n']; 
bad=0; N=len(A)
for k,(t,_) in enumerate(A): src.append(f'.p2align 4\n.globl _n{k}\n_n{k}: {t.replace("; ",chr(10))}\nret\n')
open(wd+'/n.s','w').write(''.join(src))
def run(*c): 
    p=subprocess.run(c,capture_output=True,text=True)
    if p.returncode: print(p.stderr[:4000]); sys.exit('failed: '+' '.join(c[:6]))
    return p.stdout
C=['#include "cpu.h"\n']
for k,(t,_) in enumerate(A):
    t32=t.replace('rsi','esi').replace('rdi','edi')
    open(wd+'/one.s','a').write('') 
src32='.intel_syntax noprefix\n.text\n'+''.join(f'.p2align 4,0xf4\nn{k}: {t.replace("rsi","esi").replace("; ",chr(10))}\nret\n' for k,(t,_) in enumerate(A))
open(wd+'/m.s','w').write(src32); run('clang','--target=i386-linux-gnu','-c',wd+'/m.s','-o',wd+'/m.o')
import re
nm=run('nm',wd+'/m.o'); 
import struct
d=open(wd+'/m.o','rb').read(); sh=struct.unpack_from('<I',d,32)[0]; ne=struct.unpack_from('<H',d,48)[0]
secs=[struct.unpack_from('<10I',d,sh+40*i) for i in range(ne)]; tx=next(s for s in secs if s[1]==1 and s[2]&4 and s[5]); code=d[tx[4]:tx[4]+tx[5]]
sy={m.group(2):int(m.group(1),16) for m in re.finditer(r'(\w+) t (n\d+)',nm)}
for k in range(N):
    C.append(f'static void l{k}(CPU*c){{ENTER();SETFL(c->fl);\n')
    for i in md.disasm(code[sy[f"n{k}"]:],0x1000):
        if i.mnemonic=='ret': break
        C.append(lift(i)+'\n')
    C.append('c->fl=GETFL();SAVER()}\n')
C.append('void(*const L[])(CPU*)={'+','.join(f'l{k}' for k in range(N))+'};\n'+''.join(f'void n{k}(void);\n' for k in range(N))+'void(*const NF[])(void)={'+','.join(f'n{k}' for k in range(N))+'};\n')
esc=lambda s:s.replace('"','')
C.append('const char*const NM[]={'+','.join(f'"{esc(t)}"' for t,_ in A)+'};const u32 UF[]={'+','.join(str(u) for _,u in A)+f'}};enum{{N={N}}};\n')
C.append('static const u8 CODE[]={'+','.join(map(str,code))+'};static const u32 OFS[]={'+','.join(str(sy[f"n{k}"]) for k in range(N))+'};\n')
C.append(r'''
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
u8*g_mem=0; // the buffer lives below 4GB of a relative base
void rt_call(CPU*c,u32 a){abort();} void rt_jump(CPU*c,u32 a){abort();} void rt_tail(CPU*c,u32 a){abort();} void rt_retto(CPU*c,u32 p,u32 a){abort();} void rt_farret(CPU*c,u32 n){abort();} void rt_trap(CPU*c,u32 a){abort();} int g_verbose;static jmp_buf J;static char why[200];
void rt_fatal(CPU*c,const char*f,...){va_list v;va_start(v,f);vsnprintf(why,200,f,v);va_end(v);longjmp(J,1);}
Fn mod_variant(u32 a){return 0;} void code_seen(u32 a){} void*mod_find(u32 a){return 0;} bool mod_native(void*m,u32 a,Fn*f){return false;} bool mem_ok(u32 a,u32 n){return a<1u<<20;} void logf_(const char*f,...){} void x_cpuid2(u32*a,u32*b,u32*c,u32*d){}
void rt_interp(CPU*c,u32 pc,u32 S);
void rt_divzero(CPU*c,u32 a){printf("divzero\n");exit(1);}
void x_cpuid(u32*a,u32*b,u32*c,u32*d){} u64 x_rdtsc(void){return 0;}
static u64 S;static u32 rnd(void){S=S*6364136223846793005ull+1442695040888963407ull;u32 v=(u32)(S>>32);switch((S>>20)&7){case 0:return 0;case 1:return 0xffffffff;case 2:return 0x80000000;case 3:return v&0xff;case 4:return 0x7fffffff;default:return v;}}
static u64 R[8];
static void native(void(*f)(void)){
 register void(*f_)(void)__asm__("r12")=f;
 __asm__ volatile("pushq %%rbx\n pushq %%rbp\n movq %1,%%rbp\n movq 48(%%rbp),%%rax\n pushq %%rax\n popfq\n movq 0(%%rbp),%%rax\n movq 8(%%rbp),%%rcx\n movq 16(%%rbp),%%rdx\n movq 24(%%rbp),%%rbx\n movq 32(%%rbp),%%rsi\n movq 40(%%rbp),%%rdi\n callq *%0\n pushfq\n movq %%rax,0(%%rbp)\n popq %%rax\n movq %%rax,48(%%rbp)\n movq %%rcx,8(%%rbp)\n movq %%rdx,16(%%rbp)\n movq %%rbx,24(%%rbp)\n movq %%rsi,32(%%rbp)\n movq %%rdi,40(%%rbp)\n cld\n popq %%rbp\n popq %%rbx\n"
 ::"r"(f_),"r"(R):"rax","xmm0","xmm1","xmm2","xmm3","rcx","rdx","rsi","rdi","r8","r9","r10","r11","memory","cc");}
int main(void){ u8*b=mmap(0,1<<20,3,MAP_PRIVATE|MAP_ANON,-1,0); u8 init[256],nat[256]; int bad=0,badi=0,uns=0; memcpy(b+0x20000,CODE,sizeof CODE);
 for(volatile int w=0;w<2;w++)for(volatile int k=0;k<N;k++){int f=0;for(int it=0;it<400&&!f;it++){S=(u64)k*1000003+it*7919+1;for(int i=0;i<8;i++)rnd();
  for(int i=0;i<256;i+=4){u32 v=rnd();memcpy(init+i,&v,4);} if(it&1)memcpy(init+128,init+0,64);
  double d=(double)(s32)rnd()/1024.0+0.5;float fl=(float)(s32)rnd()/64.0f+0.25f;memcpy(init+64+48,&d,8);memcpy(init+64+56,&fl,4);
  {s32 v;for(int q=0;q<2;q++){memcpy(&v,init+64+q*4,4);if(!(u16)v)v|=3;memcpy(init+64+q*4,&v,4);}}
  CPU c={0};c.fcw=0x27f;c.eax=rnd();c.ecx=rnd();c.edx=rnd();c.ebx=rnd();c.fl=rnd()&0x8c5;
  u32 base=0x1000; memcpy(b+base,init,256);
  R[0]=c.eax;R[1]=c.ecx;R[2]=c.edx;R[3]=c.ebx;R[4]=(u64)(b+base+64);R[5]=(u64)(b+base+128);R[6]=c.fl|0x202;CPU c0=c;
  native(NF[k]);memcpy(nat,b+base,256);memcpy(b+base,init,256);
  g_mem=b;c.esi=base+64;c.edi=base+128;c.esp=0x8000;if(!w)L[k](&c);else{c.esp=0x7ffc;u32 ra=0xFFFFFFF0u;memcpy(b+0x7ffc,&ra,4);if(setjmp(J)){uns++;printf("not interpreted: %s (%s)\n",NM[k],why);break;}rt_interp(&c,0x20000+OFS[k],0x7ffc);}
  u32 m=0x8c5&~UF[k];
  u32 n[7]={(u32)R[0],(u32)R[1],(u32)R[2],(u32)R[3],(u32)(R[4]-(u64)b),(u32)(R[5]-(u64)b),(u32)R[6]&m},l[7]={c.eax,c.ecx,c.edx,c.ebx,c.esi,c.edi,c.fl&m};
  if(strstr(NM[k],"lahf")){n[0]&=~0x1000u;l[0]&=~0x1000u;}
  if(memcmp(n,l,28)||memcmp(nat,b+base,256)){f=1;if(w)badi++;else bad++;printf(w?"FAIL interpreter %s ":"FAIL %s  in a=%x c=%x d=%x b=%x fl=%x\n  native %x %x %x %x %x %x fl=%x mem%d\n  lifted %x %x %x %x %x %x fl=%x\n",NM[k],c0.eax,c0.ecx,c0.edx,c0.ebx,c0.fl,n[0],n[1],n[2],n[3],n[4],n[5],n[6],memcmp(nat,b+base,256),l[0],l[1],l[2],l[3],l[4],l[5],l[6]);}
 }} printf("%d forms x 400 inputs: %d failing compiled; %d failing interpreted, %d not supported by the interpreter\n",N,bad,badi,uns);return bad||badi;}
''')
open(wd+'/t.c','w').write(''.join(C))
inc='-I'+H+'/../runtime'; sdl='-I'+os.environ.get('SDL3_INCLUDE','/opt/homebrew/include')
run('clang','-arch','x86_64','-O1','-w',inc,sdl,wd+'/t.c',H+'/../runtime/x87.c',H+'/../runtime/interp.c',wd+'/n.s','-o',wd+'/t')
p=subprocess.run([wd+'/t'],capture_output=True,text=True); print(p.stdout,p.stderr[-500:],p.returncode)
