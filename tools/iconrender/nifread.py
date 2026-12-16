import struct, numpy as np, sys
sys.path.insert(0, __import__('os').path.dirname(__file__))
from nifio import Nif
from shapes import parse_avobj, FLAGS

def sstr(b,i):
    l,=struct.unpack_from('<I',b,i); return b[i+4:i+4+l].decode('latin1'), i+4+l

def decode_vb(vbytes, vd, nv):
    vs=(vd&0xF)*4; fl=(vd>>44)&0xFFF; flags=[FLAGS[k] for k in range(11) if fl>>k&1]
    a=np.frombuffer(vbytes,np.uint8)[:nv*vs].reshape(-1,vs); out={}
    p=0
    f=a[:,0:16].copy().view(np.float32); out['pos']=f[:,:3]; p=16
    if 'UV' in flags: out['uv']=a[:,p:p+4].copy().view(np.float16).astype(np.float32); p+=4
    nb=lambda x:x.astype(np.float32)/127.5-1
    if 'NORMAL' in flags: out['nrm']=nb(a[:,p:p+3]); p+=4
    return out

def shapes(path):
    n=Nif(path); res=[]
    # world transforms: walk NiNodes from roots
    def mat(o):
        R=np.array(o['rot'],np.float32).reshape(3,3); t=np.array(o['tr'],np.float32); return R,t,o['scale']
    parent={}
    for bi,b in enumerate(n.blocks):
        t=n.tname(bi)
        if t in ('NiNode','BSFadeNode','BSLeafAnimNode','BSOrderedNode','NiBillboardNode','BSMultiBoundNode'):
            o,i=parse_avobj(b); i+=0
            nc,=struct.unpack_from('<I',b,i); kids=struct.unpack_from('<%di'%nc,b,i+4)
            for k in kids:
                if k>=0: parent[k]=bi
    def world(bi):
        R=np.eye(3,dtype=np.float32); t=np.zeros(3,np.float32); s=1.0
        chain=[]
        x=bi
        while x is not None:
            chain.append(x); x=parent.get(x)
        for x in reversed(chain):
            o,_=parse_avobj(n.blocks[x]); r,tt,sc=mat(o)
            # child = parent * local ; NIF rotation rows
            t = t + s*(R@tt); R = R@r; s=s*sc
        return R,t,s
    for bi,b in enumerate(n.blocks):
        t=n.tname(bi)
        if t not in ('BSTriShape','BSDynamicTriShape','BSSubIndexTriShape'): continue
        o,i=parse_avobj(b)
        i+=16
        skin,shader,alpha=struct.unpack_from('<3i',b,i); i+=12
        vd,=struct.unpack_from('<Q',b,i); i+=8
        nt,nv,ds=struct.unpack_from('<HHI',b,i); i+=8
        vs=(vd&0xF)*4
        if ds>0:
            vb=b[i:i+nv*vs]; i+=nv*vs
            tris=np.frombuffer(b,np.uint16,nt*3,i).reshape(-1,3).astype(np.int64)
            V=decode_vb(vb,vd,nv)
        else:
            if skin<0: continue
            sb=n.blocks[skin]; data,part=struct.unpack_from('<ii',sb,0)
            p=n.blocks[part]; j=0
            npart,dsz,vsz,vdesc=struct.unpack_from('<IIIQ',p,j); j+=20
            vb=p[j:j+dsz]; j+=dsz; nvv=dsz//vsz if vsz else 0
            V=decode_vb(vb,vdesc,nvv)
            T=[]
            for _ in range(npart):
                pnv,pnt,pnb,pns,pnw=struct.unpack_from('<5H',p,j); j+=10
                j+=2*pnb
                hv=p[j]; j+=1
                if hv: j+=2*pnv
                hw=p[j]; j+=1
                if hw: j+=4*pnv*pnw
                lens=struct.unpack_from('<%dH'%pns,p,j); j+=2*pns
                hf=p[j]; j+=1
                if hf:
                    if pns==0: j+=6*pnt
                    else: j+=2*sum(lens)
                hb=p[j]; j+=1
                if hb: j+=pnv*pnw
                j+=2    # lod level (SSE: no globalVB byte - measured against StonehelmGuardCuirass_0)
                j+=8   # vertex desc
                tc=np.frombuffer(p,np.uint16,pnt*3,j).reshape(-1,3).astype(np.int64); j+=6*pnt
                T.append(tc)
            tris=np.concatenate(T) if T else np.zeros((0,3),np.int64)
        tex=None
        if shader>=0 and n.tname(shader)=='BSLightingShaderProperty':
            sb=n.blocks[shader]; j=4+4
            ne,=struct.unpack_from('<I',sb,j); j+=4+4*ne
            j+=4+4+4+8+8
            ts,=struct.unpack_from('<i',sb,j)
            if ts>=0:
                tb=n.blocks[ts]; k=0; nt2,=struct.unpack_from('<i',tb,k); k+=4
                if nt2>0: tex,_=sstr(tb,k)
        has_alpha = alpha>=0
        R,tt,s=world(bi)
        P=(V['pos']@R.T)*s+tt if 'pos' in V else None
        N=(V['nrm']@R.T) if 'nrm' in V else None
        res.append(dict(name=n.strings[o['name']] if 0<=o['name']<len(n.strings) else '', pos=P, nrm=N, uv=V.get('uv'), tris=tris, tex=tex, alpha=has_alpha))
    return res
if __name__=='__main__':
    import glob
    for f in sorted(glob.glob('/mnt/user-data/uploads/Meshes--Might and Magic/**/*.nif',recursive=True)):
        try:
            sh=shapes(f); print(f.split('Magic/')[1], [(s['name'],len(s['pos']),len(s['tris']),s['tex']) for s in sh])
        except Exception as e: print('ERR',f,e)
