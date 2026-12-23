r"""RFA-Mod: makes Anarchy's weapon camos.

    python make_camos.py <game>\build\pc\cache\items.vpp_pc <game>\camos

For each camo (CAMOS below) writes <out>\<camo>.cpeg_pc / .gpeg_pc: one texture pack holding every weapon colour map
(*_di.tga, DXT1) painted with the camo - the held view's from each <weapon>_high.str2_pc and the third-person view's
(*_low_di) from items_containers - each named "rfac_<camo>_" + the game's own name. Painting: decoded, the camo shaded by
the original's brightness, mip levels made again, encoded again. The loader loads a camo's pack while a match needs it
(bm_load_peg) and gives each gun its own materials pointing at these textures, so only that gun shows the camo. Needs
numpy and Pillow.
"""
import sys, os, struct, zlib, hashlib
import numpy as np
from PIL import Image

# ---- packfiles (version 6) ----
HDR=0x800
def U32(b,o): return struct.unpack_from('<I',b,o)[0]
def al(x,a): return (x+a-1)//a*a
def inflate(b, size):
    d=zlib.decompressobj(); out=d.decompress(b); return out[:size]
def read_pack(data):
    assert U32(data,0)==0x51890ACE, hex(U32(data,0))
    ver=U32(data,4); es=24 if ver==6 else 28; sa=12 if ver==6 else 16
    flags=U32(data,0x14C); n=U32(data,0x154); dsz=U32(data,0x15C); nsz=U32(data,0x160); datasz=U32(data,0x164); csz=U32(data,0x168)
    ns=HDR+al(dsz,0x800); ds=ns+al(nsz,0x800)
    dirb=data[HDR:HDR+dsz]; names=data[ns:ns+nsz]
    comp=bool(flags&1); cond=bool(flags&2)
    ents=[]; at=ds
    for i in range(n):
        o=i*es; nm=names[U32(dirb,o):names.index(b'\0',U32(dirb,o))].decode()
        off=U32(dirb,o+8); size=U32(dirb,o+sa); cs=U32(dirb,o+sa+4)
        if comp and not cond: ents.append((nm,off,size,cs,at)); at+=al(cs,0x800)
        else: ents.append((nm,off,size,cs,ds+off))
    cdata=None
    def get(e):
        nonlocal cdata
        nm,off,size,cs,st=e
        if not comp: return data[st:st+size]
        if not cond: return inflate(data[st:st+cs],size)
        if cdata is None: cdata=inflate(data[ds:ds+csz],datasz)
        return cdata[off:off+size]
    return dict(ver=ver,flags=flags,ents=ents,get=get)

# ---- DXT1 ----
def c565_to_rgb(c):
    r=((c>>11)&31).astype(np.float32)*255/31; g=((c>>5)&63).astype(np.float32)*255/63; b=(c&31).astype(np.float32)*255/31
    return np.stack([r,g,b],-1)
def decode_dxt1(buf,w,h):
    bw,bh=max(1,(w+3)//4),max(1,(h+3)//4)
    a=np.frombuffer(buf,dtype=np.uint8,count=bw*bh*8).reshape(bh*bw,8)
    c0=a[:,0].astype(np.uint32)|(a[:,1].astype(np.uint32)<<8); c1=a[:,2].astype(np.uint32)|(a[:,3].astype(np.uint32)<<8)
    p0=c565_to_rgb(c0); p1=c565_to_rgb(c1)
    gt=(c0>c1)[:,None]
    p2=np.where(gt,(2*p0+p1)/3,(p0+p1)/2); p3=np.where(gt,(p0+2*p1)/3,0)
    pal=np.stack([p0,p1,p2,p3],1)  # N,4,3
    bits=a[:,4].astype(np.uint32)|(a[:,5].astype(np.uint32)<<8)|(a[:,6].astype(np.uint32)<<16)|(a[:,7].astype(np.uint32)<<24)
    idx=np.stack([(bits>>(2*i))&3 for i in range(16)],1)  # N,16
    px=np.take_along_axis(pal,idx[:,:,None].astype(np.int64),1)  # N,16,3
    img=px.reshape(bh,bw,4,4,3).transpose(0,2,1,3,4).reshape(bh*4,bw*4,3)
    return img[:h,:w]
def to565(rgb):
    r=np.clip(np.round(rgb[...,0]*31/255),0,31).astype(np.uint32); g=np.clip(np.round(rgb[...,1]*63/255),0,63).astype(np.uint32); b=np.clip(np.round(rgb[...,2]*31/255),0,31).astype(np.uint32)
    return (r<<11)|(g<<5)|b
def encode_dxt1(img):
    h,w,_=img.shape; ph,pw=max(4,(h+3)//4*4),max(4,(w+3)//4*4)
    pad=np.zeros((ph,pw,3),np.float32); pad[:h,:w]=img
    if h<ph: pad[h:,:w]=img[-1:,:,:] if h>0 else 0
    if w<pw: pad[:,w:]=pad[:,w-1:w]
    bh,bw=ph//4,pw//4
    blocks=pad.reshape(bh,4,bw,4,3).transpose(0,2,1,3,4).reshape(-1,16,3)
    mean=blocks.mean(1,keepdims=True); d=blocks-mean
    cov=np.einsum('nki,nkj->nij',d,d)
    v=np.ones((len(blocks),3),np.float32)
    for _ in range(6):
        v=np.einsum('nij,nj->ni',cov,v); v/=np.linalg.norm(v,axis=1,keepdims=True)+1e-8
    t=np.einsum('nki,ni->nk',d,v)
    tmin=t.min(1); tmax=t.max(1)
    e0=mean[:,0]+v*tmax[:,None]; e1=mean[:,0]+v*tmin[:,None]
    c0=to565(e0); c1=to565(e1)
    # c0 > c1 for 4-colour mode
    swap=c0<c1; c0s=np.where(swap,c1,c0); c1s=np.where(swap,c0,c1); c0,c1=c0s,c1s
    eq=c0==c1
    c0=np.where(eq & (c0<0xFFFF), c0+0, c0)
    p0=c565_to_rgb(c0); p1=c565_to_rgb(c1)
    pal=np.stack([p0,p1,(2*p0+p1)/3,(p0+2*p1)/3],1)
    dist=((blocks[:,:,None,:]-pal[:,None,:,:])**2).sum(-1)
    idx=dist.argmin(2).astype(np.uint32)
    idx=np.where(eq[:,None],0,idx)
    bits=np.zeros(len(blocks),np.uint32)
    for i in range(16): bits|=idx[:,i]<<(2*i)
    out=np.zeros((len(blocks),8),np.uint8)
    out[:,0]=c0&255; out[:,1]=c0>>8; out[:,2]=c1&255; out[:,3]=c1>>8
    for i in range(4): out[:,4+i]=(bits>>(8*i))&255
    return out.tobytes()

# ---- camos ----
rng=np.random.default_rng(7)
def noise(w,h,scale,seed):
    r=np.random.default_rng(seed); gw,gh=max(2,int(w/scale)),max(2,int(h/scale))
    g=(r.random((gh,gw))*255).astype(np.uint8)
    return np.asarray(Image.fromarray(g).resize((w,h),Image.BICUBIC),np.float32)/255
def fbm(w,h,scale,seed,oct=3):
    t=np.zeros((h,w),np.float32); a=1; s=0
    for o in range(oct):
        t+=a*noise(w,h,scale/(2**o),seed+o); s+=a; a*=0.5
    return t/s
def bands(w,h,cols,scale,seed,digital=0):
    # layered blobs: each colour paints where its own noise passes a threshold
    out=np.zeros((h,w,3),np.float32); out[:]=cols[0]
    for i,c in enumerate(cols[1:]):
        n=fbm(w,h,scale,seed+10*i)
        if digital:
            n=np.asarray(Image.fromarray((n*255).astype(np.uint8)).resize((w//digital,h//digital),Image.BILINEAR).resize((w,h),Image.NEAREST),np.float32)/255
        m=n>0.52
        out[m]=c
    return out
def tiger(w,h,cols,seed):
    y,x=np.mgrid[0:h,0:w].astype(np.float32)
    warp=fbm(w,h,60,seed)*120
    s=np.sin((x*0.9+y*0.35+warp)/14.0)
    thick=fbm(w,h,40,seed+5)
    out=np.zeros((h,w,3),np.float32); out[:]=cols[0]
    out[s>0.55-0.5*thick]=cols[1]
    return out
def C(*hexes): return [np.array([int(h[i:i+2],16) for i in (0,2,4)],np.float32) for h in hexes]
CAMOS={
 'woodland': lambda w,h: bands(w,h,C('5a5f3c','3d4a2a','6b5236','1f1f19'),90,1),
 'desert':   lambda w,h: bands(w,h,C('c8ad7f','a88a5c','8a6d47','d9c7a1'),110,2),
 'urban':    lambda w,h: bands(w,h,C('8c8c8c','5e5e5e','b4b4b4','303030'),90,3),
 'arctic':   lambda w,h: bands(w,h,C('e6e9ec','bfc5cc','9aa3ad','f8f8f8'),110,4),
 'digital':  lambda w,h: bands(w,h,C('4b5a3a','2f3a24','76734f','1b1f16'),70,5,digital=8),
 'red_tiger':lambda w,h: tiger(w,h,C('9c2a1c','1a0c0a'),6),
 'gold':     lambda w,h: (lambda n: np.stack([np.full((h,w),212)*(0.85+0.3*n),np.full((h,w),168)*(0.85+0.3*n),np.full((h,w),70)*(0.85+0.3*n)],-1))(fbm(w,h,200,7,2)),
}
def apply(orig, camo):
    L=orig.mean(-1,keepdims=True)/255.0
    shade=np.clip(0.3+1.15*L,0,1.6)
    out=camo*shade
    return np.clip(out*0.88+orig*0.12,0,255)
def mips(img,n):
    lv=[img]
    for i in range(1,n):
        p=lv[-1]; h,w=p.shape[:2]; nh,nw=max(1,h//2),max(1,w//2)
        q=p[:nh*2,:nw*2].reshape(nh,2,nw,2,3).mean((1,3)) if h>1 and w>1 else np.asarray(Image.fromarray(p.astype(np.uint8)).resize((nw,nh)),np.float32)
        lv.append(q)
    return lv
WEAPONS=('rf_shotgun','mar_shotgun','player_magnet_gun','pwmaul','grav_implod','rail_driver','nano_rifle','rocket_launcher',
         'plasma_thrower','bullet_pistol','marl_gl','ppr_','pp_smg','rc_launcher','ppcr','plasma_beam','chain_light',
         'rf_enforcer','mar_nano_gl','ch_unicorn')

def peg_entries(cp):
    n=struct.unpack_from('<H',cp,0x10)[0]; na=0x18+n*48; out=[]
    for i in range(n):
        at=0x18+i*48; end=cp.index(b'\0',na); nm=cp[na:end].decode(); na=end+1
        off,w,h,fmt=struct.unpack_from('<IHHH',cp,at)
        out.append(dict(name=nm,off=off,w=w,h=h,fmt=fmt,mips=cp[at+27],size=struct.unpack_from('<I',cp,at+28)[0],entry=cp[at:at+48]))
    return out

def colour_maps(p):
    """name -> (entry, gpeg bytes): the weapons' DXT1 colour maps, the held view's and the third-person view's."""
    found={}
    for e in p['ents']:
        if not e[0].endswith('_high.str2_pc'): continue
        q=read_pack(bytes(p['get'](e)))
        cp=[bytes(q['get'](x)) for x in q['ents'] if x[0].endswith('.cpeg_pc')]
        gp=[bytes(q['get'](x)) for x in q['ents'] if x[0].endswith('.gpeg_pc')]
        if not cp or not gp: continue
        for t in peg_entries(cp[0]):
            if t['fmt']==400 and t['name'].lower().endswith('_di.tga'): found.setdefault(t['name'].lower(),(t,gp[0]))
    ents={e[0]:e for e in p['ents']}
    icp=bytes(p['get'](ents['items_containers.cpeg_pc'])); icg=bytes(p['get'](ents['items_containers.gpeg_pc']))
    for t in peg_entries(icp):
        if t['fmt']==400 and t['name'].lower().endswith('_di.tga') and t['name'].lower().startswith(WEAPONS):
            found.setdefault(t['name'].lower(),(t,icg))
    return found

def write_pack(maps, camo, out):
    prefix=f'rfac_{camo}_'
    names=sorted(maps); n=len(names)
    gpu=bytearray(); entries=bytearray(); text=bytearray()
    for nm in names:
        t,g=maps[nm]
        orig=decode_dxt1(g[t['off']:t['off']+max(1,t['w']//4)*max(1,t['h']//4)*8],t['w'],t['h'])
        data=b''.join(encode_dxt1(m) for m in mips(apply(orig,CAMOS[camo](t['w'],t['h'])),t['mips']))
        assert len(data)==t['size'],(nm,len(data),t['size'])
        while len(gpu)%16: gpu+=b'\0'
        e=bytearray(t['entry']); struct.pack_into('<I',e,0,len(gpu)); struct.pack_into('<I',e,0x14,0)
        entries+=e; gpu+=data
        text+=(prefix+t['name']).encode()+b'\0'
    cpu=bytearray(0x18)+entries+text
    cpu[0:4]=b'GEKV'; struct.pack_into('<HH',cpu,4,10,0)
    struct.pack_into('<II',cpu,8,len(cpu),len(gpu)); struct.pack_into('<HHHH',cpu,0x10,n,0,n,16)
    open(f'{out}/{camo}.cpeg_pc','wb').write(cpu); open(f'{out}/{camo}.gpeg_pc','wb').write(gpu)
    return n,len(gpu)

if __name__ == '__main__':
    p=read_pack(open(sys.argv[1],'rb').read())
    OUT=sys.argv[2]; os.makedirs(OUT,exist_ok=True)
    maps=colour_maps(p)
    only=sys.argv[3:] or list(CAMOS)
    for camo in only:
        n,size=write_pack(maps,camo,OUT)
        print(camo,n,'textures',size,'bytes')
