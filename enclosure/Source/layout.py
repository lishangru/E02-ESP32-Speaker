from geo import *
from pathlib import Path
import glob,trimesh as tm,json
exec(Path('design.py').read_text('utf-8-sig').split('# floor /')[0])
for p in sorted(glob.glob('0[1-7]*.brep')):
 name=p[:-5];parts[name]=cq.Shape.importBrep(p);colors[name]=[None,navy,pale,pale,light,dark,dark,grey][int(name[:2])]
pr=list(parts)
spk=[(ax+u,az+v) for u in [-20,20] for v in [-20,20]]
fasten=[(sx+u,sz+v) for u in [-29,29] for v in [-18.5,18.5]]
def ref(name,s,c):
 parts[name]=s;colors[name]=c
def bundle(a):return cq.Compound.makeCompound(a)
# Nominal non-printable hardware. Assembly coordinates, visible only in reference STEP.
ref('Frame46',pad(sx,2.95,sz,46,5,46,5.8,'Y'),dark)
ref('Glass',pad(sx,.35,sz,43.3,.8,43.3,4.7,'Y'),'#101d25')
ref('DisplayPCB',pad(sx,6.5,sz,39,1.6,41,3,'Y'),'#216457')
ref('Standoffs',bundle([rod(sx+u,7.3,sz+v,2.1,4.7,Y).cut(rod(sx+u,7,sz+v,1.05,6,Y)) for u in (-17,17) for v in (-18.5,18.5)]),dark)
ref('LED',box(0,3.05,11.6,200,2.3,10),'#eca34e')
ref('Coil',rod(cx,cy,88.6,22,1.5),'#cc723a')
ref('QiDriver',box(76,cy,88.95,21,28,2),'#2b4647')
ref('Basket',drill(pad(ax,10.3,az,52.5,1.4,52.5,5,'Y'),[rod(x,9,z,2.2,4,Y) for x,z in spk]),'#5a656e')
ref('Driver',S.makeCone(24.6,20,10,(ax,11,az),Y).fuse(rod(ax,21,az,20,14.6,Y)),dark)
ref('PCB',drill(box(BX+51.714,BY-3.365,BZ+.793,99.746,53.188,1.586),[rod(BX+x,BY+y,BZ-1,1.6,5) for x,y in pcbholes]),'#146a5d')
ref('BT1',box(BX+47.8,BY-14.21,17,77.1,20.7,20),'#373f45')
ref('USB',box(BX+4.57,BY+.58,BZ+3.2,7.9,9,3.2),'#a2a9a8')
ref('SMA',rod(BX+88.646,BY+13,BZ+8.99,3.18,14.7,Y),gold)
ref('ESP',box(BX+89,BY-20,BZ+3.25,18,25.5,3.1),'#788a8d')
ref('SpeakerBlock',box(BX+96.8,BY+5,BZ+6.8,7.6,10.6,10.4),'#4485b4')
def head(x,y,z,r,h):
 return rod(x,y,z,r,h,Y).cut(box(x,y,z,1.15*r,.68,.53),box(x,y,z,.53,.68,1.15*r))
ref('ScrewHeads',bundle([head(x,.05,z,2.78,1.35) for x,z in spk]+[head(x,.05,z,2.78,1.55) for x,z in faceholes]+[head(x,-3.8,z,2.45,1.6) for x,z in fasten]+[rod(x,y,90.6,2.7,1.25) for x,y in lidholes]),'#51555b')
ref('Fasteners',bundle([rod(x,-2.2,z,1.24,21,Y) for x,z in fasten]+[rod(x,1.4,z,1.5,14,Y) for x,z in spk]+[rod(x,1.6,z,1.5,12,Y) for x,z in faceholes]+[rod(x,y,79,1.5,11.6) for x,y in lidholes]),'#787e80')
def rgb(hexv):return cq.Color(*[int(hexv[i:i+2],16)/255 for i in (1,3,5)])
asm=cq.Assembly(name='SUI216_Reference')
Path('mesh').mkdir(exist_ok=True)
for name,s in parts.items():
 asm.add(s,name=name,color=rgb(colors[name]))
 s.exportStl('mesh/temp.stl',tolerance=.03,angularTolerance=.10,relative=False)
 t=tm.load_mesh('mesh/temp.stl');t.export('mesh/'+name+'.ply')
asm.export(str(out/'Layout_REFERENCE.step'))
Path('palette.json').write_text(json.dumps(colors))
print('layout complete')

