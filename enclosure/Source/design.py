# coding:utf-8
"""SUI 216 • millimetres. X right, Y rear, Z up. CadQuery 2.8."""
import cadquery as cq, math,json,time
from pathlib import Path
import trimesh as tm
out=Path('SUI216V2');out.mkdir(exist_ok=True)
stl=out/'STL';stl.mkdir(exist_ok=True)
S=cq.Solid
X,Y,Z=(1,0,0),(0,1,0),(0,0,1)
def box(x,y,z,w,d,h):return S.makeBox(w,d,h,(x-w/2,y-d/2,z-h/2))
def rod(x,y,z,r,l,axis=Z):return S.makeCylinder(r,l,(x,y,z),axis)
def rnd(s,selector,r):
 return cq.Workplane(obj=s).edges(selector).fillet(r).val()
def pad(x,y,z,w,d,h,r,axis='Z'):return rnd(box(x,y,z,w,d,h),'|'+axis,r)
def back(s,r):return rnd(s,'|Z and >Y',r)
def drill(s,cutters):return s.cut(*cutters).clean()
def join(s,*args):return s.fuse(*args).clean()
def wedge(x,y,z,w,d,h):
 return cq.Workplane('YZ',origin=(x-w/2,y,z)).polyline([(0,h),(d,0),(d,h)]).close().extrude(w).val()
def chamfer(s,sel,r):return cq.Workplane(obj=s).faces(sel).edges().chamfer(r).val()
parts={};stats={};colors={}
navy='#283641';pale='#e8e1d1';dark='#16242e';gold='#eaa355';light='#fff1c1';grey='#70818a'
def add(name,s,color,rot=0,save=True):
 s=s.clean()
 assert s.isValid() and len(s.Solids())==1,(name,s.isValid(),len(s.Solids()))
 parts[name]=s;colors[name]=color
 if save:
  p=s.rotate((0,0,0),X,rot) if rot else s;b=p.BoundingBox()
  p=p.translate((-b.center.x,-b.center.y,-b.zmin))
  f=stl/(name+'.stl');p.exportStl(str(f),tolerance=.035,angularTolerance=.12,relative=False)
  t=tm.load_mesh(f)
  stats[name]=[t.extents.round(3).tolist(),round(t.volume/1000,2),bool(t.is_volume),int(t.body_count)]
  print(name,stats[name],flush=True)
  assert t.is_volume and t.body_count==1,name
 s.exportBrep(name+'.brep')
# Main PCB transform from EasyEDA
BX,BY,BZ=-105.45,73.35,27.0
pcbholes=[(5.334,-26.289),(14.224,19.736),(98.095,19.736)]
lidholes=[(-101,20),(101,20),(-99,93),(99,93)]
faceholes=[(x,z) for x in (-101,101) for z in (26,69)]
sx,sz=-53,53
ax,az=53,53
cx,cy=37,54
# floor / open-front shell
base=back(box(0,53,44,216,94,88),6.5).cut(back(box(0,50.7,50,211,93.6,94),4))
# top fasteners separate from horizontal bezel screws
for x in [-101,101]:
 base=join(base,box(x,15.75,44,14,19.5,88))
for x in [-99,99]:
 base=join(base,box(x,92.8,75,13.5,10.4,26),wedge(x,87.6,51.6,13.5,10.4,10.4))
# pillar heights allow a real 18650 below the board
for u,v in pcbholes:
 x,y=BX+u,BY+v
 base=join(base,rod(x,y,2,3.05,25),S.makeCone(4.95,3.05,7,(x,y,3)))
# paired tie-down tabs. holes face the wire path
for x,y in [(-83,26),(-27,26),(9,39),(79,42),(91,77)]:
 tab=pad(x,y,6,4,12,8,1.2)
 base=join(base,tab.cut(pad(x,y,6.4,6,6.2,2.7,1,'X')))
cuts=[rod(BX+u,BY+v,15.5,1.28,13) for u,v in pcbholes]
cuts+=[rod(x,y,75,1.28,15) for x,y in lidholes]
cuts+=[rod(x,4,z,1.28,16,Y) for x,z in faceholes]
# USB C, CN2, SMA
cuts += [pad(-106.5,BY+.58,BZ+2.79,9,16,9.2,3,'X'),pad(-106.5,BY+18.68,BZ+6.3,10,11,10.8,2,'X'),rod(BX+88.646,95,BZ+8.99,7.2,8,Y)]
# rounded vertical rear vents
for i in range(11):
 cuts.append(pad(29+5.7*i,99,59,2.6,8,23-abs(i-5)*1.8,1.25,'Y'))
# access aperture for wire antenna
cuts.append(rod(9,95,26,2.35,8,Y))
base=drill(base,cuts)
add('01_Tray',base,navy)
# cover printed upside down. Qi with 1.8mm skin, separate adjacent board pocket
lid=back(box(0,53,90,216,94,4),6.5)
lid=chamfer(lid,'>Z',.6)
for x,y in lidholes:
 lid=lid.cut(rod(x,y,86,1.75,8),rod(x,y,90.6,3.3,3))
lid=lid.cut(rod(cx,cy,85,22.6,5.2),pad(76,cy,87,22.4,29.5,6,1.2),box(61,cy,87,13,10,6))
# outer locator ring
lid=lid.cut(rod(cx,cy,91.6,23.8,2).cut(rod(cx,cy,91.5,22.95,3)))
# insulating locating fences around power board and cable exit
for y in [cy-15.6,cy+15.6]:
 lid=join(lid,box(76,y,86.6,25,1.8,3.2))
for y in [cy-11,cy+11]:
 lid=join(lid,box(88.2,y,86.6,2,7,3.2))
add('02_Qi_lid',lid,pale,180)
# Front panel, print groove and counterbores up
face=chamfer(box(0,3,46,216,6,92),'<Y',1.0)
cuts=[pad(sx,3,sz,46.95,10,46.95,6.1,'Y')]
for x,z in faceholes:
 cuts.extend([rod(x,-1,z,1.8,9,Y),rod(x,-1,z,3.25,2.6,Y)])
# speaker basket and decorative grille
spk=[(ax+u,az+v) for u in [-20,20] for v in [-20,20]]
for x,z in spk:
 cuts.extend([rod(x,-1,z,1.85,9,Y),rod(x,-1,z,3.15,2.4,Y)])
for i in range(-5,6):
 h=2*math.sqrt(23.6**2-(i*4.2)**2)
 cuts.append(pad(ax+i*4.2,3,az,2.65,9,h,1.3,'Y'))
# small circular trim sits inside the screw pattern
cuts.append(rod(ax,-1,az,24.8,1.7,Y).cut(rod(ax,-2,az,24.1,3.9,Y)))
# lamp strip, seats for optional press-in diffuser, wire holes
for x in [-92,92]:cuts.append(pad(x,3,11.6,9,10,7,2,'Y'))
cuts+=[pad(0,1.6,11.6,203,5.2,11.4,1.4,'Y'),pad(0,.1,11.6,205,2.6,14.6,2.9,'Y')]
fasten=[(sx+u,sz+v) for u in [-29,29] for v in [-18.5,18.5]]
cuts.extend(rod(x,-1,z,1.55,8,Y) for x,z in fasten)
face=drill(face,cuts)
add('03_Fascia',face,pale,-90)
lens=pad(0,.65,11.6,204.4,1.2,14,2.6,'Y')
add('04_Diffuser',lens,light,-90)
gasket=pad(ax,7.8,az,54,3.6,54,5,'Y')
gasket=drill(gasket,[rod(ax,5,az,24.5,7,Y)]+[rod(x,5,z,1.85,7,Y) for x,z in spk])
add('05_Speaker_spacer',gasket,dark,90)
# removable flush-glass bezel; nominal VA 38.99 mm
mask=pad(sx,-1.1,sz,67,2.2,58,7,'Y')
mask=chamfer(mask,'<Y',.65)
mask=drill(mask,[pad(sx,-1,sz,44.2,5,44.2,5.05,'Y')]+[rod(x,-3,z,1.55,5,Y) for x,z in fasten])
add('06_Bezel',mask,dark,90)
# Four individual PCB clamps. The factory through bores remain accessible.
for i,(x,z) in enumerate(fasten):
 side=1 if x>sx else -1
 tip=sx+side*17
 clip=pad((x+tip)/2,13.2,z,18.4,2.4,6.6,3.15,'Y')
 clip=drill(clip,[rod(x,5,z,1.55,12,Y),rod(tip,5,z,1.25,12,Y)])
 add('07_Clip_'+str(i+1),clip,grey,-90,i==0)
# STEP (assembled coordinates), and interference check on printed parts
asm=cq.Assembly(name='SUI216')
def rgb(hexv):return cq.Color(*[int(hexv[i:i+2],16)/255 for i in (1,3,5)])
for k,s in parts.items():asm.add(s,name=k,color=rgb(colors[k]))
asm.export(str(out/'SUI216_Assembly.step'))
def hit(a,b):
 u=a.BoundingBox();v=b.BoundingBox()
 return all(min(getattr(u,k+'max'),getattr(v,k+'max'))-max(getattr(u,k+'min'),getattr(v,k+'min'))>1e-5 for k in 'xyz')
for i,(k,a) in enumerate(parts.items()):
 for m,b in list(parts.items())[i+1:]:
  if hit(a,b):
   vol=a.intersect(b).Volume()
   if vol>0.001:print('CLASH',k,m,vol)
Path('stats.json').write_text(json.dumps(stats,indent=2))
print('done')

