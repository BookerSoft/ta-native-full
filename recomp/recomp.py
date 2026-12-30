#!/usr/bin/env python3
"""Static recompiler: 32-bit x86 PE -> portable C.

usage: recomp.py file.exe|file.dll outdir [nfiles] [--base=0x...] [--patches=file]
--base moves a DLL to another address. --patches names a snapshot written by ta-native --dump-patches: functions that
the DLLs patched are then compiled a second time from the patched code ("variants").
The output is one module, named after the file; an exe and any number of DLLs can share outdir.
Every discovered guest function becomes `void f_XXXXXXXX(CPU *c)`. Guest memory is a flat
32-bit space at M. Calls keep the guest stack exact, so indirect calls and callbacks work.
"""
import sys,os,struct,collections
sys.path.insert(0,os.path.dirname(os.path.abspath(__file__)))
from pe import PE
import capstone
from capstone.x86 import *
from lift import *
sys.setrecursionlimit(10000)

opts=dict(a[2:].split('=',1) for a in sys.argv if a.startswith('--')); args=[a for a in sys.argv[1:] if not a.startswith('--')]
exe,out=args[:2]; nfiles=int(args[2]) if len(args)>2 else 32
pe=PE(exe,int(opts['base'],16) if 'base' in opts else None); mod=''.join(ch if ch.isalnum() else '_' for ch in os.path.basename(exe).rsplit('.',1)[0].lower()); isdll=exe.lower().endswith('.dll')
tname,T0,Tn,_,_=next(s for s in pe.sections if s[3]&0x20000000); T1=T0+Tn
mn=lambda i: i.mnemonic.removeprefix('notrack ').removeprefix('bnd ').replace('repz ret','ret')   # prefixes without effect
cache={}
def dis(a):
    if a in cache: return cache[a]
    i=None
    if T0<=a<T1: i=next(md.disasm(pe.bytes(a,min(16,T1-a)),a,1),None)
    cache[a]=i; return i
intext=lambda v: T0<=v<T1
delphi=isdll and tname=='CODE'
JCC={'jo':'o','jno':'no','jb':'b','jae':'ae','je':'e','jne':'ne','jbe':'be','ja':'a','js':'s','jns':'ns','jp':'p','jnp':'np','jl':'l','jge':'ge','jle':'le','jg':'g'}
LOOPS=('loop','loope','loopne','jecxz')
BAD={'in','out','insb','insd','outsb','outsd','hlt','cli','sti','iretd','retf','arpl','bound','les','lds','int1','rdpmc','wbinvd','into','ljmp','lcall'}

def is_table_jmp(i):
    if mn(i)!='jmp' or i.operands[0].type!=X86_OP_MEM: return None
    m=i.operands[0].mem
    if m.scale==4 and m.index and intext(m.disp&0xffffffff): return m.disp&0xffffffff
    return None
tables={}
def read_table(t,at):
    if t in tables: return tables[t]
    r=[]
    for step,start in ((4,t),(-4,t-4)):
        a=start
        for _ in range(1024):
            if not(T0<=a<T1-4): break
            v=pe.u32(a)
            if not intext(v) or abs(v-at)>0x8000: break
            r.append(v); a+=step
    tables[t]=list(dict.fromkeys(r)); return tables[t]

calls=set(); roots=[pe.entry]; seen_root=set(); refs=set()
funcs={}
variant=False
def outside(i): # a patched-in jmp/call rel32 that leaves the text section; its target is read at run time
    return variant and i.size==5 and i.operands and i.operands[0].type==X86_OP_IMM and not intext(i.operands[0].imm&0xffffffff)
def explore(entry):
    """All instructions reachable from entry without crossing calls."""
    ins={}; targets=set(); work=[entry]
    while work:
        a=work.pop()
        while a not in ins:
            if a!=entry and a in calls: break       # becomes a tail call
            i=dis(a); ins[a]=i
            if i is None or mn(i) in BAD or mn(i)=='int3': break
            m=mn(i)
            if outside(i) and m in('jmp','call'): break
            for o in i.operands:
                v=(o.imm if o.type==X86_OP_IMM else o.mem.disp if o.type==X86_OP_MEM else 0)&0xffffffff
                if intext(v) and m!='call' and m not in JCC and m not in LOOPS and m!='jmp': refs.add(v)
            if m=='call' and i.operands[0].type==X86_OP_IMM:
                v=i.operands[0].imm&0xffffffff
                if intext(v): newcalls.add(v)
            if delphi and m=='push' and i.operands[0].type==X86_OP_IMM and a<(i.operands[0].imm&0xffffffff)<a+0x10000 and intext(i.operands[0].imm&0xffffffff):
                v=i.operands[0].imm&0xffffffff; targets.add(v); work.append(v)   # try/finally: a later ret goes there
            if m in JCC or m in LOOPS:
                v=i.operands[0].imm&0xffffffff; targets.add(v); work.append(v)
            elif m=='jmp':
                if i.operands[0].type==X86_OP_IMM:
                    v=i.operands[0].imm&0xffffffff; targets.add(v); work.append(v)
                else:
                    t=is_table_jmp(i)
                    if t:
                        for v in read_table(t,a): targets.add(v); work.append(v)
                break
            elif m.startswith('ret'): break
            a+=i.size
    return ins,targets

# pass 1: find direct call targets to a fixpoint; pass 2: build functions.
relocs=pe.relocs()
if not relocs:
    for n,va,sz,ch,rs in pe.sections:
        if n in('.rdata','.data','.tls'):
            for a in range(va,va+rs-3,4):
                v=pe.u32(a)
                if intext(v): refs.add(v)
for _,v in pe.exports: refs.update([v] if intext(v) else [])
if not intext(pe.entry): raise SystemExit('no entry point')
done=set(); newcalls=set()
def closure():
    while True:
        todo=[r for r in ({pe.entry}|calls|newcalls|refs) if r not in done]
        if not todo: return
        calls.update(newcalls)
        for r in todo: done.add(r); explore(r)
        calls.update(newcalls)
closure()
def covered():
    cov=bytearray(Tn)
    for a,i in cache.items():
        if i: cov[a-T0:a-T0+i.size]=b'\1'*i.size
    for t,v in tables.items():
        cov[max(0,t-T0):t-T0+4*len(v)]=b'\1'*(4*len(v))
    return cov
gaps=0
if relocs: # every absolute code pointer is listed; those inside instructions and jump tables are known already
    while True:
        cov=covered(); new={pe.u32(a) for a in relocs if intext(pe.u32(a)) and not(intext(a) and cov[a-T0])}-refs
        if not new: break
        refs|=new; gaps+=len(new); closure()
else: # gap scan: aligned code that nothing referenced statically
    for _ in range(4):
        cov=covered(); n0=len(refs); a=T0
        while a<T1:
            o=a-T0
            if not cov[o] and a%16==0 and pe.img[a-pe.base] not in(0x90,0xcc,0):
                refs.add(a); gaps+=1
                while o<Tn and not cov[o] and pe.img[o+T0-pe.base] not in(0x90,0xcc): o+=1
                a=T0+o
            a=(a|15)+1
        closure()
        if len(refs)==n0: break
allroots=sorted(done)
print('roots',len(allroots),'call targets',len(calls),'gap roots',gaps,'jump tables',len(tables))

FLAGUSE={'adc','sbb','pushfd','lahf','rcl','rcr','cmc'}
FLAGDEF={'xadd','cmpxchg','bt','bts','btr','btc','bsr','bsf','comisd','ucomisd','comiss','ucomiss','inc','dec','shl','shr','sar','add','sub','cmp','and','or','xor','test','neg','sahf','popfd','imul','mul'}
# Helpers that return a condition in the flags (hand-written CRT code): find uses right after a call.
flagret=set()
def flag_scan(sites,get_):
    for a0 in sites:
        i0=get_(a0)
        if i0 is None or mn(i0)!='call' or i0.operands[0].type!=X86_OP_IMM: continue
        a=a0+i0.size
        for _ in range(12):
            j=get_(a)
            if j is None: break
            jm=mn(j).split()[-1]
            if jm in JCC or jm in FLAGUSE or jm.startswith(('set','cmov')): flagret.add(i0.operands[0].imm&0xffffffff); break
            if jm in FLAGDEF or jm in('call','jmp','ret') or jm in LOOPS: break
            a+=j.size
flag_scan(list(cache),cache.get)
snap=None
if 'patches' in opts:
    d=open(opts['patches'],'rb').read(); n,k=struct.unpack_from('<2I',d,0); snap=d[8:8+n]; seen=set(struct.unpack_from(f'<{k}I',d,8+n))
    if n!=Tn: raise SystemExit('the snapshot belongs to another file')
    # A patch may remove the test after a call and rely on the flags the callee leaves (mov al,1 over test eax,eax; jne).
    o=T0-pe.base; keep=dict(cache); orig=bytes(pe.img[o:o+Tn]); pe.img[o:o+Tn]=snap; cache.clear()
    flag_scan([a for a,i in keep.items() if i and mn(i)=='call' and orig[a-T0:a-T0+64]!=snap[a-T0:a-T0+64]],dis)
    pe.img[o:o+Tn]=orig; cache.clear(); cache.update(keep)
work=[r for r in flagret if r in done]   # and whatever such a helper ends by jumping to
while work:
    ins,_=explore(work.pop())
    for i in ins.values():
        if i is not None and (mn(i) in JCC or mn(i)=='jmp') and i.operands[0].type==X86_OP_IMM:
            v=i.operands[0].imm&0xffffffff
            if v not in ins and v in done and v not in flagret: flagret.add(v); work.append(v)
keepfl=delphi   # Delphi's run-time library returns conditions in the flags throughout
print('flag-returning helpers',[hex(x) for x in flagret])
unsup=collections.Counter(); where=[]; flaglive={}
CALLM,RETM,JMPM=('DCALL','DRET','DTAILDYN') if isdll else ('CALL','RET','TAILDYN')
def emit(entry,f,num):
    RETM_,JMP_=(RETM,JMPM) if not variant else ('VRET','VEXIT'); covs_=vcovs if variant else covs
    ins,targets=explore(entry)
    order=sorted(ins)
    L=lambda v: f'goto L_{v:x};' if v in ins else f'TAIL(f_{v:x});' if not variant else f'VTAIL(f_{v:x});' if v in done else f'VEXIT(0x{v:x}u);'
    TRAP_=(lambda a:f'VEXIT(0x{a:x}u);') if variant else (lambda a:f'TRAP(0x{a:x}u);')
    need=set()
    pushed={x.operands[0].imm&0xffffffff for x in ins.values() if x is not None and mn(x)=='push' and x.operands[0].type==X86_OP_IMM}&set(ins) if delphi else set()
    body=[]
    for idx,a in enumerate(order):
        i=ins[a]; s=''
        if i is None or mn(i) in BAD: s=TRAP_(a); fall=None
        else:
            m=mn(i); fall=a+i.size
            if m in('jmp','call') and outside(i):
                vmask.add(a+1); s=f"{{u32 t=0x{fall:x}u+R32(M,0x{a+1:x}u);"+('VEXIT(t);}' if m=='jmp' else f'VCALL(t,0x{fall:x}u);}}'); fall=None
            elif m=='int3': s=TRAP_(a); fall=None
            elif m=='int': s=TRAP_(a); fall=None
            elif m in JCC:
                v=i.operands[0].imm&0xffffffff; need.add(v); s=f'if({cond(JCC[m])}){{{L(v)}}}'
            elif m in LOOPS:
                v=i.operands[0].imm&0xffffffff; need.add(v)
                cnd={'loop':'--ecx','loope':'--ecx&&zf','loopne':'--ecx&&!zf','jecxz':'!ecx'}[m]
                s=f'if({cnd}){{{L(v)}}}'
            elif m=='jmp':
                fall=None
                if i.operands[0].size!=4: s=TRAP_(a)
                elif i.operands[0].type==X86_OP_IMM:
                    v=i.operands[0].imm&0xffffffff; need.add(v); s=L(v) if intext(v) else TRAP_(a)
                else:
                    t=is_table_jmp(i); s=f'{{u32 t={get(i.operands[0])};'
                    if t:
                        s+='switch(t){'
                        for v in tables[t]: need.add(v); s+=f'case 0x{v:x}u:{L(v)}'
                        s+='}'
                    s+=('c->rfl=GETFL();' if keepfl else '')+f'{JMP_}(t);}}'
            elif m=='call' and i.operands[0].size!=4: s=TRAP_(a); fall=None
            elif m=='call':
                op=i.operands[0]
                if op.type==X86_OP_IMM:
                    v=op.imm&0xffffffff
                    s=f'{CALLM}(f_{v:x},0x{fall:x}u);'+('SETFL8(c->rfl);' if v in flagret or keepfl else '') if v in done else TRAP_(a) if not variant else f'CALLDYN(0x{v:x}u,0x{fall:x}u);'
                else: s=f'{{u32 t={get(op)};CALLDYN(t,0x{fall:x}u);}}'+('SETFL8(c->rfl);' if keepfl else '')
            elif m=='ret' and not delphi and not i.operands and idx and ins[order[idx-1]] is not None and mn(ins[order[idx-1]])=='push' and ins[order[idx-1]].operands[0].type==X86_OP_IMM and ins[order[idx-1]].size+order[idx-1]==a:
                s='{u32 t=R32(M,esp);esp+=4;'+('VEXIT' if variant else 'TAILDYN')+'(t);}'; fall=None   # push target; ret
            elif m.startswith('ret'):
                k=i.operands[0].imm if i.operands else 0; s=('c->rfl=GETFL();' if entry in flagret or keepfl or variant else '')+f'{RETM_}({4+k});'; fall=None
                if pushed and not k:
                    need|=pushed; s='switch(R32(M,esp)){'+''.join(f'case 0x{v:x}u:esp+=4;goto L_{v:x};' for v in sorted(pushed))+'}'+s
            else:
                try: s=lift(i).replace('x_cpuid(','x_cpuid2(' if isdll else 'x_cpuid(')
                except Unsup as e: unsup[str(e)]+=1; where.append((entry,a,str(e))); s=TRAP_(a); fall=None
        nxt=order[idx+1] if idx+1<len(order) else None
        if fall is not None and fall!=nxt: need.add(fall); s+=L(fall)
        body.append((a,s))
    # flag liveness across call/entry (reported + handled by persisting flags)
    f.write(f'void p_{entry:x}(CPU*c){{ENTER();SETFL(c->fl)' if variant else f'void f_{entry:x}(CPU*c){{PATCHED(ov_{mod}[{num}],0x{entry:x}u) ENTER();')
    lo=None
    for a in order:
        if lo is None: lo=hi=a
        if a!=hi: covs_.append((lo,hi,num)); lo=a
        hi=a+(ins[a].size if ins[a] is not None else 1)
    covs_.append((lo,hi,num))
    if order[0]!=entry: need.add(entry); f.write(L(entry))
    f.write('\n')
    for a,s in body:
        if a in need: f.write(f'L_{a:x}:;')
        if s: f.write(s+'\n')
    f.write('}\n')
    # report flags live-in at entry / after calls (single straight-line scan)
    for start,why in [(entry,'entry')]+[(a+ins[a].size,'call') for a in order if ins[a] is not None and mn(ins[a])=='call']:
        a=start
        for _ in range(12):
            j=ins.get(a)
            if j is None: break
            jm=mn(j).split()[-1]
            if jm in JCC or jm in FLAGUSE or jm.startswith(('set','cmov')): flaglive.setdefault(why,[]).append((start,j.address,jm)); break
            if jm in FLAGDEF or jm in('call','jmp','ret') or jm in LOOPS: break
            a+=j.size
    return len(order)

covs=[]; textorig=bytes(pe.bytes(T0,Tn))
os.makedirs(out,exist_ok=True)
fs=[open(f'{out}/{mod}_{k:02d}.c','w') for k in range(nfiles)]
for f in fs: f.write(f'#include "cpu.h"\n#include "{mod}_funcs.h"\n')
sizes=[0]*nfiles
for num,r in enumerate(allroots):
    k=sizes.index(min(sizes)); sizes[k]+=emit(r,fs[k],num)
for f in fs: f.close()
vroots=[]; vcovs=[]; vmask=set(); vhash=[]
if 'patches' in opts:
    new=snap
    old=bytes(pe.bytes(T0,Tn)); diff=[o for o in range(Tn) if old[o]!=new[o]]; dset=set(diff)
    hit=sorted({num for lo,hi,num in covs if any(o in dset for o in range(lo-T0,hi-T0))})
    vroots={allroots[x] for x in hit}
    after=set()   # code resumes at the next old instruction after a patch
    for x in hit:
        for a,i in explore(allroots[x])[0].items():
            if i is not None and any(o in dset for o in range(a-T0,a-T0+i.size)): after.add(a+i.size)
    pe.img[T0-pe.base:T0-pe.base+Tn]=new; cache.clear(); tables.clear(); variant=True
    vroots|={a for a in after|{x for x in seen if intext(x)} if dis(a) is not None}
    for r in list(vroots):   # a hook that was called returns behind its call
        for a,i in explore(r)[0].items():
            if i is not None and mn(i)=='call' and outside(i): vroots.add(a+5)
    vroots=sorted(vroots); nv=max(1,nfiles//8); fs=[open(f'{out}/{mod}_v{k:02d}.c','w') for k in range(nv)]
    for f in fs: f.write(f'#include "cpu.h"\n#include "{mod}_funcs.h"\n')
    for num,r in enumerate(vroots): emit(r,fs[num%nv],num)
    for f in fs: f.close()
    masked={a+q for a in vmask for q in range(4)}; bycov={}
    for lo,hi,num in vcovs: bycov.setdefault(num,[]).append((lo,hi))
    for num in range(len(vroots)):
        h=2166136261
        for lo,hi in sorted(bycov[num]):
            for a in range(lo,hi): h=((h^(0 if a in masked else new[a-T0]))*16777619)&0xffffffff
        vhash.append(h)
    print('variants',len(vroots),'of',len(hit),'patched functions')
with open(f'{out}/{mod}_funcs.h','w') as f:
    f.write(f'extern u8 ov_{mod}[];\n')
    for r in allroots: f.write(f'void f_{r:x}(CPU*);\n')
    for r in vroots: f.write(f'void p_{r:x}(CPU*);\n')
with open(f'{out}/{mod}_table.c','w') as f:
    f.write(f'#include "cpu.h"\n#include "{mod}_funcs.h"\nu8 ov_{mod}[{len(allroots)}];\nstatic const GuestFn fns[]={{\n')
    for r in allroots: f.write(f'{{0x{r:x}u,f_{r:x}}},\n')
    f.write('};\nstatic const GuestCov covs[]={\n'+''.join(f'{{0x{a:x}u,0x{b:x}u,{n}}},\n' for a,b,n in sorted(covs))+'};\n')
    if vroots:
        f.write('static const GuestVar vars[]={\n'+''.join(f'{{0x{r:x}u,p_{r:x},0x{h:x}u}},\n' for r,h in zip(vroots,vhash))+'};\nstatic const GuestCov vcovs[]={\n'+''.join(f'{{0x{a:x}u,0x{b:x}u,{n}}},\n' for a,b,n in sorted(vcovs,key=lambda x:(x[2],x[0])))+'};\nstatic const u32 vmask[]={'+','.join(map(hex,sorted(vmask)|[0] if False else sorted(vmask)+[0]))+'};\n')
    h=2166136261
    for b in textorig: h=((h^b)*16777619)&0xffffffff
    f.write(f'static GuestModule m={{"{mod}",0x{pe.base:x}u,0x{pe.size:x}u,0x{T0:x}u,0x{T1:x}u,0x{pe.entry:x}u,0x{h:x}u,{len(allroots)},{len(covs)},fns,covs,ov_{mod}'+(f',vars,vcovs,vmask,{len(vroots)},{len(vcovs)},{len(vmask)}' if vroots else '')+f'}};\n__attribute__((constructor)) static void reg(void){{guest_register(&m);}}\n')
print('instructions emitted',sum(sizes),'unsupported',unsup.most_common(40))
for w,l in flaglive.items(): print('flags live at',w,len(l),[(hex(a),hex(b),m) for a,b,m in l[:40]])

# Unsupported opcodes only matter in code that is really reachable: follow direct calls and code addresses from the entry point.
live=set(); work=[pe.entry]+[v for _,v in pe.exports if intext(v)]; dataref={pe.u32(a) for a in relocs} if relocs else {pe.u32(a) for n,va,sz,ch,rs in pe.sections if n in('.rdata','.data') for a in range(va,va+rs-3,4)}
work+=[r for r in dataref if r in done]
while work:
    r=work.pop()
    if r in live: continue
    live.add(r)
    for i in explore(r)[0].values():
        if i is None: continue
        for o in i.operands:
            if o.type==X86_OP_IMM and (o.imm&0xffffffff) in done: work.append(o.imm&0xffffffff)
print('live functions',len(live),'of',len(done))
for e,a,w in where:
    if e in live: print(f'  unsupported in live code: {w} at {a:x} (function {e:x})')
