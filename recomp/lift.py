"""x86-32 instruction -> C statement. Checked against real hardware semantics by tests/difftest.py."""
import capstone
from capstone.x86 import *
md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_32); md.detail=True

R32=['eax','ecx','edx','ebx','esp','ebp','esi','edi']
REG={}
for k,n in enumerate(R32):
    REG[n]=(n,32,0); REG[n[1:]]=(n,16,0)
for n,b in zip('acdb',('eax','ecx','edx','ebx')):
    REG[n+'l']=(b,8,0); REG[n+'h']=(b,8,8)
rn=lambda r: md.reg_name(r)
class Unsup(Exception): pass

def ea(o):
    m=o.mem; p=[]
    if m.base: p.append(rn(m.base))
    if m.index: p.append(f'{rn(m.index)}*{m.scale}u' if m.scale>1 else rn(m.index))
    d=m.disp&0xffffffff
    if d or not p: p.append(f'0x{d:x}u')
    if m.segment and rn(m.segment)=='fs': p.append('c->fsbase')
    s='+'.join(p)
    if any(x not in REG or REG[x][1]!=32 for x in [rn(r) for r in(m.base,m.index) if r]): raise Unsup('16-bit ea')
    return f'(u32)({s})'
def rget(n):
    if n not in REG: raise Unsup('reg '+n)
    b,s,h=REG[n]
    return b if s==32 else f'(u16){b}' if s==16 else f'(u8)({b}>>8)' if h else f'(u8){b}'
def rset(n,v):
    if n not in REG: raise Unsup('reg '+n)
    b,s,h=REG[n]
    if s==32: return f'{b}=(u32)({v});'
    if s==16: return f'{b}=({b}&0xffff0000u)|(u16)({v});'
    return f'{b}=({b}&0xffff00ffu)|((u32)(u8)({v})<<8);' if h else f'{b}=({b}&0xffffff00u)|(u8)({v});'
def get(o,A=None):
    if o.type==X86_OP_REG: return rget(rn(o.reg))
    if o.type==X86_OP_IMM: return f'0x{o.imm&((1<<(8*o.size))-1):x}u'
    return f'R{o.size*8}(M,{A or ea(o)})'
def put(o,v,A=None):
    if o.type==X86_OP_REG: return rset(rn(o.reg),v)
    return f'W{o.size*8}(M,{A or ea(o)},{v});'
def cond(cc):
    n=cc
    t={'o':'of','b':'cf','e':'zf','be':'(cf|zf)','s':'sf','p':'PAR(pr)','l':'(sf!=of)','le':'(zf|(sf!=of))'}
    inv={'no':'o','ae':'b','ne':'e','a':'be','ns':'s','np':'p','ge':'l','g':'le'}
    return f'!{t[inv[n]]}' if n in inv else t[n]
CC2={'c':'b','nc':'ae','z':'e','nz':'ne'}

def x87(i):
    b=bytes(i.bytes); k=0
    while b[k] in(0x64,0x65,0x66,0x67,0x26,0x2e,0x36,0x3e,0x9b): k+=1
    op,mr=b[k],b[k+1]; reg=(mr>>3)&7; x=mr&7
    if mr<0xc0:
        A=ea(next(o for o in i.operands if o.type==X86_OP_MEM)); 
        key=(op,reg)
        if op in(0xd8,0xda,0xdc,0xde):
            src={0xd8:f'RF32(M,{A})',0xdc:f'RF64(M,{A})',0xda:f'(double)(s32)R32(M,{A})',0xde:f'(double)(s16)R16(M,{A})'}[op]
            return farith(reg,'0',src)
        t={(0xd9,0):f'FPUSH((double)RF32(M,{A}));',(0xd9,2):f'WF32(M,{A},ST(0));',(0xd9,3):f'WF32(M,{A},ST(0));FPOP();',
           (0xd9,4):f'x87_ldenv(c,{A});',(0xd9,5):f'c->fcw=R16(M,{A});',(0xd9,6):f'x87_stenv(c,{A});',(0xd9,7):f'W16(M,{A},c->fcw);',
           (0xdb,0):f'FPUSH((double)(s32)R32(M,{A}));',(0xdb,1):f'W32(M,{A},(u32)(s32)trunc(ST(0)));FPOP();',
           (0xdb,2):f'W32(M,{A},(u32)x87_i32(c,ST(0)));',(0xdb,3):f'W32(M,{A},(u32)x87_i32(c,ST(0)));FPOP();',
           (0xdb,5):f'x87_ld80(c,{A});',(0xdb,7):f'x87_st80(c,{A});FPOP();',
           (0xdd,0):f'FPUSH(RF64(M,{A}));',(0xdd,1):f'W64(M,{A},(u64)(s64)trunc(ST(0)));FPOP();',(0xdd,2):f'WF64(M,{A},ST(0));',(0xdd,3):f'WF64(M,{A},ST(0));FPOP();',
           (0xdd,4):f'x87_rstor(c,{A});',(0xdd,6):f'x87_save(c,{A});',(0xdd,7):f'W16(M,{A},x87_sw(c));',
           (0xdf,0):f'FPUSH((double)(s16)R16(M,{A}));',(0xdf,2):f'W16(M,{A},x87_i16(c,ST(0)));',(0xdf,3):f'W16(M,{A},x87_i16(c,ST(0)));FPOP();',
           (0xdf,5):f'x87_fild64(c,R64(M,{A}));',(0xdf,7):f'W64(M,{A},(u64)x87_i64(c));FPOP();'}
        if key not in t: raise Unsup(f'x87 {op:x}/{reg}')
        return t[key]
    if op==0xd8: return farith(reg,'0',f'ST({x})')
    if op==0xdc: return farith(reg,x,'ST(0)',dst=x)
    if op==0xde:
        if mr==0xd9: return 'x87_cmp(c,ST(0),ST(1));FPOP();FPOP();'
        if reg in(2,3): raise Unsup('x87 de')
        return farith(reg,x,'ST(0)',dst=x)+'FPOP();'
    full=(op<<8)|mr
    if op==0xd9:
        if reg==0: return f'{{double t=ST({x});FPUSH(t);}}'
        if reg==1: return f'{{double t=ST(0);ST(0)=ST({x});ST({x})=t;TAGCLR();}}'
        t={0xd0:'',0xe0:'ST(0)=-ST(0);',0xe1:'ST(0)=fabs(ST(0));',0xe4:'x87_cmp(c,ST(0),0.0);',0xe5:'x87_xam(c);',
           0xe8:'FPUSH(1.0);',0xe9:'FPUSH(3.3219280948873623479);',0xea:'FPUSH(1.4426950408889634074);',0xeb:'FPUSH(3.1415926535897932385);',
           0xec:'FPUSH(0.30102999566398119521);',0xed:'FPUSH(0.69314718055994530942);',0xee:'FPUSH(0.0);',
           0xf0:'ST(0)=exp2(ST(0))-1.0;',0xf1:'ST(1)=ST(1)*log2(ST(0));FPOP();',0xf2:'ST(0)=tan(ST(0));c->fsw&=~0x400;FPUSH(1.0);',
           0xf3:'ST(1)=atan2(ST(1),ST(0));FPOP();',0xf5:'x87_prem(c,1);',0xf8:'x87_prem(c,0);',0xf6:'c->ftop=(c->ftop-1)&7;',0xf7:'c->ftop=(c->ftop+1)&7;',
           0xfa:'ST(0)=x87_pc(c,sqrt(ST(0)));',0xfb:'{double t=ST(0);c->fsw&=~0x400;ST(0)=sin(t);FPUSH(cos(t));}',0xfc:'ST(0)=x87_rint(c,ST(0));',
           0xfd:'ST(0)=x87_scale(ST(0),ST(1));',0xfe:'ST(0)=sin(ST(0));c->fsw&=~0x400;',0xff:'ST(0)=cos(ST(0));c->fsw&=~0x400;'}
        if mr in t: return t[mr]
    if full==0xdbe2: return 'c->fsw=0;'
    if full==0xdbe3: return 'c->fsw=0;c->fcw=0x37f;c->ftop=0;'
    if op==0xda and mr==0xe9: return 'x87_cmp(c,ST(0),ST(1));FPOP();FPOP();'
    if op==0xdd and reg==0: return ''
    if op==0xdd and reg==2: return f'ST({x})=ST(0);TAGCLR();'
    if op==0xdd and reg==3: return f'ST({x})=ST(0);TAGCLR();FPOP();'
    if op==0xdd and reg==4: return f'x87_cmp(c,ST(0),ST({x}));'
    if op==0xdd and reg==5: return f'x87_cmp(c,ST(0),ST({x}));FPOP();'
    if full==0xdfe0: return 'eax=(eax&0xffff0000u)|x87_sw(c);'
    raise Unsup(f'x87 {full:x}')
def farith(reg,_,src,dst=0):
    # For DC/DE register forms sub/subr and div/divr are encoded swapped relative to D8.
    d=f'ST({dst})'
    if reg in(2,3): return f'x87_cmp(c,ST(0),{src});'+('FPOP();' if reg==3 else '')
    if dst or False: pass
    e={0:f'{d}+{src}',1:f'{d}*{src}',4:f'{d}-{src}',5:f'{src}-{d}',6:f'{d}/{src}',7:f'{src}/{d}'}[reg]
    return f'{d}=x87_pc(c,{e});TAGCLR();'
def farith_rev(reg,x):
    return farith({4:5,5:4,6:7,7:6}.get(reg,reg),x,'ST(0)',dst=x)

# ---- SSE/SSE2: registers live in c->x[], everything is unaligned-safe
XR=lambda o: o.type==X86_OP_REG and rn(o.reg).startswith('xmm')
def xi(o): return f'c->x[{rn(o.reg)[3:]}]'
def xsrc(o,n): # load n bytes of an xmm/memory operand into V s
    return f'V s={xi(o)};' if XR(o) else f'V s={{0}};memcpy(&s,M+{ea(o)},{n});'
MOV16={'movups','movaps','movdqa','movdqu','movapd','movupd','movntdq','movntps','lddqu'}
FA={'add':'{a}+{b}','sub':'{a}-{b}','mul':'{a}*{b}','div':'{a}/{b}','min':'({a}<{b}?{a}:{b})','max':'({a}>{b}?{a}:{b})'}
CMP={'eq':'{a}=={b}','lt':'{a}<{b}','le':'{a}<={b}','unord':'({a}!={a}||{b}!={b})','neq':'!({a}=={b})','nlt':'!({a}<{b})','nle':'!({a}<={b})','ord':'({a}=={a}&&{b}=={b})'}
RN={True:'trunc',False:'nearbyint'}
LOG={'and':'d.q[i]&s.q[i]','andn':'~d.q[i]&s.q[i]','or':'d.q[i]|s.q[i]','xor':'d.q[i]^s.q[i]'}
def sse(i,m,o):
    if m in('mfence','lfence','sfence','pause') or m.startswith('prefetch'): return ''
    if m=='stmxcsr': return put(o[0],'0x1f80u')
    if m=='ldmxcsr': return ''
    if not o: return None
    if not any(XR(x) for x in o) and not m.endswith('2si'): return None
    d=o[0]
    if m in MOV16: return (f'{{{xsrc(o[1],16)}{xi(d)}=s;}}' if XR(d) else f'memcpy(M+{ea(d)},&{xi(o[1])},16);')
    if m in('movss','movsd'):
        n=4 if m=='movss' else 8
        if not XR(d): return f'memcpy(M+{ea(d)},&{xi(o[1])},{n});'
        return f'memcpy(&{xi(d)},&{xi(o[1])},{n});' if XR(o[1]) else f'{{{xsrc(o[1],n)}{xi(d)}=s;}}'
    if m in('movlpd','movlps','movhpd','movhps'):
        k=int(m[3]=='h'); return f'{xi(d)}.q[{k}]=R64(M,{ea(o[1])});' if XR(d) else f'W64(M,{ea(d)},{xi(o[1])}.q[{k}]);'
    if m=='movlhps': return f'{xi(d)}.q[1]={xi(o[1])}.q[0];'
    if m=='movhlps': return f'{xi(d)}.q[0]={xi(o[1])}.q[1];'
    if m=='movd':
        return f'{{V t={{0}};t.d[0]={get(o[1])};{xi(d)}=t;}}' if XR(d) else put(d,f'{xi(o[1])}.d[0]')
    if m=='movq':
        return f'{{{xsrc(o[1],8)}s.q[1]=0;{xi(d)}=s;}}' if XR(d) else f'W64(M,{ea(d)},{xi(o[1])}.q[0]);'
    ty={'ps':('f',4),'pd':('g',2),'ss':('f',1),'sd':('g',1)}
    if len(m)>4 and m[-2:] in ty and m[:-2] in FA:
        f,n=ty[m[-2:]]; b=(4 if f=='f' else 8)*n
        return f'{{{xsrc(o[1],b)}V*d_=&{xi(d)};for(int i=0;i<{n};i++)d_->{f}[i]={FA[m[:-2]].format(a=f"d_->{f}[i]",b=f"s.{f}[i]")};}}'
    if m[:-2]=='sqrt' and m[-2:] in ty:
        f,n=ty[m[-2:]]; return f'{{{xsrc(o[1],(4 if f=="f" else 8)*n)}V*d_=&{xi(d)};for(int i=0;i<{n};i++)d_->{f}[i]={"sqrtf" if f=="f" else "sqrt"}(s.{f}[i]);}}'
    if m.startswith('cmp') and m[-2:] in ty:
        cc=m[3:-2]; f,n=ty[m[-2:]]
        if cc=='': cc=list(CMP)[o[2].imm&7]
        w='d' if f=='f' else 'q'
        return f'{{{xsrc(o[1],(4 if f=="f" else 8)*n)}V*d_=&{xi(d)};for(int i=0;i<{n};i++)d_->{w}[i]={CMP[cc].format(a=f"d_->{f}[i]",b=f"s.{f}[i]")}?~0ull:0;}}'
    if m in('comisd','ucomisd','comiss','ucomiss'):
        f,b=('g',8) if m.endswith('sd') else('f',4)
        return f'{{{xsrc(o[1],b)}double a={xi(d)}.{f}[0],b=s.{f}[0];of=sf=0;if(a!=a||b!=b){{zf=cf=1;pr=0;}}else{{zf=a==b;cf=a<b;pr=1;}}}}'
    lm={**{k+t:v for k,v in LOG.items() for t in('ps','pd')},**{'p'+k:v for k,v in LOG.items()}}
    if m in lm: return f'{{{xsrc(o[1],16)}V d={xi(d)};for(int i=0;i<2;i++)d.q[i]={lm[m]};{xi(d)}=d;}}'
    X=xi(d) if XR(d) else None
    cv={'cvtdq2ps':(16,'V t;for(int i=0;i<4;i++)t.f[i]=(float)(s32)s.d[i];'),'cvtdq2pd':(8,'V t;for(int i=0;i<2;i++)t.g[i]=(s32)s.d[i];'),
        'cvtps2pd':(8,'V t;for(int i=0;i<2;i++)t.g[i]=s.f[i];'),'cvtpd2ps':(16,'V t={0};for(int i=0;i<2;i++)t.f[i]=(float)s.g[i];'),
        'cvttps2dq':(16,'V t;for(int i=0;i<4;i++)t.d[i]=(u32)x_i32(truncf(s.f[i]));'),'cvtps2dq':(16,'V t;for(int i=0;i<4;i++)t.d[i]=(u32)x_i32(nearbyintf(s.f[i]));'),
        'cvttpd2dq':(16,'V t={0};for(int i=0;i<2;i++)t.d[i]=(u32)x_i32(trunc(s.g[i]));'),'cvtpd2dq':(16,'V t={0};for(int i=0;i<2;i++)t.d[i]=(u32)x_i32(nearbyint(s.g[i]));')}
    if m in cv: n,b=cv[m]; return f'{{{xsrc(o[1],n)}{b}{X}=t;}}'
    if m=='cvtsd2ss': return f'{{{xsrc(o[1],8)}{X}.f[0]=(float)s.g[0];}}'
    if m=='cvtss2sd': return f'{{{xsrc(o[1],4)}{X}.g[0]=s.f[0];}}'
    if m in('cvtsi2sd','cvtsi2ss'): return f'{X}.{"g" if m[-1]=="d" else "f"}[0]=({"double" if m[-1]=="d" else "float"})(s32){get(o[1])};'
    if m in('cvttss2si','cvttsd2si','cvtss2si','cvtsd2si'):
        f,b=('g',8) if 'sd2' in m else('f',4); return f'{{{xsrc(o[1],b)}{put(d,f"(u32)x_i32({RN[m[3]=="t"]}((double)s.{f}[0]))")}}}'
    if m in('movmskps','movmskpd'): n=4 if m[-1]=='s' else 2; w='d' if n==4 else 'q'; return f'{{u32 t=0;for(int i=0;i<{n};i++)t|=(u32)({xi(o[1])}.{w}[i]>>{31 if n==4 else 63})<<i;{put(d,"t")}}}'
    if m=='pmovmskb': return f'{{u32 t=0;for(int i=0;i<16;i++)t|=(u32)({xi(o[1])}.b[i]>>7)<<i;{put(d,"t")}}}'
    if m=='pextrw': return put(d,f'(u32){xi(o[1])}.w[{o[2].imm&7}]')
    if m=='pinsrw': return f'{X}.w[{o[2].imm&7}]=(u16){get(o[1])};'
    if m=='pshufd': k=o[2].imm; return f'{{{xsrc(o[1],16)}V t;for(int i=0;i<4;i++)t.d[i]=s.d[({k}>>(2*i))&3];{X}=t;}}'
    if m in('pshuflw','pshufhw'): k=o[2].imm;b=4 if m[-2]=='h' else 0; return f'{{{xsrc(o[1],16)}V t=s;for(int i=0;i<4;i++)t.w[{b}+i]=s.w[{b}+(({k}>>(2*i))&3)];{X}=t;}}'
    if m=='shufps': k=o[2].imm; return f'{{{xsrc(o[1],16)}V d={X},t;for(int i=0;i<4;i++)t.d[i]=(i<2?d:s).d[({k}>>(2*i))&3];{X}=t;}}'
    if m=='shufpd': k=o[2].imm; return f'{{{xsrc(o[1],16)}V d={X},t;t.q[0]=d.q[{k&1}];t.q[1]=s.q[{k>>1&1}];{X}=t;}}'
    un={'unpcklps':('d',0),'unpckhps':('d',1),'unpcklpd':('q',0),'unpckhpd':('q',1),'punpcklbw':('b',0),'punpckhbw':('b',1),'punpcklwd':('w',0),'punpckhwd':('w',1),'punpckldq':('d',0),'punpckhdq':('d',1),'punpcklqdq':('q',0),'punpckhqdq':('q',1)}
    if m in un: w,h=un[m]; n={'b':16,'w':8,'d':4,'q':2}[w]; return f'{{{xsrc(o[1],16)}V d={X},t;for(int i=0;i<{n//2};i++){{t.{w}[2*i]=d.{w}[i+{h*n//2}];t.{w}[2*i+1]=s.{w}[i+{h*n//2}];}}{X}=t;}}'
    W={'b':16,'w':8,'d':4,'q':2}; Z={'b':8,'w':16,'d':32,'q':64}
    if m[:4]=='padd' and m[4:] in W or m[:4]=='psub' and m[4:] in W:
        w=m[4:]; return f'{{{xsrc(o[1],16)}V*d_=&{X};for(int i=0;i<{W[w]};i++)d_->{w}[i]=(u{Z[w]})(d_->{w}[i]{"+" if m[1]=="a" else "-"}s.{w}[i]);}}'
    if m[:6] in('pcmpeq','pcmpgt') and m[6:] in W:
        w=m[6:]; sg=f'(s{Z[w]})'; return f'{{{xsrc(o[1],16)}V*d_=&{X};for(int i=0;i<{W[w]};i++)d_->{w}[i]={sg}d_->{w}[i]{"==" if m[5]=="q" else ">"}{sg}s.{w}[i]?(u{Z[w]})~0ull:0;}}'
    if m in('psrldq','pslldq'): k=min(o[1].imm&255,16); return f'{{V t={{0}};memcpy(t.b+{0 if m[2]=="r" else k},{X}.b+{k if m[2]=="r" else 0},{16-k});{X}=t;}}'
    if m[:4] in('psrl','psll','psra') and m[4:] in W:
        w=m[4:]; cnt=f'{o[1].imm&255}ull' if o[1].type==X86_OP_IMM else 's.q[0]'; pre='' if o[1].type==X86_OP_IMM else xsrc(o[1],16); z=Z[w]
        e=f'n>={z}?0:d_->{w}[i]{">>" if m[2:4]=="rl" else "<<"}n' if m[:4]!='psra' else f'(s{z})d_->{w}[i]>>(n>={z}?{z-1}:n)'
        return f'{{{pre}u64 n={cnt};V*d_=&{X};for(int i=0;i<{W[w]};i++)d_->{w}[i]=(u{z})({e});}}'
    if m=='packuswb': return f'{{{xsrc(o[1],16)}V d={X},t;for(int i=0;i<16;i++){{s16 v=(s16)(i<8?d:s).w[i&7];t.b[i]=v<0?0:v>255?255:(u8)v;}}{X}=t;}}'
    if m=='packssdw': return f'{{{xsrc(o[1],16)}V d={X},t;for(int i=0;i<8;i++){{s32 v=(s32)(i<4?d:s).d[i&3];t.w[i]=(u16)(v<-32768?-32768:v>32767?32767:v);}}{X}=t;}}'
    if m in('pmullw','pmaddwd','pmuludq'):
        b={'pmullw':'for(int i=0;i<8;i++)t.w[i]=(u16)(d.w[i]*s.w[i]);','pmaddwd':'for(int i=0;i<4;i++)t.d[i]=(u32)((s16)d.w[2*i]*(s16)s.w[2*i]+(s16)d.w[2*i+1]*(s16)s.w[2*i+1]);','pmuludq':'for(int i=0;i<2;i++)t.q[i]=(u64)d.d[2*i]*s.d[2*i];'}[m]
        return f'{{{xsrc(o[1],16)}V d={X},t;{b}{X}=t;}}'
    return None

def lift(i):
    m=i.mnemonic; o=i.operands; n=o[0].size*8 if o else 32; b=bytes(i.bytes)
    k=0
    while b[k] in(0x64,0x65,0x66,0x67,0x26,0x2e,0x36,0x3e,0xf0,0xf2,0xf3): k+=1
    if 0xd8<=b[k]<=0xdf:
        if b[k+1]>=0xc0 and b[k] in(0xdc,0xde) and b[k:k+2]!=b'\xde\xd9':
            reg=(b[k+1]>>3)&7; x=b[k+1]&7
            if reg in(2,3): raise Unsup('x87 alias')
            return farith_rev(reg,x)+('FPOP();' if b[k]==0xde else '')
        return x87(i)
    if m.startswith('lock '): m=m[5:]
    if m in('nop','endbr32','wait','fwait'): return ''
    # string ops
    p=m.split()
    base=p[-1]
    if base[:4] in('movs','stos','lods','scas','cmps') and base[-1] in 'bwd' and len(base)==5 and b[k] in(0xa4,0xa5,0xa6,0xa7,0xaa,0xab,0xac,0xad,0xae,0xaf):
        sz={'b':1,'w':2,'d':4}[base[-1]]; op=base[:4]; rep=p[0] if len(p)>1 else ''
        if op=='movs': return f'S_MOVS({sz},{int(bool(rep))});'
        if op=='stos': return f'S_STOS({sz},{int(bool(rep))});'
        if op=='lods' and not rep: return f'S_LODS({sz});'
        mode={'':0,'rep':1,'repe':1,'repz':1,'repne':2,'repnz':2}[rep]
        if op=='scas': return f'S_SCAS({sz},{mode});'
        if op=='cmps': return f'S_CMPS({sz},{mode});'
        raise Unsup(m)
    v=sse(i,m,o)
    if v is not None: return v
    if m in('bsr','bsf') and n==32: return f'{{u32 s={get(o[1])};zf=!s;if(s){{{put(o[0],"31-(u32)__builtin_clz(s)" if m=="bsr" else "(u32)__builtin_ctz(s)")}}}}}'
    if m=='xadd':
        pre='';A=None
        if o[0].type==X86_OP_MEM: pre=f'u32 A={ea(o[0])};';A='A'
        return f'{{{pre}u{n} a={get(o[0],A)},b={get(o[1])},r;F_ADD({n});{put(o[1],"a")}{put(o[0],"r",A)}}}'
    if m=='cmpxchg':
        pre='';A=None
        if o[0].type==X86_OP_MEM: pre=f'u32 A={ea(o[0])};';A='A'
        ac={8:'al',16:'ax',32:'eax'}[n]
        return f'{{{pre}u{n} a={rget(ac)},b={get(o[0],A)},r;F_SUB({n});if(zf){{{put(o[0],get(o[1]),A)}}}else{{{rset(ac,"b")}}}}}'
    if m=='mov':
        if any(x.type==X86_OP_REG and rn(x.reg) not in REG for x in o): raise Unsup('seg mov')
        return put(o[0],get(o[1]))
    if m=='push':
        if o[0].type==X86_OP_REG and rn(o[0].reg) not in REG: raise Unsup('push seg')
        if o[0].type!=X86_OP_IMM and n==16: return f'{{u16 t={get(o[0])};esp-=2;W16(M,esp,t);}}'
        v=get(o[0]) if o[0].type!=X86_OP_IMM else f'0x{o[0].imm&0xffffffff:x}u'
        return f'{{u32 t={v};esp-=4;W32(M,esp,t);}}'
    if m=='pop':
        if o[0].type==X86_OP_REG and rn(o[0].reg) not in REG: raise Unsup('pop seg')
        if n==16: return f'{{u16 t=R16(M,esp);esp+=2;{put(o[0],"t")}}}'
        return f'{{u32 t=R32(M,esp);esp+=4;{put(o[0],"t")}}}'
    if m=='lea': return put(o[0],ea(o[1]))
    if m in('add','sub','cmp','and','or','xor','test','adc','sbb'):
        pre='';A=None
        if o[0].type==X86_OP_MEM: pre=f'u32 A={ea(o[0])};';A='A'
        a=get(o[0],A); bb=get(o[1])
        s=f'{{{pre}u{n} a={a},b=(u{n}){bb},r;'
        z={'cmp':'SUB','test':'AND'}.get(m,m.upper())
        s+=f'F_{z}({n});'
        if m not in('cmp','test'): s+=put(o[0],'r',A)
        return s+'}'
    if m in('inc','dec','neg','not'):
        pre='';A=None
        if o[0].type==X86_OP_MEM: pre=f'u32 A={ea(o[0])};';A='A'
        if m=='not': return f'{{{pre}{put(o[0],"~"+get(o[0],A),A)}}}'
        return f'{{{pre}u{n} a={get(o[0],A)},r;F_{m.upper()}({n});{put(o[0],"r",A)}}}'
    if m in('shl','sal','shr','sar','rol','ror','rcl','rcr'):
        m={'sal':'shl'}.get(m,m)
        pre='';A=None
        if o[0].type==X86_OP_MEM: pre=f'u32 A={ea(o[0])};';A='A'
        cnt=f'({get(o[1])}&31)' if len(o)>1 else '1'
        return f'{{{pre}u{n} a={get(o[0],A)},r=a;u32 n={cnt};if(n){{F_{m.upper()}({n});{put(o[0],"r",A)}}}}}'
    if m in('shld','shrd'):
        if n!=32: raise Unsup(m+'16')
        pre='';A=None
        if o[0].type==X86_OP_MEM: pre=f'u32 A={ea(o[0])};';A='A'
        return f'{{{pre}u32 a={get(o[0],A)},b={get(o[1])},r;u32 n={get(o[2])}&31;if(n){{F_{m.upper()}(32);{put(o[0],"r",A)}}}}}'
    if m in('movsx','movzx'):
        s=o[1].size*8; v=get(o[1])
        return put(o[0],f'(s32)(s{s}){v}' if m=='movsx' else f'(u{s}){v}')
    if m=='xchg':
        pre='';A=None; mem=next((x for x in o if x.type==X86_OP_MEM),None)
        if mem is not None: pre=f'u32 A={ea(mem)};'
        g=lambda x:get(x,'A' if x.type==X86_OP_MEM else None); q=lambda x,v:put(x,v,'A' if x.type==X86_OP_MEM else None)
        return f'{{{pre}u{n} a={g(o[0])},b={g(o[1])};{q(o[0],"b")}{q(o[1],"a")}}}'
    if m=='imul' and len(o)>1:
        a,bb=(o[0],o[1]) if len(o)==2 else (o[1],o[2])
        return f'{{s64 t=(s64)(s{n}){get(a)}*(s64)(s{n}){get(bb)};cf=of=(t!=(s{n})t);{put(o[0],f"(u{n})t")}}}'
    if m in('mul','imul'):
        v=get(o[0])
        if n==32: return (f'{{u64 t=(u64)eax*(u64){v};eax=(u32)t;edx=(u32)(t>>32);cf=of=edx!=0;}}' if m=='mul' else
                          f'{{s64 t=(s64)(s32)eax*(s64)(s32){v};eax=(u32)t;edx=(u32)((u64)t>>32);cf=of=(t!=(s32)t);}}')
        if n==16: return (f'{{u32 t=(u32)(u16)eax*(u32){v};SET16(eax,t);SET16(edx,t>>16);cf=of=(t>>16)!=0;}}' if m=='mul' else
                          f'{{s32 t=(s32)(s16)eax*(s32)(s16){v};SET16(eax,t);SET16(edx,(u32)t>>16);cf=of=(t!=(s16)t);}}')
        return (f'{{u32 t=(u32)(u8)eax*(u32){v};SET16(eax,t);cf=of=(t>>8)!=0;}}' if m=='mul' else
                f'{{s32 t=(s32)(s8)eax*(s32)(s8){v};SET16(eax,t);cf=of=(t!=(s8)t);}}')
    if m in('div','idiv'): return f'{{u32 d={get(o[0])};{m.upper()}{n}(0x{i.address:x}u);}}'
    if m=='cdq': return 'edx=(u32)((s32)eax>>31);'
    if m=='cwde': return 'eax=(u32)(s32)(s16)eax;'
    if m=='cwd': return 'SET16(edx,(s16)eax>>15);'
    if m=='cbw': return 'SET16(eax,(s16)(s8)eax);'
    if m.startswith('set') and len(o)==1: return put(o[0],cond(m[3:]))
    if m.startswith('cmov'): return f'if({cond(m[4:])}){{{put(o[0],get(o[1]))}}}'
    if m=='leave': return 'esp=ebp;ebp=R32(M,esp);esp+=4;'
    if m=='pushal': return '{u32 t=esp;W32(M,t-4,eax);W32(M,t-8,ecx);W32(M,t-12,edx);W32(M,t-16,ebx);W32(M,t-20,t);W32(M,t-24,ebp);W32(M,t-28,esi);W32(M,t-32,edi);esp=t-32;}'
    if m=='popal': return '{u32 t=esp;edi=R32(M,t);esi=R32(M,t+4);ebp=R32(M,t+8);ebx=R32(M,t+16);edx=R32(M,t+20);ecx=R32(M,t+24);eax=R32(M,t+28);esp=t+32;}'
    if m=='pushfd': return 'esp-=4;W32(M,esp,GETFL());'
    if m=='popfd': return '{u32 t=R32(M,esp);esp+=4;SETFL(t);}'
    if m=='lahf': return '{u32 t=GETFL();eax=(eax&0xffff00ffu)|((t&0xffu)<<8);}'
    if m=='sahf': return '{u32 t=(eax>>8)&0xff;SETFL8(t);}'
    if m=='cld': return 'c->df=0;'
    if m=='std': return 'c->df=1;'
    if m=='clc': return 'cf=0;'
    if m=='stc': return 'cf=1;'
    if m=='cmc': return 'cf=!cf;'
    if m=='bswap': r=rget(rn(o[0].reg)); return f'{r}=__builtin_bswap32({r});'
    if m=='cpuid': return 'x_cpuid(&eax,&ebx,&ecx,&edx);'
    if m=='rdtsc': return '{u64 t=x_rdtsc();eax=(u32)t;edx=(u32)(t>>32);}'
    if m=='xlatb': return 'eax=(eax&0xffffff00u)|R8(M,ebx+(u8)eax);'
    if m in('bt','bts','btr') and o[0].type==X86_OP_REG and n==32:
        s=f'{{u32 n={get(o[1])}&31;cf=({get(o[0])}>>n)&1;'
        if m!='bt': s+=put(o[0],f'{get(o[0])}'+('|(1u<<n)' if m=='bts' else '&~(1u<<n)'))
        return s+'}'
    if m in('bt','bts','btr','btc') and o[0].type==X86_OP_MEM and n==32: # register offsets index a bit string in memory
        idx=get(o[1]); adr=f'{ea(o[0])}+(u32)(((s32)n>>5)*4)' if o[1].type==X86_OP_REG else ea(o[0])
        s=f'{{u32 n={idx};u32 A={adr};u32 t=R32(M,A);n&=31;cf=(t>>n)&1;'
        if m!='bt': s+='W32(M,A,t'+{'bts':'|(1u<<n)','btr':'&~(1u<<n)','btc':'^(1u<<n)'}[m]+');'
        return s+'}'
    raise Unsup(m)

