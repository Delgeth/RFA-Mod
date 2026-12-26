r"""RFA-Mod: the map vote's cards' pictures (the Anarchy lobby with MAP VOTING on).

    python make_mapcards.py <game>\build\pc\cache <game>\camos

Reads table.vpp_pc's mp_levels.xtbl (each level's file name and its lobby picture, level_image_name) and the pictures
themselves from interface.vpp_pc (ui_mp_lobby_<name>.str2_pc: a 400 x 176 32-bit picture), and writes
<out>\mapcards.cpeg_pc / .gpeg_pc: each level's picture as "rfac_map_<file name>.tga" (DXT1, one mip level) and the
lobby's random-map picture as "rfac_map_random.tga" (for levels with none here: the loader's rfa_anarchy_map_card).
"""
import sys, os, re
import numpy as np
HERE=os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0,HERE)
import make_camos as m
import render_views as rv

def picture(iface, ents, name):
    key=name+'.str2_pc'
    if key not in ents: return None
    q=m.read_pack(bytes(iface['get'](ents[key]))); qe={x[0]:x for x in q['ents']}
    if name+'.cvbm_pc' not in qe: return None
    cp=bytes(q['get'](qe[name+'.cvbm_pc'])); gp=bytes(q['get'](qe[name+'.gvbm_pc']))
    t=m.peg_entries(cp)[0]
    if t['fmt']!=407: return None
    a=np.frombuffer(gp,np.uint8,count=t['w']*t['h']*4,offset=t['off']).reshape(t['h'],t['w'],4)
    return a[:,:,[2,1,0]].astype(np.float32), t['entry']

def main(cache, out):
    table=m.read_pack(open(os.path.join(cache,'table.vpp_pc'),'rb').read())
    te={x[0]:x for x in table['ents']}
    xt=bytes(table['get'](te['mp_levels.xtbl'])).decode('latin1')
    iface=m.read_pack(open(os.path.join(cache,'interface.vpp_pc'),'rb').read())
    ie={x[0]:x for x in iface['ents']}
    pictures=[]
    for blk in re.findall(r'<mp_level_list>(.*?)</mp_level_list>',xt,re.S):
        f=re.search(r'<Filename>(.*?)</Filename>',blk); im=re.search(r'<level_image_name>(.*?)</level_image_name>',blk)
        if not f or not im: continue
        got=picture(iface,ie,im.group(1).strip())
        if got is None: continue
        img,entry=got
        pictures.append((f'rfac_map_{f.group(1).strip().lower()}.tga',img))
    got=picture(iface,ie,'ui_mp_lobby_map_random')
    if got: pictures.append(('rfac_map_random.tga',got[0]))
    # (the entry each picture's is made from: a DXT1 one of the game's own interface pegs, interface-maps' first)
    maps_cpu=bytes(iface['get'](ie['interface-maps.cpeg_pc']))
    template=next(t['entry'] for t in m.peg_entries(maps_cpu) if t['fmt']==400)
    size=rv.write_pegs(out,'mapcards',pictures,template)
    print(len(pictures),'pictures',size,'bytes:',', '.join(n for n,_ in pictures))

if __name__=='__main__':
    main(sys.argv[1],sys.argv[2])
