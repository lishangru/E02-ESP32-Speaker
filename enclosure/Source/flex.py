from pathlib import Path
exec(Path('design.py').read_text('utf-8-sig').split('# floor /')[0].replace('SUI216V2','Dock'))
for f in sorted(Path('.').glob('0[13-7]*.brep')):
 parts[f.stem]=cq.Shape.importBrep(str(f));colors[f.stem]=[None,navy,pale,pale,light,dark,dark,grey][int(f.name[:2])]
lid=chamfer(back(box(0,53,90,216,94,4),6.5),'>Z',.6)
for x,y in lidholes:lid=lid.cut(rod(x,y,86,1.75,8),rod(x,y,90.6,3.3,3))
angles=list(range(0,86,5))
for i in [-1,1]:
 x=i*46.5
 ear=join(box(x,20,99,7,28,16),rod(x-3.5,17,107,11,7,X))
 lid=join(lid,ear,pad(i*39,87,96,5,13,10,2))
lid=drill(lid,[rod(-55,17,107,2.78,110,X),pad(0,35,90,16,27,10,6)])
add('02_Dock',lid,pale)
panel=pad(0,47,0,84,118,12,5)
holes=[rod(-46,0,0,2.75,92,X)]
holes += [rod(0,70.35,-8,22.7,12.4),pad(0,36,-2,29.6,22.6,12.8,1.2),box(0,47,-2,12,8,12.8),box(0,21,-3,12,13,11)]
for x in [-30,30]:
 for y in [-6.5,31.1]:holes.append(box(x,y,0,12.5,4.55,20))
 holes.append(pad(x,72,-2,11,50,10,5))

mount=[(x,y) for x in [-22,22] for y in [16,99]]
panel=drill(panel,holes+[rod(x,y,-8,1.28,12) for x,y in mount])
cover=drill(pad(0,57.5,-7,51,94,2,5),[rod(x,y,-10,1.75,7) for x,y in mount]+[pad(0,19,-7,11,7,6,3)])
shelf=join(box(0,-6.5,13,74,7,14),box(0,-1.5,18.5,74,7,3),*[box(x,-6.5,.6,12,4.1,11.2) for x in [-30,30]])
shelf=shelf.cut(box(0,0,20,17,24,20))

def pose(s,a):return s.rotate((0,0,0),X,a).translate((0,17,107))
for k,s,c,r in [('08_Cradle',panel,navy,180),('09_Back',cover,grey,0),('10_Ledge',shelf,gold,0)]:
 add(k,s.rotate((0,0,0),Y,90) if k.startswith('10') else s,c,r);parts[k]=pose(s,65)
def export(n):
 asm=cq.Assembly(name='SUI')
 for k,s in parts.items():asm.add(s,name=k,color=cq.Color(*[int(colors[k][i:i+2],16)/255 for i in (1,3,5)]))
 asm.export(str(out/(n+'.step')))
export('Radio_Dock_65')
def phone(w,h):return pad(0,70.35,9.7,w,h,7.4,9)
wide=phone(146.7,71.5);tall=phone(71.5,146.7)
raised=shelf.translate((0,37.6,0))
for a in angles:
 for q in [wide,tall]:
  assert lid.intersect(pose(q,a)).Volume()<.001
 for q in [panel,cover,shelf,raised]:
  assert lid.intersect(pose(q,a)).Volume()<.001
 print('PASS',a,flush=True)
for sh,ph in [(shelf,tall),(raised,wide)]:
 for q in [panel,cover,ph]:assert sh.intersect(q).Volume()<.001
parts['Axle']=join(rod(-54,17,107,2.5,120,X),rod(-57,17,107,4.5,4,X),rod(53,17,107,5,6,X));colors['Axle']=grey
for i,x in enumerate([-43,42]):
 parts['Pad'+str(i)]=rod(x,17,107,10,1,X).cut(rod(x,17,107,2.8,1,X));colors['Pad'+str(i)]=dark
for a,sh,ph,n in [(65,shelf,tall,'Portrait'),(65,raised,wide,'Landscape'),(0,None,None,'Flat')]:
 for k,s,c in [('Phone',ph,dark),('Qi',rod(0,70.35,2.85,22,1.5),gold),('Driver',box(0,36,3.3,28,21,2),grey),('08_Cradle',panel,navy),('09_Back',cover,grey),('10_Ledge',sh,gold)]:
  if s is None:del parts[k];colors.pop(k);continue
  parts[k]=pose(s,a);colors[k]=c
 export(n)

 for f in Path('mesh').glob('*.ply'):
  if f.stem in ['Glass','Frame46','LED']:colors[f.stem]='#17212a'
 for k,s in parts.items():
  s.exportStl('mesh/tmp.stl',tolerance=.04,relative=False)
  tm.load_mesh('mesh/tmp.stl').export('mesh/'+n+k+'.ply')
 Path(n+'.json').write_text(json.dumps(colors))