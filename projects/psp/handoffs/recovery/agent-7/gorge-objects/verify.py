from pathlib import Path
from collections import Counter
from hashlib import sha256
import runpy, struct, sys
import numpy as np

w,r,q=map(Path,sys.argv[1:])
cooker=runpy.run_path(str(w/'projects/psp/native-course/pack-course-actors.py'))
course=cooker['COURSE']
assets=q/'gorge-objects'
raw=course['EXTRACT'](r/'Assets/DATA/files/Race/Course/kinoko_course.szs')
cooked=course['EXTRACT'](q/'gorge-actors-wrapper/Race/Course/kinoko_course.szs')
for name in ('course.kmp','kinoko_r.kcl','kinoko_g.kcl','kinoko_d_r.kcl','kinoko_d_g.kcl','kinoko.brres','kinokoT1.brres','kuribo.brres'):
 assert raw[name]==cooked[name]
data=(assets/'kinoko-actors.psp').read_bytes()
magic,size,nmodels,ntex,ndraw,nclip=cooker['HEADER'].unpack_from(data)
assert (magic,size,nmodels,nclip)==(b'WCGORG01',len(data),8,3)
draw_at=28+24*nmodels+12*ntex
clip_at=draw_at+20*ndraw
dtype=np.dtype([('uv','<f4',2),('color','u1',4),('point','<f4',3),('bones','<u4'),('weights','<f4',2)])
for index,(stem,model_name,animation_names) in enumerate(cooker['GORGE_MODELS']):
 brres=course['Brres'](str(assets/(stem+'.brres')))
 mdl=next(m for m in brres.models if m.name==model_name)
 first,batches,first_clip,clips,bones,radius=cooker['MODEL'].unpack_from(data,28+24*index)
 assert batches==1 and clips==len(animation_names) and bones==len(mdl.bones)
 vpos,ipos,vcount,icount,_=cooker['BATCH'].unpack_from(data,draw_at+20*first)
 verts=np.frombuffer(data,dtype=dtype,count=vcount,offset=vpos)
 vertices=verts[np.frombuffer(data,dtype='<u2',count=icount,offset=ipos)]
 source=[]
 for obj in mdl.objects:
  geom=obj.get_decoded()
  group=geom.influences.influences
  rigid=next(iter(group.values())) if len(group)==1 else None
  for i in geom.vertices.face_indices.flat:
   local=geom.vertices.points[i]*.01
   raw_weights=list((rigid or group[i]).bone_weights.values())
   ids=[mdl.bones.index(k.bone) for k in raw_weights]
   if len(ids)==1: ids.append(0)
   weight=[k.weight for k in raw_weights]
   if len(weight)==1: weight.append(0)
   source.append((local,ids[0]|ids[1]<<8,weight))
 np.testing.assert_array_equal(vertices['point'],np.array([it[0] for it in source],dtype=np.float32))
 np.testing.assert_array_equal(vertices['bones'],[it[1] for it in source])
 np.testing.assert_array_equal(vertices['weights'],np.array([it[2] for it in source],dtype=np.float32))
 for a, name in enumerate(animation_names):
  offset,count,loop=cooker['CLIP'].unpack_from(data,clip_at+12*(first_clip+a))
  clip=next(c for c in brres.chr0 if c.name==name)
  assert (count,loop)==(clip.framecount,int(clip.loop))
  matrices=np.frombuffer(data,dtype='<f4',count=count*bones*12,offset=offset).reshape(count,bones,3,4)
  for frame in range(count):
   pose=course['driver_pose'](clip,mdl,bytes(raw[stem+'.brres']),frame)
   source_pose=np.array([pose[b.name][:3] for b in mdl.bones],dtype='<f4');source_pose[:,:,3]*=.01
   np.testing.assert_array_equal(matrices[frame],source_pose)
 print(model_name,icount//3,'original triangles',vcount,'vertices',len(animation_names),'clips')
print('PSP asset',len(data),'bytes',sha256(data).hexdigest(),'; all original KMP and mushroom KCL match')
