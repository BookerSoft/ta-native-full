"""Minimal PE32 loader: sections, imports, TLS."""
import struct
class PE:
    def __init__(s, path, base=None):
        s.raw = d = open(path,'rb').read()
        u32=lambda o: struct.unpack_from('<I',d,o)[0]; u16=lambda o: struct.unpack_from('<H',d,o)[0]
        pe=u32(0x3c); assert d[pe:pe+4]==b'PE\0\0' and u16(pe+4)==0x14c, 'need a 32-bit x86 PE'
        n=u16(pe+6); opt=pe+24; so=opt+u16(pe+20)
        s.base=u32(opt+28); s.entry=s.base+u32(opt+16); s.size=u32(opt+56)
        s.img=bytearray(s.size); hdr=u32(opt+60); s.img[:hdr]=d[:hdr]
        s.sections=[]
        for i in range(n):
            o=so+40*i; name=d[o:o+8].rstrip(b'\0').decode()
            vs,va,rs,rp=struct.unpack_from('<4I',d,o+8); ch=u32(o+36)
            k=min(rs,max(vs,rs)); s.img[va:va+k]=d[rp:rp+k][:max(0,s.size-va)]
            s.sections.append((name,s.base+va,max(vs,rs),ch,rs))
        s.dirs=[struct.unpack_from('<2I',d,opt+96+8*i) for i in range(16)]
        if base and base!=s.base:   # move the image, as the Windows loader does when an address is taken
            rl=[v-s.base for v in s.relocs()]; d_=base-s.base
            if not rl: raise SystemExit('no relocations: cannot move '+path)
            for r in rl: struct.pack_into('<I',s.img,r,(struct.unpack_from('<I',s.img,r)[0]+d_)&0xffffffff)
            s.sections=[(n,va+d_,sz,ch,rs) for n,va,sz,ch,rs in s.sections]; s.entry+=d_; s.base=base
        s.imports=[]  # (iat_va, dll, name-or-ordinal)
        o=s.dirs[1][0]
        while o:
            ilt,_,_,nm,iat=struct.unpack_from('<5I',s.img,o)
            if not nm: break
            dll=s.cstr(nm).lower(); t=ilt or iat; i=0
            while True:
                v=struct.unpack_from('<I',s.img,t+4*i)[0]
                if not v: break
                s.imports.append((s.base+iat+4*i,dll,(v&0xffff) if v>>31 else s.cstr(v+2))); i+=1
            o+=20
        s.exports=[]  # (name or ordinal, va)
        e=s.dirs[0][0]
        if e:
            b,nf,nn,af,an,ao=struct.unpack_from('<6I',s.img,e+16)
            f=[struct.unpack_from('<I',s.img,af+4*i)[0] for i in range(nf)]
            s.exports+=[(b+i,s.base+v) for i,v in enumerate(f) if v]
            for i in range(nn): s.exports.append((s.cstr(struct.unpack_from('<I',s.img,an+4*i)[0]),s.base+f[struct.unpack_from('<H',s.img,ao+2*i)[0]]))
    def relocs(s):
        r,n=s.dirs[5]; out=[]; e=r+n
        while r and r<e:
            pg,sz=struct.unpack_from('<2I',s.img,r)
            if not sz: break
            out+=[s.base+pg+(v&0xfff) for v in struct.unpack_from(f'<{(sz-8)//2}H',s.img,r+8) if v>>12==3]; r+=sz
        return out
    def cstr(s,rva): return bytes(s.img[rva:s.img.index(0,rva)]).decode('latin1')
    def u32(s,va): return struct.unpack_from('<I',s.img,va-s.base)[0]
    def bytes(s,va,n): return bytes(s.img[va-s.base:va-s.base+n])
