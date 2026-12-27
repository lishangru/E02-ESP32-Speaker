"""Offline wire-format examples only. No hardware access."""
import json, struct, zlib, random
from pathlib import Path
def enc(b):
    out=bytearray([0]); pos=0
    for v in b:
        if v:
            out.append(v)
            if len(out)-pos<255: continue
        out[pos]=len(out)-pos
        pos=len(out);out.append(0)
    out[pos]=len(out)-pos
    return bytes(out)
def dec(b):
    out=bytearray();i=0
    while i<len(b):
        n=b[i]
        if not n or i+n>len(b): raise ValueError
        out.extend(b[i+1:i+n]);i+=n
        if n!=255 and i<len(b):out.append(0)
    return bytes(out)
def pack(t,s,q,o):
    b=json.dumps(o,ensure_ascii=False,separators=(',',':'),allow_nan=False).encode()
    assert 2<=len(b)<=768 and q
    raw=struct.pack('<2sBBIIH',b'SP',1,t,s,q,len(b))+b
    return bytes(1)+enc(raw+struct.pack('<I',zlib.crc32(raw)))+bytes(1)
def unique(pairs):
    d=dict(pairs)
    if len(d)!=len(pairs):raise ValueError
    return d
def invalid(x):raise ValueError
def unpack(b):
    if len(b)>790:raise ValueError
    r=dec(b)
    if len(r)<20 or zlib.crc32(r[:-4])!=int.from_bytes(r[-4:],'little'):raise ValueError
    m,v,t,s,q,l=struct.unpack('<2sBBIIH',r[:14])
    if m!=b'SP' or v!=1 or not 1<=t<=11 or not q or not 2<=l<=768 or l+18!=len(r):raise ValueError
    o=json.loads(r[14:-4].decode(),object_pairs_hook=unique,parse_constant=invalid)
    if not isinstance(o,dict):raise ValueError
    return t,s,q,o
def frames(chunks):
    buf=bytearray();drop=False
    for chunk in chunks:
        if chunk is None:drop=True;buf.clear();continue
        for x in chunk:
            if x==0:
                if buf and not drop:
                    try:yield unpack(buf)
                    except ValueError:pass
                buf.clear();drop=False
            elif len(buf)>=790:drop=True
            elif not drop:buf.append(x)
sid=0x12345678
boot='0000000000000001';nonce='0000000000000002';target='f0161daaa489'
rid=boot+'-00000001'
rows=[
(1,0,1,dict(screen='44bd8d77c7bc',boot=boot,nonce=nonce,want=target)),
(2,sid,1,dict(ref=1,nonce=nonce,id=target,boot='0000000000000003',caps=['events','rid','snapshot'])),
(5,sid,2,{}),(6,sid,2,dict(rev=1,part=0,total=1,data=dict(source='standby'))),
(3,sid,3,dict(rev=1)),(4,sid,3,dict(ref=3,rev=1)),
(8,sid,4,dict(rid=rid,op='source_bt')),(9,sid,4,dict(ref=4,rid=rid,result=1)),
(7,sid,5,dict(base=1,rev=2,data=dict(source='bt'))),
(10,sid,6,dict(ref=4,rid=rid,result=0,rev=2)),
(7,sid,7,dict(base=2,rev=3,data=dict(track_rev=1,title='标题测试 🎧',artist='测试',meta_pending=False))),
(11,sid,5,dict(rid=rid)),(9,sid,8,dict(ref=5,rid=rid,result=0))]
assert zlib.crc32(b'123456789')==0xcbf43926
r=random.Random(42)
for i in range(787):
    for b in (r.randbytes(i),b'A'*i,bytes(i)):
        assert dec(enc(b))==b and 0 not in enc(b)
w=[pack(*row) for row in rows]
assert list(frames([b''.join(w)]))==rows
assert list(frames([bytes([x]) for x in b''.join(w)]))==rows
bad=bytearray(w[6]);bad[-3]^=1
assert list(frames([b'ROM boot?!@#',bad,b'A'*900,w[6][:18],None,w[6][18:],w[5]]))==[rows[5]]
seen={};calls=[]
for t,s,q,o in frames([w[6],w[6],pack(8,sid+1,8,dict(op='next',rid=rid))]):
    if s==sid and t==8 and o['rid'] not in seen:
        calls.append(o['op']);seen[o['rid']]=1
assert calls==['source_bt']
assert len(pack(7,sid,1,dict(x='x'*760)))<=792
Path(__file__).with_name('vectors.json').write_text(json.dumps(
 [dict(type=t,sid=s,seq=q,payload=o,wire_hex=b.hex()) for (t,s,q,o),b in zip(rows,w)],
 ensure_ascii=False,indent=2),encoding='utf8')
print('PASS: 13 frames, 2361 COBS cases, fragmentation, noise, CRC, timeout, length, session and duplicate filter examples')
