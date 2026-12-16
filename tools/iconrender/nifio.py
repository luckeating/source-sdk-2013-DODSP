import struct, numpy as np
class Nif:
    def __init__(s,path):
        d=open(path,'rb').read(); s.raw=d
        i=d.index(b'\n')+1; s.hdr_line=d[:i]
        s.ver,=struct.unpack_from('<I',d,i); i+=4; s.endian=d[i]; i+=1
        s.uv,nb,s.bsver=struct.unpack_from('<III',d,i); i+=12
        s.export=[]
        for _ in range(3):
            l=d[i]; s.export.append(d[i+1:i+1+l]); i+=1+l
        nt,=struct.unpack_from('<H',d,i); i+=2; s.types=[]
        for _ in range(nt):
            l,=struct.unpack_from('<I',d,i); i+=4; s.types.append(d[i:i+l].decode()); i+=l
        s.btype=list(struct.unpack_from('<%dH'%nb,d,i)); i+=2*nb
        sizes=struct.unpack_from('<%dI'%nb,d,i); i+=4*nb
        ns,s.maxlen=struct.unpack_from('<II',d,i); i+=8; s.strings=[]
        for _ in range(ns):
            l,=struct.unpack_from('<I',d,i); i+=4; s.strings.append(d[i:i+l].decode('latin1')); i+=l
        ng,=struct.unpack_from('<I',d,i); i+=4; assert ng==0
        s.blocks=[]
        for z in sizes: s.blocks.append(d[i:i+z]); i+=z
        nr,=struct.unpack_from('<I',d,i); i+=4
        s.roots=list(struct.unpack_from('<%di'%nr,d,i)); i+=4*nr
        assert i==len(d),(i,len(d))
    def tname(s,b): return s.types[s.btype[b]]
    def save(s,path=None):
        o=bytearray(s.hdr_line)
        o+=struct.pack('<I',s.ver)+bytes([s.endian])+struct.pack('<III',s.uv,len(s.blocks),s.bsver)
        for e in s.export: o+=bytes([len(e)])+e
        o+=struct.pack('<H',len(s.types))
        for t in s.types: o+=struct.pack('<I',len(t))+t.encode()
        o+=struct.pack('<%dH'%len(s.blocks),*s.btype)+struct.pack('<%dI'%len(s.blocks),*[len(b) for b in s.blocks])
        o+=struct.pack('<II',len(s.strings),max([len(x) for x in s.strings]+[0]))
        for x in s.strings: o+=struct.pack('<I',len(x))+x.encode('latin1')
        o+=struct.pack('<I',0)
        for b in s.blocks: o+=b
        o+=struct.pack('<I',len(s.roots))+struct.pack('<%di'%len(s.roots),*s.roots)
        o=bytes(o)
        if path: open(path,'wb').write(o)
        return o
