# OpenEleven wallpapers - scene definitions. CC0-1.0. Everything is procedural.
import bpy, math
import numpy as np
from common import *

def silk(name, stops, trans=.45, rough=.32, coat=.35, sheen=.3, edge=None):
    """Thin satin sheet: colour runs over attribute 'c' (0..1), light passes through."""
    m, b = material(name)
    col = b.ramp(b.attr('c'), stops)
    if edge: col = b.mix(b.attr('e'), col, edge)
    pr = b.n('ShaderNodeBsdfPrincipled', {'Base Color': col, 'Roughness': rough, 'Coat Weight': coat,
             'Coat Roughness': .12, 'Sheen Weight': sheen, 'Sheen Roughness': .4, 'Specular IOR Level': .45})
    tr = b.n('ShaderNodeBsdfTranslucent', {'Color': col})
    b.out(b.shmix(trans, pr.outputs[0], tr.outputs[0]))
    return m

# ---------------------------------------------------------------- 1 voiles
def voiles(sc, dark, q):
    """A stack of thin sheets bound to one spine, turning like a page in the wind."""
    nu, nv, K = int(300+400*q), int(40+40*q), 24
    x = np.linspace(-21, 14, nu)[:, None]; v = np.linspace(0, 1, nv)[None, :]
    t = (x+13)/26
    if dark: stops = [(0, '#4a1fc8'), (.25, '#4a34ee'), (.5, '#2a72ff'), (.72, '#2fc4f0'), (.88, '#a8ece6'), (1, '#ffc9a8')]
    else:    stops = [(0, '#3b2fe0'), (.28, '#2f6bff'), (.52, '#35a8ff'), (.72, '#86dcf5'), (.87, '#ece2fa'), (1, '#ffb79a')]
    mat = silk('voile', stops, trans=.5, rough=.38, coat=.2)
    for k in range(K):
        s = k/(K-1)-.5
        spz = -1.05+1.5*np.sin(x*.27-.6)+.10*x
        spy = 1.2*np.cos(x*.22)
        th0 = .35+1.9*sstep(-9, 9, x)+.35*np.sin(x*.33)
        spread = .5+1.5*np.exp(-((x-3.2)/5.)**2)+.45*(1-sstep(-8, 0, x))
        w = (2.0+2.0*np.exp(-((x-3.5)/5.5)**2))*(1-.25*s)
        th = th0+s*spread+(.9+.5*s)*v**1.6*np.sin(x*.21+.8)
        r = w*v
        P = np.stack([x+.9*v*np.sin(th0), spy+r*np.cos(th), spz+r*np.sin(th)], -1)
        c = np.clip(.05+.62*v+.5*(t-.5)-.30*s, 0, 1)
        o = grid('v%02d' % k, P, {'c': c}, mat)
        md = o.modifiers.new('s', 'SOLIDIFY'); md.thickness = .025; md.offset = 0
    if dark:
        world_window(sc, [(0, '#04050f'), (.6, '#080c22'), (1, '#0c1434')], [(0, '#04050c'), (.5, '#101a40'), (1, '#2a4a9a')], .8,
                     glow=(.66, .5, .5, '#16245f'))
        area((6, 9, 7), (2, 0, 0), 7, 7500, '#d4dcff', gloss=False); area((-9, -9, 8), (-1, 0, 0), 7, 2600, '#b9a0ff', gloss=False)
        area((9, -9, -4), (3, 0, 0), 5, 900, '#60e0ff', gloss=False)
    else:
        world_window(sc, [(0, '#c4dbf6'), (.55, '#dfeafa'), (1, '#f4f7fd')], [(0, '#a9c4ea'), (.5, '#dfe9f8'), (1, '#ffffff')], .9,
                     glow=(.25, .85, .55, '#fff3ea'))
        area((6, 9, 8), (2, 0, 0), 7, 2700, '#fff1dd', gloss=False); area((-9, -9, 8), (0, 0, 0), 7, 1300, '#ffffff', gloss=False)
    studio_cam(sc)

# ---------------------------------------------------------------- 2 strates
def strates(sc, dark, q):
    """Nested cut sheets going down to a warm light."""
    K = 13; nphi = int(1800*q)
    ph = np.linspace(0, 2*np.pi, nphi, endpoint=False)
    cx, cz = 3.6, .1
    if dark: cols = ['#1a0f2e', '#3a1546', '#7a1f56', '#c43a4e', '#f2743c', '#ffc07a']
    else:    cols = ['#fbe9df', '#f9cdb8', '#f7a58c', '#ee7566', '#cf4a63', '#8a2f6b']
    stops = [(i/(len(cols)-1), c) for i, c in enumerate(cols)]
    for k in range(K):
        s = k/(K-1)
        R = 11.5*(1-s)**1.25+.9
        a, b_ = np.cos(ph), np.sin(ph)
        n = noise(a*.8+5.3+s*.7, b_*.8+s*1.1, 3)*.40+noise(a*1.4+s*.9, b_*1.4+9, 8)*.07
        r = R*(1+n)
        rad = .07
        prof = [(0, .16), (0, rad)]+[(rad*(1-math.cos(u)), rad*(1-math.sin(u))) for u in np.linspace(0, math.pi/2, 7)[1:]]
        prof += [(d, 0) for d in (.12, .3, .8, 2, 5, 11, 26)]
        P = np.zeros((nphi, len(prof), 3), np.float32)
        for j, (d, dep) in enumerate(prof):
            P[:, j, 0] = cx+1.45*(r+d)*a; P[:, j, 2] = cz+(r+d)*b_; P[:, j, 1] = -2.2+k*.42+dep
        m, b = material('st%d' % k)
        col = b.ramp(s, stops, 'LINEAR')
        pr = b.n('ShaderNodeBsdfPrincipled', {'Base Color': col, 'Roughness': .55, 'Sheen Weight': .1})
        tr = b.n('ShaderNodeBsdfTranslucent', {'Color': col})
        b.out(b.shmix(.3, pr.outputs[0], tr.outputs[0]))
        grid('s%d' % k, P, None, m, close_u=True)
    m, b = material('fond'); b.out(b.n('ShaderNodeBsdfPrincipled', {'Base Color': hexc('#ffc98a' if dark else '#5a1c64'), 'Roughness': .6}).outputs[0])
    grid('fond', np.array([[[cx-4, 4., cz-4], [cx-4, 4., cz+4]], [[cx+4, 4., cz-4], [cx+4, 4., cz+4]]]), None, m, smooth=False)
    world_window(sc, [(0, '#ffb469'), (1, '#ffd9a0')] if dark else [(0, '#5a1f5c'), (1, '#7a2a66')],
                 [(0, '#201030'), (1, '#503070')] if dark else [(0, '#e8c8c0'), (1, '#ffffff')], .25 if dark else .55)
    area((-10, -16, 13), (0, 0, 0), 5, 1500 if dark else 5200, '#ffd0c0' if dark else '#fff6ee')
    if dark: area((cx, 3.9, cz), (cx, 0, cz), 3, 900, '#ffb060')
    studio_cam(sc)

# ---------------------------------------------------------------- 3 soie
def soie(sc, dark, q):
    """Close view of draped satin."""
    nu, nv = int(1500*q), int(900*q)
    x, z = np.meshgrid(np.linspace(-10, 10, nu), np.linspace(-6.2, 6.2, nv), indexing='ij')
    a = .5; u = x*math.cos(a)+z*math.sin(a); w = -x*math.sin(a)+z*math.cos(a)
    wx = u*.13+.5*noise(u*.10, w*.16, 1); wy = w*.30+1.3*noise(u*.09+4, w*.12, 2)
    d = 0; amp = 1.5
    for i, f in enumerate((1., 1.9, 3.3)):
        n = noise(wx*f+i*3, wy*f*1.25+i, 11+i)
        d = d+amp*(1-np.sqrt(n*n*3+.02)); amp *= .33
    calm = 1-.55*np.exp(-((x+1)/5)**2-((z+.4)/2.6)**2)
    P = np.stack([x, -d*calm, z], -1)
    if dark: st = [(0, '#04140f'), (.5, '#0b4a3a'), (1, '#1fa27a')]
    else:    st = [(0, '#cfe9dc'), (.5, '#a5dcc6'), (1, '#e9f7ef')]
    m, b = material('satin')
    col = b.ramp(b.attr('c'), st)
    pr = b.n('ShaderNodeBsdfPrincipled', {'Base Color': col, 'Roughness': .34, 'Metallic': .35, 'Anisotropic': .6,
             'Sheen Weight': .5, 'Sheen Roughness': .3, 'Coat Weight': .1})
    b.out(pr.outputs[0])
    grid('soie', P, {'c': np.clip(d*.45, 0, 1)}, m)
    world_window(sc, [(0, '#000000'), (1, '#000000')], [(0, '#0a2020'), (1, '#6fc0b0')] if dark else [(0, '#a8c8c0'), (1, '#ffffff')], .3 if dark else .6)
    area((-12, -9, 8), (0, 0, 0), 4, 2600 if dark else 2600, '#d8fff0', 9); area((11, -6, -7), (0, 0, 0), 3, 700, '#4fd0c0' if dark else '#ffe6c8', 8)
    studio_cam(sc)

# ---------------------------------------------------------------- 4 lames
def lames(sc, dark, q):
    """A wave made of many upright frosted blades, lit from behind."""
    K = 150; nu = int(140+200*q)
    y = np.linspace(-7, 7, nu)
    if dark: st = [(0, '#2a1a6a'), (.35, '#7a22a0'), (.62, '#e8447a'), (.86, '#ff9a5c'), (1, '#ffe2b8')]
    else:    st = [(0, '#5a6bd8'), (.35, '#a48be8'), (.65, '#f5a3b8'), (.88, '#ffd0a8'), (1, '#fff6e6')]
    m, b = material('lame')
    col = b.ramp(b.attr('c'), st)
    pr = b.n('ShaderNodeBsdfPrincipled', {'Base Color': col, 'Roughness': .3, 'Transmission Weight': .35, 'Coat Weight': .4})
    tr = b.n('ShaderNodeBsdfTranslucent', {'Color': col})
    b.out(b.shmix(.55, pr.outputs[0], tr.outputs[0]))
    v = np.linspace(0, 1, 8)
    for k in range(K):
        x0 = -15+30*k/(K-1)
        top = .9*np.sin(x0*.42+y*.35)+.6*np.sin(x0*.19-y*.5+1)+.5*np.exp(-((x0-4)/4)**2)*2
        tw = .35*math.sin(x0*.3)
        P = np.zeros((nu, 8, 3), np.float32)
        P[..., 0] = x0+y[:, None]*math.tan(tw)*.25
        P[..., 1] = y[:, None]
        P[..., 2] = -6+(top[:, None]+6)*v[None, :]
        c = np.clip((P[..., 2]+3.6)/5.8, 0, 1)
        o = grid('l%d' % k, P, {'c': c}, m)
        md = o.modifiers.new('s', 'SOLIDIFY'); md.thickness = .075; md.offset = 0
    world_window(sc, [(0, '#0a0618'), (.6, '#150c30'), (1, '#0c0820')] if dark else [(0, '#e6e4f8'), (1, '#f8f4f6')],
                 [(0, '#141030'), (1, '#5a48a8')] if dark else [(0, '#c0c0f0'), (1, '#ffffff')], .5 if dark else .9)
    area((3, 13, 7), (0, 0, 0), 8, 5200 if dark else 3600, '#ffb27a' if dark else '#fff0e0')
    area((-10, -14, 11), (0, 0, 0), 9, 1500 if dark else 2200, '#8a7aff' if dark else '#ffffff')
    camera(sc, (-7, -30, 15), (.6, 0, .7), 66)

# ---------------------------------------------------------------- landscapes
def polar(cam, fov, r0, r1, nr, na, yaw=0.):
    """Grid with even density on screen. Camera at cam (x, y), looking along +y."""
    r = r0*(r1/r0)**np.linspace(0, 1, nr)[:, None]
    a = np.linspace(-fov/2, fov/2, na)[None, :]+yaw
    return cam[0]+r*np.sin(a), cam[1]+r*np.cos(a), r

def sky_world(sc, stops, sundir, glow, glow_pow, strength=1., stars=False):
    """stops over elevation (0 horizon, 1 = 40 degrees up)."""
    w = bpy.data.worlds.new("W"); sc.world = w; w.use_nodes = True; b = N(w.node_tree)
    g = b.n('ShaderNodeTexCoord').outputs['Generated']
    z = b.n('ShaderNodeSeparateXYZ', {0: g}).outputs[2]
    col = b.ramp(b.m('MULTIPLY', z, 1.55, clamp=True), stops, 'B_SPLINE')
    sd = Vector(sundir).normalized()
    dot = b.n('ShaderNodeVectorMath', {0: g, 1: sd}, operation='DOT_PRODUCT').outputs['Value']
    d = b.m('MAXIMUM', dot, 0.)
    for p, c in glow: col = b.mix(b.m('POWER', d, p), col, c, 'ADD')
    if stars:
        vo = b.n('ShaderNodeTexVoronoi', {'Vector': g, 'Scale': 170.}, feature='F1')
        s = b.m('LESS_THAN', vo.outputs['Distance'], .055)
        rnd = b.n('ShaderNodeSeparateColor', {0: vo.outputs['Color']}).outputs[0]
        s = b.m('MULTIPLY', s, b.m('POWER', rnd, 7.)); s = b.m('MULTIPLY', s, b.m('MULTIPLY', z, 2.5, clamp=True))
        col = b.mix(s, col, (1.2, 1.3, 1.6, 1), 'ADD')
    b.out(b.n('ShaderNodeBackground', {0: col, 1: strength}).outputs[0], True)

def fog(b, shader, dens, height, base, far, near_sun, sundir, power=6., zref=0.):
    """Aerial haze without volumes: noise-free. Thicker low down, warmer toward the sun."""
    cd = b.n('ShaderNodeCameraData'); geo = b.n('ShaderNodeNewGeometry')
    z = b.n('ShaderNodeSeparateXYZ', {0: geo.outputs['Position']}).outputs[2]
    h = b.m('EXPONENT', b.m('MULTIPLY', b.m('MAXIMUM', b.m('SUBTRACT', z, zref), 0.), -1/height))
    k = b.m('MULTIPLY', b.m('MULTIPLY', cd.outputs['View Distance'], -dens), b.m('MULTIPLY_ADD', h, 1-base, base))
    f = b.m('SUBTRACT', 1., b.m('EXPONENT', k))
    dot = b.n('ShaderNodeVectorMath', {0: geo.outputs['Incoming'], 1: -Vector(sundir).normalized()}, operation='DOT_PRODUCT').outputs['Value']
    c = b.mix(b.m('POWER', b.m('MAXIMUM', dot, 0.), power), far, near_sun)
    return b.shmix(f, shader, b.n('ShaderNodeEmission', {0: c}).outputs[0])

# ---------------------------------------------------------------- 5 dunes
def dunes(sc, dark, q):
    """One large dune whose crest leads the eye, smaller ones behind."""
    X, Y, r = polar((0, 0), 1.15, 16, 6000, int(300+1100*q), int(400+1200*q))
    u = X*.8+Y*.6; v = -X*.6+Y*.8
    def prof(f):            # 0..1 windward, crest at .7, slip face back to 0; continuous
        a = np.clip(f/.7, 0, 1); b = np.clip((f-.7)/.3, 0, 1)
        return np.where(f < .7, a*a*(1.6-.6*a), (1-b)**1.35)
    def ridge(scale, seed, wob):
        p = v/scale+wob*noise(u/scale*.45, v/scale*.3, seed)+.3*noise(u/scale*.9, v/scale*.5, seed+1)
        amp = .55+.6*noise(u/scale*.5+7, v/scale*.5, seed+2)
        return prof(p-np.floor(p))*np.clip(amp, .1, None)
    far = 46*ridge(520, 1, .8)+24*noise(X/900, Y/900, 9)+10
    # hero: crest runs from the lower right to a summit left of centre
    s = np.clip((Y-20)/620, 0, 1.6)
    xc = 62-215*s**.9+46*np.sin(s*6.0+.3)*(.35+s)
    hc = 5+74*sstep(0, 1., s)*(1-.95*sstep(1.0, 1.6, s))
    d = X-xc; rd = .008*r
    wl, wr = 60+330*s, 26+120*s
    da = np.sqrt(d*d+rd*rd)-rd   # crest rounded by about two pixels
    hero = hc*np.where(d > 0, np.exp(-da/wl*1.25), np.clip(1-da/wr, 0, 1)**1.25)
    k = 9.; m_ = np.maximum(hero, far*sstep(300, 900, r))
    df = np.abs(hero-far*sstep(300, 900, r)); h = m_+np.maximum(k-df, 0)**2/(4*k)
    h = h+1.2*noise(X/60, Y/60, 12)*sstep(0, 200, r)-6
    m, b = material('sand')
    pos = b.n('ShaderNodeNewGeometry').outputs['Position']
    ns = b.n('ShaderNodeTexNoise', {'Vector': pos, 'Scale': .02, 'Detail': 3.}).outputs[0]
    col = b.mix(ns, '#c98a5c', '#e2ab78') if not dark else b.mix(ns, '#6f7f9c', '#8796b2')
    wv = b.n('ShaderNodeTexWave', {'Vector': b.n('ShaderNodeMapping', {'Vector': pos, 'Rotation': (0, 0, .9)}).outputs[0], 'Scale': .32,
             'Distortion': 5., 'Detail': 2., 'Detail Scale': .35}, wave_profile='SIN').outputs['Fac']
    dist = b.n('ShaderNodeCameraData').outputs['View Distance']
    bs = b.m('MULTIPLY', b.m('EXPONENT', b.m('MULTIPLY', dist, -1/220)), .6)
    bp = b.n('ShaderNodeBump', {'Strength': bs, 'Distance': .25, 'Height': wv}).outputs[0]
    pr = b.n('ShaderNodeBsdfPrincipled', {'Base Color': col, 'Roughness': .85, 'Sheen Weight': .2, 'Specular IOR Level': .2, 'Normal': bp})
    if dark:
        sd = (.75, .75, .34)
        b.out(fog(b, pr.outputs[0], .00035, 60, .35, '#2a3a66', '#54659a', sd))
        sky_world(sc, [(0, '#5a679c'), (.22, '#38477e'), (.55, '#1b2752'), (1, '#0e1634')], sd, [(8, (.03, .04, .07, 1))], 0, 1., stars=True)
        sun(sd, 2.8, '#b4cbff', 1.)
    else:
        sd = (.95, .55, .24)
        b.out(fog(b, pr.outputs[0], .00042, 60, .35, '#c08fb0', '#ffb98a', sd))
        sky_world(sc, [(0, '#f7b88c'), (.18, '#eaa3a0'), (.45, '#a58cba'), (1, '#4f66a6')], sd, [(5, (.25, .1, .02, 1)), (60, (.5, .28, .1, 1))], 0, .9)
        sun(sd, 5.2, '#ffb880', .6)
    grid('dunes', np.stack([X, Y, h], -1), None, m)
    camera(sc, (0, 0, 30), (0, 300, 40), 34)

# ---------------------------------------------------------------- 6 monts
def monts(sc, dark, q):
    X, Y, r = polar((0, 0), .95, 900, 60000, int(300+1150*q), int(400+1450*q))
    e = eroded(X/7000+3.3, Y/7000+1.7, 11, 4, .9, .62)
    big = fbm(X/16000, Y/16000, 2, 31)
    h = 1500*(e-.25)+900*big+Y*.018
    h = h*sstep(500, 6000, r)-350
    m, b = material('roche')
    geo = b.n('ShaderNodeNewGeometry')
    nz = b.n('ShaderNodeSeparateXYZ', {0: geo.outputs['Normal']}).outputs[2]
    z = b.n('ShaderNodeSeparateXYZ', {0: geo.outputs['Position']}).outputs[2]
    rock = b.mix(b.m('SMOOTH_MIN', nz, 1., .1), '#252c42', '#2f3b46')
    snow = b.m('MULTIPLY', b.m('MULTIPLY_ADD', nz, 5., -2.9, clamp=True), b.m('MULTIPLY_ADD', z, 1/420, -1.6, clamp=True), clamp=True)
    col = b.mix(snow, rock, '#e4e9f2')
    pr = b.n('ShaderNodeBsdfPrincipled', {'Base Color': col, 'Roughness': .9, 'Specular IOR Level': .15})
    if dark:
        sd = (-.55, 1, .22)
        b.out(fog(b, pr.outputs[0], .000085, 260, .24, '#2b3f70', '#8a7ca8', sd, 5, -250))
        sky_world(sc, [(0, '#d79a94'), (.1, '#9a80a6'), (.3, '#46568f'), (.65, '#1c2a5c'), (1, '#0e1738')], sd, [(6, (.08, .04, .05, 1))], 0, .85, stars=True)
        sun(sd, 1.8, '#d8b8c8', 1)
    else:
        sd = (-.62, 1, .16)
        b.out(fog(b, pr.outputs[0], .000085, 260, .22, '#8fb0e4', '#ffb8a4', sd, 5, -250))
        sky_world(sc, [(0, '#ffcfa6'), (.12, '#f7c0b4'), (.35, '#a8bdea'), (1, '#3f78d0')], sd, [(5, (.2, .1, .03, 1)), (70, (.6, .4, .2, 1))], 0, .9)
        sun(sd, 5.5, '#ffcfa6', .6)
    grid('monts', np.stack([X, Y, h], -1), None, m)
    camera(sc, (0, 0, 1050), (0, 10000, 1000), 42)

# ---------------------------------------------------------------- 7 mer
def mer(sc, dark, q):
    """Headlands falling into a calm sea."""
    X, Y, r = polar((0, 0), 1.2, 60, 9000, int(1400*q), int(1900*q))
    coast = 260+Y*.16-300*np.exp(-((Y-1500)/330)**2)-420*np.exp(-((Y-3000)/420)**2)-700*np.exp(-((Y-5200)/600)**2)+130*fbm(X/500, Y/500, 5, 3)
    d = X-coast
    top = 150+90*fbm(X/900, Y/900, 4, 8)+.05*np.clip(d, 0, 2000)
    e = eroded(X/420, Y/420, 9, 5, .5, .5)
    h = -30+(top+30)*sstep(-10, 70, d+30*e)+18*e*sstep(-40, 60, d)
    m, b = material('falaise')
    geo = b.n('ShaderNodeNewGeometry')
    nz = b.n('ShaderNodeSeparateXYZ', {0: geo.outputs['Normal']}).outputs[2]
    col = b.mix(b.m('MULTIPLY_ADD', nz, 4., -2.6, clamp=True), '#b7a78f', '#5f7440')
    pr = b.n('ShaderNodeBsdfPrincipled', {'Base Color': col, 'Roughness': .9, 'Specular IOR Level': .15})
    ms, s = material('eau')
    pos = s.n('ShaderNodeNewGeometry').outputs['Position']
    ht = None
    for sca, dst in ((.012, 1.), (.05, .35), (.2, .1)):
        nn = s.m('MULTIPLY', s.n('ShaderNodeTexNoise', {'Vector': pos, 'Scale': sca, 'Detail': 3.}).outputs[0], dst)
        ht = nn if ht is None else s.m('ADD', ht, nn)
    bp = s.n('ShaderNodeBump', {'Strength': .5, 'Distance': 4., 'Height': ht}).outputs[0]
    wa = s.n('ShaderNodeBsdfPrincipled', {'Base Color': '#0b3a4c' and hexc('#06202e' if dark else '#0d5266'), 'Roughness': .12, 'IOR': 1.33, 'Normal': bp})
    if dark:
        sd = (-.35, 1, .1); fc = ('#4a3f68', '#e08a70')
        sky_world(sc, [(0, '#f0946a'), (.12, '#c06a7a'), (.4, '#4a4680'), (1, '#141c48')], sd, [(6, (.25, .08, .03, 1)), (120, (.8, .4, .15, 1))], 0, .8)
        sun(sd, 1.8, '#ff9a60', .6)
    else:
        sd = (-.9, .35, .55); fc = ('#a8cbe4', '#d8e6ee')
        sky_world(sc, [(0, '#d3e6f2'), (.2, '#a5cdeb'), (.6, '#5fa2dc'), (1, '#3479c4')], sd, [(8, (.1, .1, .08, 1))], 0, .9)
        sun(sd, 4., '#fff0d8', .6)
    b.out(fog(b, pr.outputs[0], .00013, 200, .5, fc[0], fc[1], sd)); s.out(fog(s, wa.outputs[0], .00009, 200, .5, fc[0], fc[1], sd))
    grid('cote', np.stack([X, Y, h], -1), None, m)
    S = np.array([[[-40000, -100, 0], [-40000, 60000, 0]], [[40000, -100, 0], [40000, 60000, 0]]], float)
    grid('mer', S, None, ms, smooth=False)
    camera(sc, (0, 0, 120), (0, 1500, 85), 32)

SCENES = dict(voiles=voiles, strates=strates, soie=soie, lames=lames, dunes=dunes, monts=monts, mer=mer)
