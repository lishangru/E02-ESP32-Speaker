import cadquery as cq
def bb(s):
 b=s.BoundingBox()
 return ' '.join(f'{t:.2f}' for t in (b.xmin,b.ymin,b.zmin,b.xmax,b.ymax,b.zmax))
def circles(s):
 a=set()
 for e in s.Edges():
  if e.geomType()=='CIRCLE' and e.radius()>.58:
   a.add(tuple(round(t,2) for t in (*e.arcCenter().toTuple(),e.radius())))
 return sorted(a)
if __name__=='__main__':
 a=cq.Shape.importBrep('screen.brep')
 for i,s in enumerate(a.Solids()[:3]):
  print(i,circles(s)[:25])
