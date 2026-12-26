r"""RFA-Mod: the camos' swatches, for the XP card's and the stats card's preview of the next level camo (and any other
place that shows a camo by itself).

    python make_swatches.py <game>\build\pc\cache\items.vpp_pc <game>\camos

Writes <out>\swatches.cpeg_pc / .gpeg_pc: each camo's pattern (make_camos.ORDER: the loader's kCamos order) as a
SIZE x SIZE picture, DXT1, one mip level, named "rfac_swatch_<key>.tga"; an animated camo's frames as
"rfac_swatch_<key>_<frame, two digits>.tga"; a level camo's also with a padlock over it, "..._locked.tga". The loader loads it the first time a swatch is asked for
(rfa_anarchy_camo_swatch).
"""
import sys, os
import numpy as np
HERE=os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0,HERE)
import make_camos as m
import render_views as rv

SIZE=128

def padlock(img):
    """The swatch darkened, with a padlock over its middle (a level camo not yet unlocked)."""
    h,w=img.shape[:2]
    out=img*0.4
    y,x=np.mgrid[0:h,0:w].astype(np.float32)
    cx=w/2; body_top=h*0.48; body_bot=h*0.80; bw=w*0.36
    body=(abs(x-cx)<=bw/2)&(y>=body_top)&(y<=body_bot)
    ring_r=w*0.13; thick=w*0.045; ring_cy=body_top
    d=np.sqrt((x-cx)**2+(y-ring_cy)**2)
    shackle=(abs(d-ring_r)<=thick)&(y<=ring_cy)
    legs=(abs(abs(x-cx)-ring_r)<=thick)&(y>=ring_cy)&(y<=body_top+2)
    hole=(np.sqrt((x-cx)**2+(y-(body_top+(body_bot-body_top)*0.42))**2)<=w*0.035)|((abs(x-cx)<=w*0.015)&(y>=body_top+(body_bot-body_top)*0.42)&(y<=body_top+(body_bot-body_top)*0.72))
    edge=np.zeros((h,w),bool)
    lock=body|shackle|legs
    for dy in (-2,-1,0,1,2):
        for dx in (-2,-1,0,1,2):
            edge|=np.roll(np.roll(lock,dy,0),dx,1)
    out[edge&~lock]=(10,10,12)
    out[lock]=(225,225,230)
    out[body&hole]=(30,30,34)
    return out

def main(items, out):
    p=m.read_pack(open(items,'rb').read())
    m._source_dir=os.path.dirname(os.path.abspath(items))
    maps=m.colour_maps(p)
    template=next(iter(maps.values()))[0]['entry']
    pictures=[]
    for camo in m.ORDER:
        locked=camo in m.LEVEL_CAMOS  # (a level camo: a locked look too, with a padlock, "..._locked.tga")
        if camo in m.ANIMATED:
            paint,count=m.ANIMATED[camo]
            for f in range(count):
                img=np.clip(paint(SIZE,SIZE,f,count),0,255)
                pictures.append((f'rfac_swatch_{camo}_{f:02d}.tga',img))
                if locked: pictures.append((f'rfac_swatch_{camo}_{f:02d}_locked.tga',padlock(img)))
        else:
            img=np.clip(m.CAMOS[camo](SIZE,SIZE),0,255)
            pictures.append((f'rfac_swatch_{camo}.tga',img))
            if locked: pictures.append((f'rfac_swatch_{camo}_locked.tga',padlock(img)))
    size=rv.write_pegs(out,'swatches',pictures,template)
    print(len(pictures),'swatches',size,'bytes')

if __name__=='__main__':
    main(sys.argv[1],sys.argv[2])
