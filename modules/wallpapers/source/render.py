# blender -b --factory-startup -P render.py -- scene mode width samples out.png [blend]
# CC0-1.0
import sys, os, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bpy, common
import scenes
a = sys.argv[sys.argv.index('--')+1:]
name, mode, w, spp, out = a[0], a[1], int(a[2]), int(a[3]), os.path.abspath(a[4])
t = time.time()
sc = common.reset()
sc.view_settings.view_transform = 'Khronos PBR Neutral'
S = scenes.SCENES[name]
q = min(1., max(.35, w/3840))
S(sc, mode == 'dark', q)
r = sc.render; r.engine = 'CYCLES'; r.resolution_x = w; r.resolution_y = w*9//16; r.resolution_percentage = 100
c = sc.cycles; c.samples = spp; c.use_adaptive_sampling = True; c.adaptive_threshold = .01 if w < 3000 else .006
c.use_denoising = True; c.denoiser = 'OPENIMAGEDENOISE'
try: c.denoising_use_gpu = True
except Exception: pass
c.sample_clamp_indirect = 4; c.blur_glossy = .5; c.caustics_reflective = False; c.caustics_refractive = False
c.max_bounces = 10; c.diffuse_bounces = 4; c.glossy_bounces = 4; c.transmission_bounces = 8; c.transparent_max_bounces = 16
c.use_auto_tile = True; c.tile_size = 2048
r.use_persistent_data = False
p = bpy.context.preferences.addons['cycles'].preferences
gpu = False
try:
    p.compute_device_type = 'HIP'; p.get_devices()
    for d in p.devices:
        print('DEV', d.type, d.name)
        d.use = d.type == 'HIP' and 'RX' in d.name; gpu |= d.use   # not the integrated GPU: slow, eats RAM
except Exception as e: print("HIP:", e)
c.device = 'GPU' if gpu else 'CPU'
if not gpu: r.threads_mode = 'FIXED'; r.threads = 6
r.image_settings.file_format = 'PNG'; r.image_settings.color_mode = 'RGB'; r.image_settings.color_depth = '16'
r.image_settings.compression = 40; r.dither_intensity = 0; r.filepath = out
if len(a) > 5: bpy.ops.wm.save_as_mainfile(filepath=os.path.abspath(a[5]), compress=True)
print("SETUP %.1fs gpu=%s" % (time.time()-t, gpu), flush=True)
if w <= 2000:
    bpy.ops.render.render(write_still=True)
else:      # 4K in five columns with an overlap: keeps memory near that of a 1080p render; finish.py joins them
    n, ov = 5, 48
    r.use_border = r.use_crop_to_border = True; r.border_min_y, r.border_max_y = 0, 1
    for i in range(n):
        x0, x1 = max(0, w*i//n-ov), min(w, w*(i+1)//n+ov)
        r.border_min_x, r.border_max_x = x0/w, x1/w
        r.filepath = "%s.%d_%d.png" % (out[:-4], x0, x1)
        bpy.ops.render.render(write_still=True)
        print("PART", i, "%.1fs" % (time.time()-t), flush=True)
print("DONE %s %s %.1fs" % (name, mode, time.time()-t), flush=True)
