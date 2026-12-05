import struct, zlib
def U32(b,o): return struct.unpack_from('<I',b,o)[0]
def align(x,a): return (x+a-1)//a*a
def cstr(b,o):
    e=b.index(b'\0',o); return b[o:e].decode('latin1')
def inflate(data, size):
    d=zlib.decompressobj(); out=d.decompress(data); return out[:size]
class Packfile:
    def __init__(self, data):
        self.d=data; h=data[:0x800]
        assert U32(h,0)==0x51890ACE, 'not a packfile'
        ver=U32(h,4); es=28 if ver==3 else 24; sa=16 if ver==3 else 12
        self.flags=U32(h,0x14C); n=U32(h,0x154); ds=U32(h,0x15C); ns=U32(h,0x160)
        self.dsize=U32(h,0x164); self.csize=U32(h,0x168)
        nstart=0x800+align(ds,0x800); self.dstart=nstart+align(ns,0x800)
        dirb=data[0x800:0x800+ds]; names=data[nstart:nstart+ns]
        comp=self.flags&1; cond=self.flags&2
        self.entries=[]; stored=self.dstart
        for i in range(n):
            a=i*es; name=cstr(names,U32(dirb,a)); off=U32(dirb,a+8); size=U32(dirb,a+sa); cs=U32(dirb,a+sa+4)
            if comp and not cond:
                self.entries.append((name,off,size,cs,stored)); stored+=align(cs,0x800)
            else: self.entries.append((name,off,size,cs,self.dstart+off))
        self.cond=None
    def read(self, name):
        for (n,off,size,cs,st) in self.entries:
            if n.lower()==name.lower(): return self.read_entry((n,off,size,cs,st))
        raise KeyError(name)
    def read_entry(self, e):
        n,off,size,cs,st=e
        if not self.flags&1: return self.d[st:st+size]
        if not self.flags&2: return inflate(self.d[st:st+cs], size)
        if self.cond is None: self.cond=inflate(self.d[self.dstart:self.dstart+self.csize], self.dsize)
        return self.cond[off:off+size]
    def names(self): return [e[0] for e in self.entries]
