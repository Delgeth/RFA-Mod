r"""RFA-Mod: makes Anarchy's weapon camos.

    python make_camos.py <game>\build\pc\cache\items.vpp_pc <game>\camos

For each camo (CAMOS below) writes <out>\<camo>.cpeg_pc / .gpeg_pc: one texture pack holding every weapon colour map
(*_di.tga, DXT1) painted with the camo - the held view's from each <weapon>_high.str2_pc and the third-person view's
(*_low_di) from items_containers - each named "rfac_<camo>_" + the game's own name. Painting: decoded, the camo shaded by
the original's brightness, mip levels made again, encoded again. The loader loads a camo's pack while a match needs it
(bm_load_peg) and gives each gun its own materials pointing at these textures, so only that gun shows the camo. Needs
numpy and Pillow. The animated camos (ANIMATED) have twelve frames each, named "rfac_<camo>_<frame>_" + the game's name,
their held-view maps at half size; the loader shows the frames in turn. Most camos are drawn here; glacier, bedrock, brushed_steel and rusted_plate are the game's own
textures, found in the archives beside items.vpp_pc and tiled over each gun.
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
# ---- more patterns ----
def tiger_stripe(w,h,seed):
    # broken horizontal stripes, olive and khaki over black
    y,x=np.mgrid[0:h,0:w].astype(np.float32)
    warp=fbm(w,h,80,seed)*90
    out=np.zeros((h,w,3),np.float32); out[:]=C('6b6a3e')[0]
    s1=np.sin((y*1.0+warp+fbm(w,h,30,seed+3)*25)/9.0)
    gap=fbm(w,h,45,seed+7)
    out[(s1>0.45)&(gap>0.42)]=C('1a1a12')[0]
    s2=np.sin((y*0.9+warp*0.7)/13.0+1.7)
    out[(s2>0.7)&(gap<0.5)]=C('8f8158')[0]
    return out
def hex_grid(w,h,size,cols,seed):
    y,x=np.mgrid[0:h,0:w].astype(np.float32)
    q=(x*np.sqrt(3)/3-y/3)/size; r=(y*2/3)/size
    # cube rounding to the nearest hex
    cx,cz=q,r; cy=-cx-cz
    rx,ry,rz=np.round(cx),np.round(cy),np.round(cz)
    dx,dy,dz=np.abs(rx-cx),np.abs(ry-cy),np.abs(rz-cz)
    m1=(dx>dy)&(dx>dz); m2=(~m1)&(dy>dz)
    rx=np.where(m1,-ry-rz,rx); ry=np.where(m2,-rx-rz,ry); rz=np.where(~m1&~m2,-rx-ry,rz)
    edge=np.maximum(np.maximum(np.abs(cx-rx),np.abs(cy-ry)),np.abs(cz-rz))
    cell=(np.abs(rx*73856093+rz*19349663).astype(np.int64)+seed)%len(cols)
    out=np.array(cols,np.float32)[cell]
    out[edge>0.42]=out[edge>0.42]*0.5
    return out
def splinter(w,h,cols,seed):
    # angular shards: straight-edged patches of colour (a few rotated noise fields made blocky) and rain streaks
    r=np.random.default_rng(seed); out=np.zeros((h,w,3),np.float32); out[:]=cols[0]
    y,x=np.mgrid[0:h,0:w].astype(np.float32)
    for i,c in enumerate(cols[1:]):
        ang=r.uniform(0,np.pi); u=x*np.cos(ang)+y*np.sin(ang); v=-x*np.sin(ang)+y*np.cos(ang)
        n=noise(w,h,60,seed+20*i)
        band=(np.floor(u/70)+np.floor(v/38)*3)%5
        out[(n>0.5)&(band<2+i%2)]=c
    streak=(np.abs(((x+y*0.25)%11)-5.5)<0.6)&(noise(w,h,25,seed+99)>0.55)
    out[streak]=out[streak]*0.55
    return out
def carbon_fiber(w,h):
    y,x=np.mgrid[0:h,0:w].astype(np.float32); t=16
    cx=(np.floor(x/t)+np.floor(y/t))%2
    fx=(x%t)/t; fy=(y%t)/t
    weave=np.where(cx==0,np.sin(fy*np.pi),np.sin(fx*np.pi))
    sheen=0.5+0.5*np.sin((x+y)/90.0)
    v=34+46*weave+26*sheen*weave
    return np.stack([v,v,v*1.08],-1)
def blood_red(w,h):
    n=fbm(w,h,120,81,4); vein=np.clip(1-np.abs(fbm(w,h,60,83,3)-0.5)*7,0,1)**2
    base=np.stack([110+70*n,10+12*n,12+12*n],-1)
    return base*(1-0.65*vein[...,None])
def ocean(w,h):
    y,x=np.mgrid[0:h,0:w].astype(np.float32)
    wave=np.sin((x*0.6+y+fbm(w,h,70,91)*120)/22.0)
    out=bands(w,h,C('1f4e79','16325a','2f7fb5','0c1c33'),90,92,digital=6)
    out[wave>0.8]=out[wave>0.8]*0.75+np.array([60,140,190],np.float32)*0.25
    return out

# ---- the game's own textures as camos (found in the archives beside items.vpp_pc) ----
def dxt5_colour(buf,w,h):
    bw,bh=max(1,(w+3)//4),max(1,(h+3)//4)
    a=np.frombuffer(buf,dtype=np.uint8,count=bw*bh*16).reshape(-1,16)[:,8:].copy()
    return decode_dxt1(a.tobytes(),w,h)
SOURCE_ARCHIVES=('ice_precache','surface_precache','natural_precache','mp_precache','humans','items')
_source_dir=None; _sources={}
def find_sources(names):
    """the game's textures by name -> rgb arrays, from the archives beside items.vpp_pc (and the containers in them)."""
    want={n.lower() for n in names}-set(_sources)
    def walk(data,depth=0):
        p=read_pack(data); byname={e[0]:e for e in p['ents']}
        for e in p['ents']:
            if not want: return
            nm=e[0]
            if nm.endswith(('.str2_pc','.vpp_pc')) and depth<2:
                try: walk(bytes(p['get'](e)),depth+1)
                except Exception: pass
            elif nm.endswith(('.cpeg_pc','.cvbm_pc')):
                gname=nm[:-7]+('gpeg_pc' if nm.endswith('.cpeg_pc') else 'gvbm_pc')
                if gname not in byname: continue
                cp=bytes(p['get'](e))
                if cp[:4]!=b'GEKV': continue
                hits=[t for t in peg_entries(cp) if t['name'].lower() in want and t['fmt'] in (400,402)]
                if not hits: continue
                g=bytes(p['get'](byname[gname]))
                for t in hits:
                    k=t['name'].lower()
                    if k not in want: continue
                    dec=decode_dxt1 if t['fmt']==400 else dxt5_colour
                    _sources[k]=dec(g[t['off']:],t['w'],t['h']); want.discard(k)
    for f in SOURCE_ARCHIVES:
        if not want: break
        path=os.path.join(_source_dir,f+'.vpp_pc')
        if os.path.exists(path): walk(open(path,'rb').read())
    missing=[n for n in names if n.lower() not in _sources]
    if missing: raise SystemExit('not found in the game: '+', '.join(missing))
def tex(name, tiles=2.0, level=None, tint=None, contrast=1.0):
    """the game's texture <name> tiled about <tiles> times across a gun's colour map; level: the mean brightness it's
    set to (None: as it is); tint: a colour it's multiplied by; contrast about its mean."""
    def make(w,h):
        find_sources([name]); src=_sources[name.lower()].astype(np.float32)
        size=max(16,int(min(w,h)/tiles)); sh,sw=src.shape[:2]
        tile=np.asarray(Image.fromarray(src.astype(np.uint8)).resize((size,max(16,int(size*sh/sw))),Image.LANCZOS),np.float32)
        out=np.tile(tile,(-(-h//tile.shape[0]),-(-w//tile.shape[1]),1))[:h,:w]
        m=out.mean()
        if contrast!=1.0: out=m+(out-m)*contrast
        if level is not None and m>1: out=out*(level/m)
        if tint is not None: out=out*(np.array(tint,np.float32)/255.0)
        return np.clip(out,0,255)
    return make

CAMOS.update({
 'tiger_stripe': lambda w,h: tiger_stripe(w,h,11),
 'hex':          lambda w,h: hex_grid(w,h,22,C('4a525a','5a6670','3e454c','2f6070'),3),
 'splinter':     lambda w,h: splinter(w,h,C('8a8a6a','5a6b3a','3b4a2a','6a5236'),12),
 'carbon_fiber': carbon_fiber,
 'blood_red':    blood_red,
 'ocean':        ocean,
 'glacier':      tex('ter_ice_floor_smooth_di.tga',1.5,level=150,tint=(205,225,255),contrast=1.3),
 'bedrock':      tex('ter_sur_rock_tile_03_di.tga',1.5,level=105,contrast=1.3),
 'brushed_steel':tex('prp_metal_brushed_a_di.tga',1.5,level=170,contrast=1.2),
 'rusted_plate': tex('prp_metal_panels_rust_a_di.tga',1.5,level=115,contrast=1.2),
})

# ---- animated camos: frames shown in turn by the loader (kCamos' frames / frameMs); each frame its own textures ----
def noise_tile(w,h,scale,seed):
    # noise that wraps at the edges (a grid tiled 3×3, smoothed, the middle kept), so a pattern can slide round
    r=np.random.default_rng(seed); gw,gh=max(2,int(w/scale)),max(2,int(h/scale))
    g=(r.random((gh,gw))*255).astype(np.uint8)
    big=np.asarray(Image.fromarray(np.tile(g,(3,3))).resize((w*3,h*3),Image.BICUBIC),np.float32)/255
    return big[h:2*h,w:2*w]
def fbm_tile(w,h,scale,seed,oct=3):
    t=np.zeros((h,w),np.float32); a=1; s=0
    for o in range(oct):
        t+=a*noise_tile(w,h,scale/(2**o),seed+o); s+=a; a*=0.5
    return t/s
def lava(w,h,f,F):
    # dark crust with glowing cracks that slide along the gun, one texture width per loop
    n=fbm_tile(w,h,70,21,4); n2=fbm_tile(w,h,30,31,3)
    shift=int(round(f*w/F)); n=np.roll(n,shift,1); n2=np.roll(n2,shift,1)
    crack=np.clip(1-np.abs(n-0.5)*9,0,1)**1.5
    heat=np.clip(crack+0.35*np.clip(n2-0.55,0,1)*3,0,1)
    crust=np.stack([np.full((h,w),34.),np.full((h,w),14.),np.full((h,w),8.)],-1)*(0.7+0.6*n2[...,None])
    hot=np.stack([255*np.ones((h,w)),50+150*heat**2,10+30*heat**3],-1)  # (orange, yellow at the hottest)
    return crust*(1-heat[...,None])+hot*heat[...,None]
def neon(w,h,f,F):
    # near-black with cyan and magenta circuit lines whose brightness pulses, and a bright band sweeping along
    y,x=np.mgrid[0:h,0:w].astype(np.float32)
    cell=max(8,w//16)
    gx=np.abs(((x+cell*0.5*(np.floor(y/cell)%2))%cell)-cell/2)<max(1,cell//14)
    gy=np.abs((y%cell)-cell/2)<max(1,cell//14)
    keep=noise_tile(w,h,cell*2,41)>0.45
    lines=(gx|gy)&keep
    magenta=noise_tile(w,h,cell*4,43)>0.5
    pulse=0.45+0.55*(0.5+0.5*np.sin(2*np.pi*f/F))
    sweep=np.exp(-((((x/w)-(f/F))%1.0)-0.5)**2/0.004)
    out=np.zeros((h,w,3),np.float32); out[:]=(12,12,22)
    col=np.where(magenta[...,None],np.array([255,40,200],np.float32),np.array([30,230,255],np.float32))
    b=np.clip(pulse+0.8*sweep,0,1.6)[...,None]
    out=np.where(lines[...,None],np.clip(col*b,0,255),out+np.array([10,10,30],np.float32)*sweep[...,None])
    return out
def glitch(w,h,f,F):
    # digital camo whose rows of blocks jump sideways and flash cyan / magenta, different every frame
    base=bands(w,h,C('1b2a3a','0e1620','2f6f8f','0a0a10'),70,51,digital=8)
    r=np.random.default_rng(1000+f)
    blk=max(4,w//32); out=base.copy()
    for _ in range(6):
        y0=int(r.integers(0,max(1,h//blk)))*blk; hh=blk*int(r.integers(1,4))
        out[y0:y0+hh]=np.roll(out[y0:y0+hh],int(r.integers(-w//4,w//4)),1)
    for _ in range(10):
        by=int(r.integers(0,max(1,h//blk)))*blk; bx=int(r.integers(0,max(1,w//blk)))*blk
        out[by:by+blk,bx:bx+blk*int(r.integers(1,5))]=(0,255,240) if r.random()<0.5 else (255,0,170)
    return out
# ---- level camos: not sold, each weapon's once the player's Anarchy level reaches it (the loader's kCamos level) ----
def caution(w,h):
    # yellow and black hazard stripes, worn at the edges and scuffed
    y,x=np.mgrid[0:h,0:w].astype(np.float32)
    period=max(16,w/8)
    s=((x+y)%period)<period/2
    out=np.where(s[...,None],np.array([235,190,20],np.float32),np.array([22,20,18],np.float32))
    wear=fbm(w,h,40,201,4)
    chip=wear>0.66
    out[chip]=out[chip]*0.35+np.array([120,118,112],np.float32)*0.65   # (bare metal where the paint's chipped)
    grime=fbm(w,h,120,203,3)
    return out*(0.8+0.35*grime[...,None])
def mars_dust(w,h):
    # rusty red Martian dust over dark rock, with fine cracks
    n=fbm(w,h,140,211,4); fine=fbm(w,h,25,213,3)
    crack=np.clip(1-np.abs(fbm(w,h,50,215,3)-0.5)*14,0,1)
    base=np.stack([150+70*n,62+40*n,30+22*n],-1)*(0.85+0.3*fine[...,None])
    return base*(1-0.6*crack[...,None])
def circuit(w,h):
    # green circuit board: copper-gold traces on solder mask, with pads
    y,x=np.mgrid[0:h,0:w].astype(np.float32)
    cell=max(8,w//24)
    out=np.zeros((h,w,3),np.float32); out[:]=(18,70,38)
    out=out*(0.85+0.3*fbm(w,h,90,221,2)[...,None])
    keepx=noise(w,h,cell*3,223)>0.5; keepy=noise(w,h,cell*3,225)>0.55
    t=max(1,cell//6)
    hx=(np.abs((y%cell)-cell/2)<t)&keepx
    vy=(np.abs((x%cell)-cell/2)<t)&keepy
    trace=hx|vy
    out[trace]=(190,150,60)
    cx=(x%cell)-cell/2; cy=(y%cell)-cell/2
    pad=((cx**2+cy**2)<(t*2.2)**2)&(noise(w,h,cell*2,227)>0.6)
    out[pad]=(225,200,120)
    hole=((cx**2+cy**2)<(t*0.9)**2)&pad
    out[hole]=(25,25,20)
    return out
def dragon_scale(w,h):
    # overlapping scales in deep green and teal, each lighter at its top edge
    y,x=np.mgrid[0:h,0:w].astype(np.float32)
    sz=max(10,w/14)
    row=np.floor(y/(sz*0.6)); xo=x+(row%2)*sz/2
    cx=(xo%sz)-sz/2; cy=(y%(sz*0.6))-sz*0.6
    d=np.sqrt(cx**2+cy**2)/sz
    shade=np.clip(1.15-d*1.1,0.35,1.15)
    tone=noise(w,h,sz*3,231)
    col=np.stack([20+30*tone,90+50*tone,70+60*tone],-1)
    rim=(d>0.42)&(d<0.5)
    out=col*shade[...,None]
    out[rim]=out[rim]*0.4
    return out
def chrome(w,h):
    # polished chrome: bright, banded reflections of a sky and a dark horizon
    y,x=np.mgrid[0:h,0:w].astype(np.float32)
    warp=fbm(w,h,160,241,3)*0.35
    t=(y/h+0.25*np.sin(x/w*2*np.pi)+warp)%1.0
    band=np.interp(t,[0,0.3,0.45,0.5,0.62,0.8,1.0],[245,200,60,30,170,235,245])
    v=band*(0.92+0.12*fbm(w,h,20,243,2))
    return np.stack([v,v*1.01,v*1.06],-1)
def aurora(w,h,f,F):
    # a night sky's green and violet curtains rippling along the gun, stars behind
    y,x=np.mgrid[0:h,0:w].astype(np.float32)
    ph=2*np.pi*f/F
    n=fbm_tile(w,h,80,251,3); shift=int(round(f*w/F)); n=np.roll(n,shift,1)
    wave=np.sin(x/w*2*np.pi*2+ph+n*4)
    band1=np.exp(-((y/h-0.35-0.12*wave)**2)/0.012)
    band2=np.exp(-((y/h-0.68+0.1*np.sin(x/w*2*np.pi*3-ph+n*3))**2)/0.009)
    out=np.zeros((h,w,3),np.float32); out[:]=(6,8,22)
    stars=noise(w,h,3,253)>0.965
    out[stars]=(150,160,200)
    out=out+band1[...,None]*np.array([40,255,140],np.float32)+band2[...,None]*np.array([170,60,255],np.float32)
    return np.clip(out,0,255)
CAMOS.update({'caution':caution,'mars_dust':mars_dust,'circuit':circuit,'dragon_scale':dragon_scale,'chrome':chrome})
LEVEL_CAMOS=('caution','mars_dust','circuit','dragon_scale','chrome','aurora')
ANIMATED={'neon':(neon,12),'glitch':(glitch,12),'lava':(lava,12),'aurora':(aurora,12)}
GLOWING={'neon','lava','aurora'}  # (painted brighter: they read as lit)
# Every camo in the loader's kCamos order: the stills sold, the animated ones sold, then the level camos.
ORDER=[c for c in CAMOS if c not in LEVEL_CAMOS]+[c for c in ANIMATED if c not in LEVEL_CAMOS]+list(LEVEL_CAMOS)

def apply_glow(orig, camo):
    L=orig.mean(-1,keepdims=True)/255.0
    shade=np.clip(0.75+0.5*L,0,1.4)
    return np.clip(camo*shade*0.93+orig*0.07,0,255)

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
         'rf_enforcer','mar_nano_gl','ch_unicorn','remote_charge')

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
    names=sorted(maps)
    animated=camo in ANIMATED
    frames=ANIMATED[camo][1] if animated else 1
    gpu=bytearray(); entries=bytearray(); text=bytearray(); n=0
    for nm in names:
        if animated and nm.startswith('remote_charge'): continue  # (kept out: each animated pack fits 25 MB)
        t,g=maps[nm]
        orig=decode_dxt1(g[t['off']:t['off']+max(1,t['w']//4)*max(1,t['h']//4)*8],t['w'],t['h'])
        w,h,nmips=t['w'],t['h'],t['mips']
        if animated and w>256:  # (an animated camo's held-view maps at half size: twelve of each)
            orig=np.asarray(Image.fromarray(np.clip(orig,0,255).astype(np.uint8)).resize((w//2,h//2),Image.BOX),np.float32)
            w,h,nmips=w//2,h//2,max(1,nmips-1)
        for f in range(frames):
            pat=ANIMATED[camo][0](w,h,f,frames) if animated else CAMOS[camo](w,h)
            img=apply_glow(orig,pat) if camo in GLOWING else apply(orig,pat)
            data=b''.join(encode_dxt1(m) for m in mips(img,nmips))
            while len(gpu)%16: gpu+=b'\0'
            e=bytearray(t['entry']); struct.pack_into('<IHH',e,0,len(gpu),w,h); struct.pack_into('<I',e,0x14,0)
            e[27]=nmips; struct.pack_into('<I',e,28,len(data))
            entries+=e; gpu+=data; n+=1
            text+=(prefix+(f'{f:02d}_' if animated else '')+t['name']).encode()+b'\0'
    cpu=bytearray(0x18)+entries+text
    cpu[0:4]=b'GEKV'; struct.pack_into('<HH',cpu,4,10,0)
    struct.pack_into('<II',cpu,8,len(cpu),len(gpu)); struct.pack_into('<HHHH',cpu,0x10,n,0,n,16)
    open(f'{out}/{camo}.cpeg_pc','wb').write(cpu); open(f'{out}/{camo}.gpeg_pc','wb').write(gpu)
    return n,len(gpu)

if __name__ == '__main__':
    p=read_pack(open(sys.argv[1],'rb').read())
    _source_dir=os.path.dirname(os.path.abspath(sys.argv[1]))
    OUT=sys.argv[2]; os.makedirs(OUT,exist_ok=True)
    maps=colour_maps(p)
    only=sys.argv[3:] or ORDER
    for camo in only:
        n,size=write_pack(maps,camo,OUT)
        print(camo,n,'textures',size,'bytes')
