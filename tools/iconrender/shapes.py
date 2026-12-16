import struct, numpy as np
FLAGS=['VERTEX','UV','UV2','NORMAL','TANGENT','COLOR','SKIN','LAND','EYE','INST','FULLPREC']
def parse_avobj(b):
    i=0; name,ne=struct.unpack_from('<iI',b,i); i+=8; extra=struct.unpack_from('<%di'%ne,b,i); i+=4*ne
    ctrl,flags=struct.unpack_from('<iI',b,i); i+=8
    tr=struct.unpack_from('<3f',b,i); i+=12; rot=struct.unpack_from('<9f',b,i); i+=36; sc,=struct.unpack_from('<f',b,i); i+=4
    col,=struct.unpack_from('<i',b,i); i+=4
    return dict(name=name,extra=extra,ctrl=ctrl,flags=flags,tr=tr,rot=rot,scale=sc,coll=col),i
def parse_trishape(b):
    o,i=parse_avobj(b)
    o['bound']=struct.unpack_from('<4f',b,i); i+=16
    o['skin'],o['shader'],o['alpha']=struct.unpack_from('<3i',b,i); i+=12
    vd,=struct.unpack_from('<Q',b,i); i+=8; o['vdesc']=vd
    nt,nv,ds=struct.unpack_from('<HHI',b,i); i+=8
    o['ntri'],o['nvert'],o['dsize']=nt,nv,ds
    vsize=(vd&0xF)*4; fl=(vd>>44)&0xFFF; o['vsize']=vsize; o['flags_v']=[FLAGS[k] for k in range(11) if fl>>k&1]
    o['offsets']=[(vd>>(4*k))&0xF for k in range(1,11)]
    vb=b[i:i+nv*vsize]; i+=nv*vsize
    tris=np.frombuffer(b,np.uint16,nt*3,i).reshape(-1,3); i+=nt*6
    o['vbytes']=vb; o['tris']=tris
    o['tail']=b[i:]
    assert ds==nv*vsize+nt*6,(ds,nv,vsize,nt)
    return o
def decode_verts(o):
    vs=o['vsize']; a=np.frombuffer(o['vbytes'],np.uint8).reshape(-1,vs)
    full='FULLPREC' in o['flags_v']; out={}
    p=0
    if full or True:  # SSE (bsver 100) vertex positions are always float32
        f=a[:,0:16].copy().view(np.float32); out['pos']=f[:,:3]; out['bitx']=f[:,3]; p=16
    else:
        h=a[:,0:8].copy().view(np.float16).astype(np.float32); out['pos']=h[:,:3]; out['bitx']=h[:,3]; p=8
    if 'UV' in o['flags_v']: out['uv']=a[:,p:p+4].copy().view(np.float16).astype(np.float32); p+=4
    nb=lambda x:x.astype(np.float32)/127.5-1
    if 'NORMAL' in o['flags_v']: out['nrm']=nb(a[:,p:p+3]); out['bity']=nb(a[:,p+3]); p+=4
    if 'TANGENT' in o['flags_v']: out['tan']=nb(a[:,p:p+3]); out['bitz']=nb(a[:,p+3]); p+=4
    if 'COLOR' in o['flags_v']: out['col']=a[:,p:p+4]; p+=4
    out['used']=p
    return out
