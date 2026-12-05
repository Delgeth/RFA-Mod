import struct
class R:
    def __init__(s,b): s.b=b; s.p=0
    def u8(s): v=s.b[s.p]; s.p+=1; return v
    def u16(s): v,=struct.unpack_from('<H',s.b,s.p); s.p+=2; return v
    def u32(s): v,=struct.unpack_from('<I',s.b,s.p); s.p+=4; return v
    def i32(s): v,=struct.unpack_from('<i',s.b,s.p); s.p+=4; return v
    def f32(s): v,=struct.unpack_from('<f',s.b,s.p); s.p+=4; return v
    def fixed(s,n): v=s.b[s.p:s.p+n]; s.p+=n; return v.split(b'\0')[0].decode('latin1')
    def cstr(s): e=s.b.index(b'\0',s.p); v=s.b[s.p:e].decode('latin1'); s.p=e+1; return v
    def text(s): n=s.i32(); v=s.b[s.p:s.p+n]; s.p+=n; return v.decode('latin1')
def var(r):
    nl=r.u16(); name=r.b[r.p:r.p+nl].decode('latin1') if nl else ''; r.p+=nl
    t=r.u32()
    if t==0:
        pl,ow=r.u8(),r.u8(); sub=r.u32()
        if sub==0: v=r.i32()
        elif sub==1: v=r.f32()
        else: v=('h',hex(r.u32()),r.i32())
        return (name,'num',v)
    if t==1:
        pl,ow,fl=r.u8(),r.u8(),r.u8(); sub=r.u32()
        if sub in (0,5): v=(r.f32(),r.f32(),r.f32())
        elif sub in (1,2): v=('pos',hex(r.u32()),r.i32())
        else: v=None
        return (name,'vec',v)
    if t==2: return (name,'str',r.fixed(32))
    if t==3:
        pl,ow=r.u8(),r.u8(); h=r.u32(); n=r.i32()
        return (name,'obj','player' if pl else 'owner' if ow else hex(h))
    if t==4: return (name,'bool',bool(r.u8()))
    if t==5:
        i=r.i32()
        if i==-1: return (name,'ref',('array',hex(r.u32())))
        if i==-2: return (name,'ref',('?',r.u32()))
        return (name,'ref',i)
    raise ValueError(f'var type {t} at {r.p}')
def call(r):
    n=r.cstr(); a=r.u32(); b=r.u32(); k=r.i32(); return (n,[var(r) for _ in range(k)],a)
def cond(r):
    k=r.u32()
    if k in (0,1):
        n=r.cstr(); c=r.i32(); return ('not ' if k else '')+n, [var(r) for _ in range(c)]
    return (('and','or','xor')[k-2], cond(r), cond(r))
def obj(r, out):
    t=r.u32(); r.u32(); r.p+=16
    if t==0:
        name=r.fixed(32); r.i32(); ns=r.i32(); states=[]
        for _ in range(ns):
            r.i32(); r.i32(); sn=r.fixed(16); r.u8()
            enter=[call(r) for _ in range(r.i32())]; tick=[call(r) for _ in range(r.i32())]; ex=[call(r) for _ in range(r.i32())]
            r.text(); subs=[obj(r,out) for _ in range(r.i32())]
            states.append((sn,enter,tick,ex))
        edges=[]
        for _ in range(ns):
            for _ in range(r.i32()):
                fr=r.fixed(16); to=r.fixed(16); r.u32(); r.u32(); r.f32(); r.f32(); r.u8(); r.u8(); r.text(); edges.append((fr,to,cond(r)))
        out.append(('sm',name,states,edges)); return out[-1]
    if t==1:
        name=r.fixed(32); r.i32(); r.i32(); r.p+=4
        for _ in range(r.u32()):
            r.fixed(32); r.text(); r.u32(); cond(r)
        evs=[]
        for _ in range(r.u32()):
            r.i32(); r.i32(); r.text(); r.fixed(32); evs+= [call(r) for _ in range(r.i32())]
        for _ in range(r.u32()):
            r.i32(); r.i32(); r.text(); r.u32(); r.fixed(32); evs+=[call(r) for _ in range(r.i32())]
            [obj(r,out) for _ in range(r.u32())]
        r.u32()
        out.append(('tl',name,evs)); return out[-1]
    raise ValueError(f'object type {t}')
def read(b):
    r=R(b); ver=r.u32(); owner=r.u32(); out=[]
    for _ in range(r.u32()): obj(r,out)
    vars_=[var(r) for _ in range(r.u32())]
    return owner,out,vars_
def calls(parsed):
    owner,objs,_=parsed
    for o in objs:
        if o[0]=='sm':
            for sn,en,ti,ex in o[2]:
                for c in en+ti+ex: yield c
            for fr,to,c in o[3]:
                yield from conds(c)
        else:
            for c in o[2]: yield c
def conds(c):
    if isinstance(c[0],str) and c[0] in ('and','or','xor'):
        yield from conds(c[1]); yield from conds(c[2])
    else: yield (c[0].replace('not ',''),c[1],None)
