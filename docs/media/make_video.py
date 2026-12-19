# optima - open-source geometry optimisation (reduction, remeshing, baking, LODs).
# Copyright (c) 2026 Seede XR & Contributors. Licensed under the MIT license (see LICENSE).
# Renders the frames of docs/media/optimized_assets.mp4: three models, the original next to optima's result with 5%
# of the triangles and a baked normal map, turning, then its wireframe. Every mesh, map and count comes from optima.
#
#   blender -b --factory-startup --python docs/media/make_video.py -- <optima> <work dir> x
#   cd <work dir> && ffmpeg -framerate 24 -i f_%05d.png -c:v libx264 -crf 20 -preset slow -pix_fmt yuv420p \
#       -movflags +faststart optimized_assets.mp4
#
# STILL=1 renders one frame per shot for a quick look.
import bpy, math, os, subprocess, sys, random
OPT, W, OUT = sys.argv[-3:]; STILL = os.environ.get('STILL'); FPS=24; SEC=6
os.makedirs(W, exist_ok=True)
def o(*a): print('RUN', subprocess.check_output([OPT,*map(str,a)],text=True,cwd=W).strip())
def finish(name, steps):
    ob=bpy.context.active_object
    for i,(lv,sc,st,kind) in enumerate(steps):
        ob.modifiers.new('s','SUBSURF').levels=lv; bpy.ops.object.modifier_apply(modifier='s')
        t=bpy.data.textures.new(f'{name}{i}',kind); t.noise_scale=sc
        d=ob.modifiers.new('d','DISPLACE'); d.texture=t; d.strength=st; bpy.ops.object.modifier_apply(modifier='d')
    bpy.ops.object.shade_smooth(); s=2.6/max(ob.dimensions); ob.scale=(s,)*3; bpy.ops.object.transform_apply(scale=True)
    bpy.ops.export_scene.gltf(filepath=f'{W}/{name}.glb',export_format='GLB',use_selection=True); bpy.ops.object.delete()
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.mesh.primitive_monkey_add(size=2); finish('head',[(3,.35,.10,'CLOUDS'),(2,.05,.022,'CLOUDS')])
bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=4); finish('rock',[(1,1.1,.9,'VORONOI'),(2,.16,.07,'CLOUDS')])
bpy.ops.mesh.primitive_torus_add(major_segments=96,minor_segments=40,major_radius=1,minor_radius=.42); bpy.ops.transform.rotate(value=1.2,orient_axis='X'); finish('ring',[(1,.5,.12,'VORONOI'),(2,.09,.05,'STUCCI')])
ASSETS=[('head',.05),('rock',.05),('ring',.05)]
for n,r in ASSETS:
    o('simplify',f'{n}.glb','-o',f'{n}_l.glb','--ratio',r); o('atlas',f'{n}_l.glb','-o',f'{n}_low.glb','--size',2048)
    o('bake',f'{n}.glb',f'{n}_low.glb','--size',2048,'--normal',f'{n}_n.png')
bpy.ops.wm.read_factory_settings(use_empty=True); s=bpy.context.scene; r=s.render
r.engine='BLENDER_EEVEE'; r.resolution_x,r.resolution_y=1280,640; r.fps=FPS; r.use_persistent_data=True; s.view_settings.view_transform='Standard'
s.world=bpy.data.worlds.new('w'); s.world.use_nodes=True; s.world.node_tree.nodes['Background'].inputs[0].default_value=(.035,.038,.045,1)
c=bpy.data.objects.new('c',bpy.data.cameras.new('c')); c.data.type='ORTHO'; c.data.ortho_scale=6.6; c.location=(0,-10,0); c.rotation_euler=(math.pi/2,0,0); s.collection.objects.link(c); s.camera=c
for rot,e in (((.9,0,.7),3.2),((1.2,0,-1.1),1.1),((-.9,0,2.6),1.4)):
    l=bpy.data.objects.new('l',bpy.data.lights.new('l','SUN')); l.data.energy=e; l.rotation_euler=rot; s.collection.objects.link(l)
ink=bpy.data.materials.new('ink'); ink.use_nodes=True; nt=ink.node_tree; nt.nodes.clear(); em=nt.nodes.new('ShaderNodeEmission'); em.inputs[0].default_value=(.8,.82,.86,1); nt.links.new(em.outputs[0],nt.nodes.new('ShaderNodeOutputMaterial').inputs[0])
def text(b,x,y,z):
    cu=bpy.data.curves.new('t','FONT'); cu.body=b; cu.size=z; cu.align_x='CENTER'; cu.materials.append(ink); t=bpy.data.objects.new('t',cu); t.location=(x,-5,y); t.rotation_euler=(math.pi/2,0,0); s.collection.objects.link(t); return t
def mat(normal=None,wire=False):
    m=bpy.data.materials.new('m'); m.use_nodes=True; n,k=m.node_tree.nodes,m.node_tree.links; b=n['Principled BSDF']; b.inputs['Base Color'].default_value=(.5,.52,.56,1); b.inputs['Roughness'].default_value=.5
    if normal:
        i=n.new('ShaderNodeTexImage'); i.image=bpy.data.images.load(normal); i.image.colorspace_settings.name='Non-Color'; q=n.new('ShaderNodeNormalMap'); k.new(i.outputs[0],q.inputs['Color']); k.new(q.outputs[0],b.inputs['Normal'])
    if wire:
        w,x,g=n.new('ShaderNodeWireframe'),n.new('ShaderNodeMixShader'),n.new('ShaderNodeEmission'); w.use_pixel_size=True; w.inputs[0].default_value=.8; g.inputs[0].default_value=(.05,.62,.52,1)
        k.new(w.outputs[0],x.inputs[0]); k.new(b.outputs[0],x.inputs[1]); k.new(g.outputs[0],x.inputs[2]); k.new(x.outputs[0],n['Material Output'].inputs[0])
    return m
def model(f,m,x,smooth=True):
    b=set(bpy.data.objects); bpy.ops.import_scene.gltf(filepath=f'{W}/{f}'); ob=[q for q in bpy.data.objects if q not in b and q.type=='MESH'][0]
    ob.data.materials.clear(); ob.data.materials.append(m); ob.data.polygons.foreach_set('use_smooth',[smooth]*len(ob.data.polygons)); ob.rotation_mode='XYZ'; ob.location=(x,0,.2); return ob
fr=0
for n,_ in ASSETS:
    hi=model(f'{n}.glb',mat(),-1.6); lo=model(f'{n}_low.glb',mat(f'{W}/{n}_n.png'),1.6); wi=model(f'{n}_low.glb',mat(wire=True),1.6,False)
    T=[text(f'{len(hi.data.polygons):,} triangles',-1.6,-1.42,.17),text(f'{len(lo.data.polygons):,} triangles',1.6,-1.42,.17)]
    N=2 if STILL else FPS*SEC; half=N//2
    for ob in s.objects: ob.hide_render = ob.type in {'MESH','FONT'} and ob not in (hi,lo,wi,*T)
    for ob in (hi,lo,wi):
        for f,a in ((1,-50),(N,50)): ob.rotation_euler[2]=math.radians(a); ob.keyframe_insert('rotation_euler',index=2,frame=f)
    for ob,first in ((lo,1),(wi,0)):     # first half: finished asset; second half: its wireframe
        for f,h in ((1,not first),(half+1,bool(first))): ob.hide_render=h; ob.keyframe_insert('hide_render',frame=f)
    s.frame_start,s.frame_end=1,N; r.filepath=f'{W}/{n}_'; bpy.ops.render.render(animation=True)
    for i in range(1,N+1): os.rename(f'{W}/{n}_{i:04d}.png',f'{W}/f_{fr:05d}.png'); fr+=1
    for ob in (hi,lo,wi,*T): bpy.data.objects.remove(ob)
print('CLIP',fr)
