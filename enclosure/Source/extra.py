from pathlib import Path
import cadquery as cq,trimesh as tm, json
exec(Path('design.py').read_text('utf-8-sig').split('# floor /')[0])
check=out/'TEST_FIT';check.mkdir(exist_ok=True)
def test(k,s,rot):
 p=s.rotate((0,0,0),X,rot);b=p.BoundingBox()
 p=p.translate((-b.center.x,-b.center.y,-b.zmin))
 f=check/(k+'.stl');p.exportStl(str(f),tolerance=.03,angularTolerance=.1,relative=False)
 t=tm.load_mesh(f);assert p.isValid() and t.is_volume and t.body_count==1
 print(k,t.extents,t.volume)
# one-to-one slice of the final fascia for easy fit checks
face=cq.Shape.importBrep('03_Fascia.brep')
test('A_Front_fit_70x59',face.intersect(box(-53,3,53,70,10,59)),-90)
cross=pad(0,0,1,42,45,2,4)
cross=cross.cut(pad(0,0,1,25,28,5,3))
test('B_Post_gauge_34x37',drill(cross,[rod(x,y,-1,1.25,4) for x in (-17,17) for y in (-18.5,18.5)]),0)
# optional spacer between clip and factory boss
test('C_Washer_1mm',rod(0,0,0,2.6,1).cut(rod(0,0,-1,1.25,3)),0)
test('D_Pilot_gauge',drill(pad(0,0,5,25,10,10,2),[rod(x,0,1,r,10) for x,r in ((-8,1.25),(0,1.28),(8,1.32))]),0)
clips=[]
for p in sorted(Path('.').glob('07_Clip*.brep')):
 s=cq.Shape.importBrep(str(p)).rotate((0,0,0),X,-90);b=s.BoundingBox()
 clips.append(s.translate((-b.center.x,(len(clips)-1.5)*9-b.center.y,-b.zmin)))
s=cq.Compound.makeCompound(clips)
f=stl/'07_Clips_x4.stl';s.exportStl(str(f),tolerance=.03,angularTolerance=.1,relative=False)
t=tm.load_mesh(f);assert t.is_volume and t.body_count==4
single=stl/'07_Clip_1.stl'
if single.exists():single.replace(check/'07_Clip_1.stl')
for p in sorted(stl.glob('*.stl')):
 t=tm.load_mesh(p)
 print(p,t.is_volume,t.body_count,t.extents.round(2),t.bounds[0][2])
assert len(cq.importers.importStep(str(out/'SUI216_Assembly.step')).val().Solids())==10
print('STEP roundtrip: 10 solids')

