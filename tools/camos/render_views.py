r"""RFA-Mod: renders the CAMOS screen's turning gun, one turn for each camo.

    python render_views.py <game>\build\pc\cache\items.vpp_pc <game>\camos [weapon ...]

Writes, for each weapon (WEAPONS), <out>\views_<weapon>.cpeg_pc / .gpeg_pc: for no camo ("none") and each camo
(make_camos.ORDER, an animated one's frames in turn), FRAMES pictures of its third-person model (painted as make_camos paints its colour maps) turning
once round, in that order (none, then the loader's kCamos order), each look's named "rfac_view_<i>.tga" - the same
FRAMES names for every look of every weapon: the game's bitmaps are never freed (bmpman hands out each new name's slot
once, and only a few thousand are spare), so the loader makes the shown weapon's and look's pictures the current ones
for those names (as the game does when a peg holding a name already loaded comes in) (DXT1, one mip level, on the screen's dark backdrop). The loader loads them when the CAMOS
screen opens (rfa_anarchy_camo_view) and the screen shows them in turn. Software-rendered here (no game, no Blender):
a z-buffer, the model's normals lit by one light. Needs numpy and Pillow, make_camos.py beside it and
tools\blender\rfa_animation_tools\rfa_formats.py (the mesh reader).
"""
import sys, os, math, struct
import numpy as np
from PIL import Image
HERE=os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0,HERE); sys.path.insert(0,os.path.join(HERE,'..','blender','rfa_animation_tools'))
import make_camos as m
import rfa_formats as rf

FRAMES=72
VIEW_W,VIEW_H=256,128
BACKDROP=np.array([16,17,21],np.float32)
# Each weapon camos are bought for (the loader's kCamoWeapons, in its order): its key, its item's container in
# items.vpp_pc and its third-person model there.
WEAPONS=[('magnet_gun','magnet_gun','player_magnet_gun.ccmesh_pc'),('assault_rifle','phased_plasma_rifle','ppr.ccmesh_pc'),
 ('shotgun','shotgun','rf_shotgun.ccmesh_pc'),('pistol','standard_bullet_pistol','bullet_pistol.ccmesh_pc'),
 ('enforcer','enforcer','rfenforcer.csmesh_pc'),('smg','phased_plasma_machine_pistol','ppmp.csmesh_pc'),
 ('nano_rifle','nano_rifle','nano_rifle.csmesh_pc'),('rail_driver','rail_driver','rail_driver.ccmesh_pc'),
 ('plasma_beam','phased_plasma_beam','plasma_beam.ccmesh_pc'),('plasma_thrower','plasma_thrower','plasma_thrower.ccmesh_pc'),
 ('charge_cannon','phased_plasma_cannon','ppcr.ccmesh_pc'),('rocket_launcher','rpg_launcher','rocket_launcher.csmesh_pc'),
 ('remote_charges','charge_placer','charge_launcher.ccmesh_pc'),('arc_welder','chain_lightning_gun','clg.csmesh_pc'),
 ('gravitic_imploder','gravitic_imploder','gravitic_imploder.csmesh_pc'),('marauder_shotgun','mar_shotgun','mar_shotgun.ccmesh_pc'),
 ('grenade_launcher','grenade_launcher','mar_gl.ccmesh_pc'),('nano_launcher','nano_grenade_launcher','nano_gl.ccmesh_pc'),
 ('sledgehammer','sledgehammer','powered_war_maul.ccmesh_pc'),('mr_toots','unicorn_gun','pony.ccmesh_pc')]

def load_model(p, item, mesh_name, maps):
    """A weapon's model: its vertices, triangles, and for each triangle its colour map's name (the game's *_di.tga its
    material uses, lower case; None: not drawn)."""
    ents={e[0]:e for e in p['ents']}
    q=m.read_pack(bytes(p['get'](ents[item+'.str2_pc']))); qe={e[0]:e for e in q['ents']}
    data_name=mesh_name[:-9]+'g'+mesh_name[-8:]
    mesh=rf.CharacterMesh.read(bytes(q['get'](qe[mesh_name])),bytes(q['get'](qe[data_name])))
    colour=[]
    for mt in mesh.materials:
        di=[t[1].lower() for t in mt.textures if t[1].lower().endswith('_di.tga') and t[1].lower() in maps]
        colour.append(di[0] if di else None)
    T=np.array([t[:3] for t in mesh.triangles]); M=[t[3] for t in mesh.triangles]
    TM=[colour[k] if k < len(colour) else None for k in M]
    names=sorted({t for t in TM if t})
    TI=[names.index(t) if t else -1 for t in TM]
    return dict(P=np.array(mesh.positions),N=np.array(mesh.normals),UV=np.array(mesh.uvs),T=T,TI=TI,maps=names)

def gbuffer(model, ang, W=VIEW_W, H=VIEW_H, ss=2):
    """What each pixel shows of the model turned ang about its up axis, its long axis across at 0 (rendered once a
    frame for all the camos): its colour map (an index of model['maps'], -1 the backdrop), u, v and light."""
    P,N,UV,T,TI=model['P'],model['N'],model['UV'],model['T'],model['TI']
    W2,H2=W*ss,H*ss; c=(P.min(0)+P.max(0))/2
    ext=P.max(0)-P.min(0)
    B=np.eye(3)
    if ext[1]>max(ext[0],ext[2]):    # (standing up, a hammer: laid down along z)
        B=np.array([[1,0,0],[0,0,-1],[0,1,0]])
    elif ext[0]>ext[2]:              # (lying along x: turned along z)
        B=np.array([[0,0,-1],[0,1,0],[1,0,0]])
    base=(P-c)@B.T; nb=N@B.T
    ca,sa=math.cos(ang),math.sin(ang); tilt=0.18; ct,st=math.cos(tilt),math.sin(tilt)
    RR=np.array([[1,0,0],[0,ct,-st],[0,st,ct]])@np.array([[ca,0,sa],[0,1,0],[-sa,0,ca]])
    q=base@RR.T; n=nb@RR.T
    across=np.sqrt(base[:,0]**2+base[:,2]**2).max(); up=np.abs(base[:,1]).max()+across*math.sin(tilt)
    scale=min(W2*0.94/(2*across),H2*0.9/(2*up))
    sx=W2/2+q[:,2]*scale; sy=H2/2-q[:,1]*scale; z=q[:,0]
    zb=np.full((H2,W2),-1e9,np.float32); tid=np.full((H2,W2),-1,np.int16)
    U=np.zeros((H2,W2),np.float32); V=np.zeros((H2,W2),np.float32); light=np.zeros((H2,W2),np.float32); spec=np.zeros((H2,W2),np.float32)
    L=np.array([0.5,0.75,0.45]); L/=np.linalg.norm(L); Hh=L+np.array([1.0,0,0]); Hh/=np.linalg.norm(Hh)
    for (a,b,cc),ti in zip(T,TI):
        if ti<0: continue  # (a material with no colour map of the gun's: glowing bits' stand-ins)
        x0,y0,x1,y1,x2,y2=sx[a],sy[a],sx[b],sy[b],sx[cc],sy[cc]
        den=(y1-y2)*(x0-x2)+(x2-x1)*(y0-y2)
        if abs(den)<1e-9: continue
        xmin,xmax=int(max(0,math.floor(min(x0,x1,x2)))),int(min(W2-1,math.ceil(max(x0,x1,x2))))
        ymin,ymax=int(max(0,math.floor(min(y0,y1,y2)))),int(min(H2-1,math.ceil(max(y0,y1,y2))))
        if xmax<xmin or ymax<ymin: continue
        yy,xx=np.mgrid[ymin:ymax+1,xmin:xmax+1]+0.5
        w0=((y1-y2)*(xx-x2)+(x2-x1)*(yy-y2))/den; w1=((y2-y0)*(xx-x2)+(x0-x2)*(yy-y2))/den; w2=1-w0-w1
        ins=(w0>=0)&(w1>=0)&(w2>=0)
        if not ins.any(): continue
        zz=w0*z[a]+w1*z[b]+w2*z[cc]
        win=(slice(ymin,ymax+1),slice(xmin,xmax+1)); ok=ins&(zz>zb[win])
        if not ok.any(): continue
        nn=w0[...,None]*n[a]+w1[...,None]*n[b]+w2[...,None]*n[cc]; nn/=np.linalg.norm(nn,axis=-1,keepdims=True)+1e-6
        nn=np.where(nn[...,0:1]<0,-nn,nn)  # (two-sided: towards the camera, on +x)
        zb[win][ok]=zz[ok]; tid[win][ok]=ti
        U[win][ok]=((w0*UV[a,0]+w1*UV[b,0]+w2*UV[cc,0])%1.0)[ok]; V[win][ok]=((w0*UV[a,1]+w1*UV[b,1]+w2*UV[cc,1])%1.0)[ok]
        light[win][ok]=(0.55+0.95*np.clip(nn@L,0,1))[ok]; spec[win][ok]=(np.clip(nn@Hh,0,1)**28)[ok]
    return dict(tid=tid,U=U,V=V,light=light,spec=spec,W=W,H=H)

def compose(gb, texes):
    """a gbuffer's picture with colour maps texes (by model['maps'] index)."""
    tid=gb['tid']; img=np.zeros(tid.shape+(3,),np.float32); img[:]=BACKDROP
    for i,tex in enumerate(texes):
        k=tid==i
        if not k.any(): continue
        th,tw=tex.shape[:2]
        col=tex[(gb['V'][k]*th).astype(int)%th,(gb['U'][k]*tw).astype(int)%tw]
        img[k]=np.clip(col*gb['light'][k][:,None]+255*0.3*gb['spec'][k][:,None],0,255)
    return np.asarray(Image.fromarray(img.astype(np.uint8)).resize((gb['W'],gb['H']),Image.LANCZOS),np.float32)

def write_pegs(out, name, pictures, template):
    r"""<out>\<name>.cpeg_pc / .gpeg_pc of pictures [(bitmap name, rgb W x H)], DXT1, one mip level each."""
    gpu=bytearray(); entries=bytearray(); text=bytearray()
    for bname,img in pictures:
        h,w=img.shape[:2]; data=m.encode_dxt1(img)
        while len(gpu)%16: gpu+=b'\0'
        e=bytearray(template); struct.pack_into('<IHH',e,0,len(gpu),w,h); struct.pack_into('<I',e,0x14,0)
        e[27]=1; struct.pack_into('<I',e,28,len(data))
        entries+=e; gpu+=data; text+=bname.encode()+b'\0'
    n=len(pictures); cpu=bytearray(0x18)+entries+text
    cpu[0:4]=b'GEKV'; struct.pack_into('<HH',cpu,4,10,0)
    struct.pack_into('<II',cpu,8,len(cpu),len(gpu)); struct.pack_into('<HHHH',cpu,0x10,n,0,n,16)
    open(os.path.join(out,name+'.cpeg_pc'),'wb').write(cpu); open(os.path.join(out,name+'.gpeg_pc'),'wb').write(gpu)
    return len(gpu)

def main(items, out, weapons=None, camos=None, maps=None):
    p=m.read_pack(open(items,'rb').read())
    m._source_dir=os.path.dirname(os.path.abspath(items))
    maps=maps or m.colour_maps(p)
    for key,item,mesh_name in WEAPONS:
        if weapons and key not in weapons: continue
        model=load_model(p,item,mesh_name,maps)
        origs=[m.decode_dxt1(maps[n][1][maps[n][0]['off']:],maps[n][0]['w'],maps[n][0]['h']) for n in model['maps']]
        frames=[gbuffer(model,2*math.pi*i/FRAMES) for i in range(FRAMES)]
        pictures=[]
        for camo in ['none']+m.ORDER:  # (none: the gun as the game paints it; then the loader's kCamos order)
            if camo in m.ANIMATED:  # (an animated camo's frames in turn as the gun turns)
                paint,count=m.ANIMATED[camo]; how=m.apply_glow if camo in m.GLOWING else m.apply
                looks=[[how(o,paint(o.shape[1],o.shape[0],f,count)) for o in origs] for f in range(count)]
            else:
                looks=[[o if camo=='none' else m.apply(o,m.CAMOS[camo](o.shape[1],o.shape[0])) for o in origs]]
            for i,gb in enumerate(frames):
                pictures.append((f'rfac_view_{i}.tga',compose(gb,looks[i%len(looks)])))
        size=write_pegs(out,'views_'+key,pictures,maps[model['maps'][0]][0]['entry'])
        print(key,len(pictures),'pictures',size,'bytes',flush=True)

if __name__=='__main__':
    main(sys.argv[1],sys.argv[2],sys.argv[3:] or None)
