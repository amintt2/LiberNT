# OpenEleven wallpapers - shared helpers. CC0-1.0. Everything is procedural.
import bpy, numpy as np, math
from mathutils import Vector

def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    return bpy.context.scene

# ---------------------------------------------------------------- numpy noise
def _hash(ix, iy, seed):
    h = (ix.astype(np.uint32)*np.uint32(374761393) + iy.astype(np.uint32)*np.uint32(668265263)
         + np.uint32(seed*2147483647 % 4294967296))
    h = (h ^ (h >> np.uint32(13)))*np.uint32(1274126177)
    return h ^ (h >> np.uint32(16))

def noise(x, y, seed=0, deriv=False):
    """Gradient noise (about -1..1), quintic; optionally with derivatives."""
    fx, fy = np.floor(x), np.floor(y)
    ix, iy = fx.astype(np.int64), fy.astype(np.int64)
    x = (x-fx).astype(np.float32); y = (y-fy).astype(np.float32)
    def g(i, j):
        a = _hash(ix+i, iy+j, seed).astype(np.float32)*np.float32(2*math.pi/4294967296.0)
        return np.cos(a), np.sin(a)
    u = x*x*x*(x*(x*6-15)+10); v = y*y*y*(y*(y*6-15)+10)
    ga, gb, gc, gd = g(0,0), g(1,0), g(0,1), g(1,1)
    a = ga[0]*x+ga[1]*y; b = gb[0]*(x-1)+gb[1]*y
    c = gc[0]*x+gc[1]*(y-1); d = gd[0]*(x-1)+gd[1]*(y-1)
    k = a-b-c+d
    n = a+u*(b-a)+v*(c-a)+u*v*k
    if not deriv: return n*1.5
    du = 30*x*x*(x*(x-2)+1); dv = 30*y*y*(y*(y-2)+1)
    dx = ga[0]+u*(gb[0]-ga[0])+v*(gc[0]-ga[0])+u*v*(ga[0]-gb[0]-gc[0]+gd[0])+du*(b-a+v*k)
    dy = ga[1]+u*(gb[1]-ga[1])+v*(gc[1]-ga[1])+u*v*(ga[1]-gb[1]-gc[1]+gd[1])+dv*(c-a+u*k)
    return n*1.5, dx*1.5, dy*1.5

def fbm(x, y, octv=5, seed=0, gain=.5):
    s = 0; a = 1.
    for o in range(octv):
        s = s+a*noise(x, y, seed+o*17); a *= gain
        x, y = 1.6*x-1.2*y+3.1, 1.2*x+1.6*y-7.7
    return s

def eroded(x, y, octv=9, seed=0, damp=1.0, ridge=.6):
    """Derivative-damped fbm: smooth valleys, sharp ridges - reads as eroded rock."""
    s = 0; a = 1.; dx = 0; dy = 0
    for o in range(octv):
        n, nx, ny = noise(x, y, seed+o*17, True)
        r = 1-2*np.abs(n)
        dx = dx+nx*a; dy = dy+ny*a
        s = s+a*((1-ridge)*n+ridge*r)/(1+damp*(dx*dx+dy*dy))
        a *= .5
        x, y = 1.6*x-1.2*y+3.1, 1.2*x+1.6*y-7.7
    return s

def sstep(a, b, x):
    t = np.clip((x-a)/(b-a), 0, 1); return t*t*(3-2*t)

# ---------------------------------------------------------------- meshes
def grid(name, P, attrs=None, mat=None, close_u=False, smooth=True):
    """P: (nu, nv, 3). attrs: name -> (nu, nv) float."""
    nu, nv = P.shape[:2]
    idx = np.arange(nu*nv, dtype=np.int32).reshape(nu, nv)
    if close_u: idx = np.vstack([idx, idx[:1]])
    q = np.stack([idx[:-1,:-1], idx[1:,:-1], idx[1:,1:], idx[:-1,1:]], -1).reshape(-1, 4)
    me = bpy.data.meshes.new(name)
    me.vertices.add(nu*nv); me.vertices.foreach_set("co", P.astype(np.float32).ravel())
    n = len(q)
    me.loops.add(n*4); me.loops.foreach_set("vertex_index", q.ravel())
    me.polygons.add(n); me.polygons.foreach_set("loop_start", np.arange(0, n*4, 4, dtype=np.int32))
    if smooth: me.polygons.foreach_set("use_smooth", np.ones(n, bool))
    for k, a in (attrs or {}).items():
        at = me.attributes.new(k, 'FLOAT', 'POINT'); at.data.foreach_set("value", np.ascontiguousarray(a, np.float32).ravel())
    me.update()
    ob = bpy.data.objects.new(name, me); bpy.context.collection.objects.link(ob)
    if mat: me.materials.append(mat)
    return ob

# ---------------------------------------------------------------- nodes
def hexc(h, a=1):
    h = h.lstrip('#'); c = [int(h[i:i+2], 16)/255 for i in (0, 2, 4)]
    return tuple(x/12.92 if x <= .04045 else ((x+.055)/1.055)**2.4 for x in c)+(a,)

class N:
    """Tiny node-tree builder."""
    def __init__(s, tree): s.t = tree; tree.nodes.clear()
    def n(s, typ, inp=None, **kw):
        nd = s.t.nodes.new(typ)
        for k, v in kw.items(): setattr(nd, k, v)
        for k, v in (inp or {}).items():
            sk = nd.inputs[k]
            if isinstance(v, bpy.types.NodeSocket): s.t.links.new(v, sk)
            else: sk.default_value = v
        return nd
    def m(s, op, a, b=0., c=0., clamp=False):
        return s.n('ShaderNodeMath', {0: a, 1: b, 2: c}, operation=op, use_clamp=clamp).outputs[0]
    def attr(s, name): return s.n('ShaderNodeAttribute', attribute_name=name).outputs['Fac']
    def ramp(s, f, stops, interp='EASE'):
        nd = s.n('ShaderNodeValToRGB', {0: f}); cr = nd.color_ramp; cr.interpolation = interp
        while len(cr.elements) > 1: cr.elements.remove(cr.elements[-1])
        cr.elements[0].position = stops[0][0]; cr.elements[0].color = _c(stops[0][1])
        for p, c in stops[1:]:
            e = cr.elements.new(p); e.color = _c(c)
        return nd.outputs[0]
    def mix(s, f, a, b, blend='MIX'):
        nd = s.n('ShaderNodeMix', data_type='RGBA', blend_type=blend)
        for i, v in ((0, f), (6, a), (7, b)):
            if isinstance(v, bpy.types.NodeSocket): s.t.links.new(v, nd.inputs[i])
            else: nd.inputs[i].default_value = _c(v) if i else v
        return nd.outputs[2]
    def shmix(s, f, a, b): return s.n('ShaderNodeMixShader', {0: f, 1: a, 2: b}).outputs[0]
    def out(s, sh, world=False):
        s.n('ShaderNodeOutputWorld' if world else 'ShaderNodeOutputMaterial', {'Surface': sh})

def _c(c): return hexc(c) if isinstance(c, str) else c

def material(name):
    m = bpy.data.materials.new(name); m.use_nodes = True
    return m, N(m.node_tree)

def world_window(sc, stops, light, strength=1., angle=0., glow=None):
    """Backdrop seen by the camera = gradient in window space; other rays see `light`
    stops over the vertical direction (a big soft studio)."""
    w = bpy.data.worlds.new("W"); sc.world = w; w.use_nodes = True; b = N(w.node_tree)
    tc = b.n('ShaderNodeTexCoord'); sp = b.n('ShaderNodeSeparateXYZ', {0: tc.outputs['Window']})
    x, y = sp.outputs[0], sp.outputs[1]
    f = b.m('ADD', b.m('MULTIPLY', x, math.sin(angle)), b.m('MULTIPLY', y, math.cos(angle)))
    col = b.ramp(f, stops, 'B_SPLINE')
    if glow:   # (x, y, radius, colour)
        dx = b.m('MULTIPLY', b.m('SUBTRACT', x, glow[0]), 1.778); dy = b.m('SUBTRACT', y, glow[1])
        d2 = b.m('ADD', b.m('MULTIPLY', dx, dx), b.m('MULTIPLY', dy, dy))
        g = b.m('EXPONENT', b.m('MULTIPLY', d2, -1/glow[2]**2))
        col = b.mix(g, col, glow[3])
    dirz = b.n('ShaderNodeSeparateXYZ', {0: tc.outputs['Generated']}).outputs[2]
    lc = b.ramp(b.m('MULTIPLY_ADD', dirz, .5, .5), light, 'B_SPLINE')
    lp = b.n('ShaderNodeLightPath')
    bg = b.n('ShaderNodeBackground', {0: col, 1: 1.}); bl = b.n('ShaderNodeBackground', {0: lc, 1: strength})
    b.out(b.shmix(lp.outputs['Is Camera Ray'], bl.outputs[0], bg.outputs[0]), True)

def area(loc, target, size, power, col='#ffffff', size_y=None, cam=False, gloss=True):
    l = bpy.data.lights.new("A", 'AREA'); l.energy = power; l.color = _c(col)[:3]; l.size = size
    if size_y: l.shape = 'RECTANGLE'; l.size_y = size_y
    o = bpy.data.objects.new("A", l); bpy.context.collection.objects.link(o)
    o.location = loc; o.rotation_euler = (Vector(target)-Vector(loc)).to_track_quat('-Z', 'Y').to_euler()
    o.visible_camera = cam; o.visible_glossy = gloss
    return o

def sun(direction_to_sun, strength, col, angle=.5):
    l = bpy.data.lights.new("S", 'SUN'); l.energy = strength; l.color = _c(col)[:3]; l.angle = math.radians(angle)
    o = bpy.data.objects.new("S", l); bpy.context.collection.objects.link(o)
    o.rotation_euler = Vector(direction_to_sun).to_track_quat('Z', 'Y').to_euler(); return o

def camera(sc, loc, target, lens=85, fstop=None, focus=None):
    c = bpy.data.cameras.new("C"); o = bpy.data.objects.new("C", c); sc.collection.objects.link(o)
    o.location = loc; o.rotation_euler = (Vector(target)-Vector(loc)).to_track_quat('-Z', 'Y').to_euler()
    c.lens = lens; c.clip_end = 1e5; c.clip_start = .01; sc.camera = o
    if fstop:
        c.dof.use_dof = True; c.dof.aperture_fstop = fstop; c.dof.focus_distance = focus
    return o

def studio_cam(sc, **k):
    """Frame is x -8..8, z -4.5..4.5 at y = 0."""
    return camera(sc, (0, -16*85/36, 0), (0, 0, 0), 85, **k)
