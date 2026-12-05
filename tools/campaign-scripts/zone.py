import struct
def crc_table():
    t=[]
    for n in range(256):
        c=n
        for _ in range(8): c=(0xEDB88320^(c>>1)) if c&1 else c>>1
        t.append(c)
    return t
T=crc_table()
def phash(s):
    h=0
    for ch in s.lower().encode('latin1'): h=T[(h^ch)&0xff]^(h>>8)
    return h
def chash(s):
    h=0
    for ch in s.lower().encode('latin1'): h=(((h<<6)|(h>>26))&0xffffffff)^ch
    return h
class Obj:
    def __init__(s,b):
        s.b=b; s.cls,s.handle=struct.unpack_from('<II',b,0)
        s.flags,=struct.unpack_from('<H',b,32)
        s.parent,s.sibling,s.child,s.number=struct.unpack_from('<IIII',b,36)
        n,=struct.unpack_from('<H',b,52); p=56; s.props={}
        for _ in range(n):
            t,sz=struct.unpack_from('<HH',b,p); nm,=struct.unpack_from('<I',b,p+4)
            s.props[nm]=(t,b[p+8:p+8+sz]); p=(p+8+sz+3)&~3
    def prop(s,name): return s.props.get(phash(name))
    def text(s,name):
        v=s.prop(name); return v[1].split(b'\0')[0].decode('latin1') if v else None
def read_zone(d):
    assert d[:4]==b'ZONE'
    n,=struct.unpack_from('<I',d,8); osz,=struct.unpack_from('<I',d,0x10); esz,=struct.unpack_from('<I',d,0x18)
    tsz=len(d)-0x28-osz-esz; at=0x28+tsz; objs=[]
    for i in range(n):
        sz,=struct.unpack_from('<H',d,at+34); objs.append(Obj(d[at:at+sz])); at+=sz
    return objs
