# Renders print/*.3mf to images/parts/<name>.png, in the look of the voice-pe-casita-face part previews.
# /Applications/Blender.app/Contents/MacOS/Blender -b -P print/render_previews.py
import glob, math, os, zipfile
import xml.etree.ElementTree as ET
import bpy
from mathutils import Vector

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NS = '{http://schemas.microsoft.com/3dmanufacturing/core/2015/02}'
# #22222A, sampled from the Voice PE previews; Blender wants it linear
BG = tuple(((c / 255 + 0.055) / 1.055) ** 2.4 for c in (34, 34, 42))


def load_3mf(path):
    # ponytail: plain meshes only (no components, no build transforms), which is what these exports are
    verts, tris = [], []
    with zipfile.ZipFile(path) as z, z.open('3D/3dmodel.model') as f:
        for _, el in ET.iterparse(f):
            if el.tag == NS + 'vertex':
                verts.append((float(el.get('x')), float(el.get('y')), float(el.get('z'))))
            elif el.tag == NS + 'triangle':
                tris.append((int(el.get('v1')), int(el.get('v2')), int(el.get('v3'))))
            el.clear()
    mesh = bpy.data.meshes.new('part')
    mesh.from_pydata(verts, [], tris)
    return bpy.data.objects.new('part', mesh)


scene = bpy.context.scene
scene.render.engine = 'BLENDER_WORKBENCH'
scene.render.resolution_x = scene.render.resolution_y = 805
scene.render.film_transparent = False
scene.view_settings.view_transform = 'Standard'
scene.display.shading.light = 'STUDIO'
scene.display.shading.color_type = 'SINGLE'
scene.display.shading.single_color = (0.75, 0.75, 0.77)
scene.display.shading.background_type = 'VIEWPORT'
scene.display.shading.background_color = BG
scene.display.shading.show_cavity = True
scene.world = scene.world or bpy.data.worlds.new('w')
scene.world.color = BG

for obj in list(bpy.data.objects):
    bpy.data.objects.remove(obj)

cam = bpy.data.objects.new('cam', bpy.data.cameras.new('cam'))
cam.data.type = 'ORTHO'
scene.collection.objects.link(cam)
scene.camera = cam

for path in sorted(glob.glob(os.path.join(ROOT, 'print', '*.3mf'))):
    obj = load_3mf(path)
    scene.collection.objects.link(obj)
    lo = Vector(min(v.co[i] for v in obj.data.vertices) for i in range(3))
    hi = Vector(max(v.co[i] for v in obj.data.vertices) for i in range(3))
    center, size = (lo + hi) / 2, (hi - lo).length
    # 3/4 view from the front-right, 30 degrees up
    az, el = math.radians(-35), math.radians(30)
    d = Vector((math.sin(az) * math.cos(el), -math.cos(az) * math.cos(el), math.sin(el)))
    cam.location = center + d * size * 2
    cam.rotation_euler = (-d).to_track_quat('-Z', 'Y').to_euler()
    cam.data.ortho_scale = size * 1.15
    cam.data.clip_end = size * 10
    name = os.path.splitext(os.path.basename(path))[0]
    scene.render.filepath = os.path.join(ROOT, 'images', 'parts', name + '.png')
    bpy.ops.render.render(write_still=True)
    bpy.data.objects.remove(obj)
