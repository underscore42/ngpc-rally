#!/usr/bin/env python3
"""
rally.py - off-target prototype for Southern Cross Rally (NGPC, Studio So Not Kansai)

Renders what the NGPC build is meant to show, at 160x152 in 4-bit RGB:
  - pseudo-3D gravel road with HILLS: segments are projected near to far and
    each fills the screen lines above the last one drawn, so a crest hides
    the road behind it (Out Run style). On the NGPC the same per-line result
    becomes the raster tables (texture row + X shift per line).
  - per-line sky gradient + a horizon silhouette that rises and falls with
    the camera pitch over hills
  - roadside scenery and fans at 4 LOD sizes (what the sprites can do)
  - one rally car (3 to choose from), with lean and drift frames
  - pace notes generated from the track: RIGHT / SHARP / HARD / HAIRPIN
    with arrow, flashed at 100 M and 50 M
  - a time trial autopilot that brakes, drifts and counter-steers

Run:  python3 rally.py          -> out/stage*.gif, out/stage*.png, out/cars.png,
                                   out/scenery.png, out/contact.png
Everything here is original: cars, stages and art.
"""
import os, math
import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "out")
W, H = 160, 152
HZ = 52                 # horizon line on flat ground
CAMH = 256              # camera height (world units)
F = 64                  # focal: flat dy = CAMH*F/z = 16384/z (same as WipeOut)
ROADW = 166             # road half width (world units): flat hw = dy*166/256
STEP = 40               # projection sample spacing (world units)
ZFAR = 7000
M_PER_UNIT = 0.1        # pace-note metres: 10 units = 1 m

def rgb(r, g, b):       # 4-bit NGPC colour -> 8-bit preview
    return (r * 17, g * 17, b * 17)

# ---------------------------------------------------------------- stages
# segment: (length, curve, slope, scenery, fans)
#   curve  -9..9  (|curve| >= 7 is a hairpin)
#   slope  height change per 100 units (+ up)
STAGES = [
    dict(name="OUTBACK", sub="CENTRAL AUSTRALIA",
         surface="sand", grip=0.78,
         grad=[(4, 7, 13), (8, 11, 15), (15, 13, 10)],
         horizon="mesa", hpal=[(9, 3, 2), (12, 6, 3), (14, 9, 6)],
         road=[(12, 7, 4), (13, 8, 5)], verge=(10, 5, 3),
         ground=[(13, 6, 3), (12, 5, 3)],
         scenery=["gum", "spinifex", "mound", "sign"],
         segs=[(1200, 0, 0, 1, 0), (900, 2, 6, 1, 0), (700, 0, -6, 1, 0),
               (800, -5, 0, 1, 1), (1000, 0, 10, 1, 0), (600, 0, -10, 1, 0),
               (700, 7, 0, 1, 1), (1200, 0, 3, 1, 0), (900, -3, -3, 1, 0),
               (700, 0, 12, 1, 0), (700, 0, -12, 1, 0), (800, 5, 0, 1, 1),
               (1000, 0, 0, 1, 0), (600, -8, 0, 1, 1), (1500, 0, 4, 1, 1)]),
    dict(name="MILFORD", sub="FIORDLAND, NZ",
         surface="gravel", grip=0.85,
         grad=[(6, 8, 11), (9, 11, 13), (13, 14, 14)],
         horizon="fiord", hpal=[(3, 5, 5), (6, 8, 9), (14, 15, 15)],
         road=[(9, 9, 8), (10, 10, 9)], verge=(6, 6, 5),
         ground=[(3, 7, 3), (2, 6, 2)],
         scenery=["beech", "fern", "fern", "rockface"],
         segs=[(1000, 0, 2, 1, 0), (700, -3, 8, 1, 0), (600, 4, 8, 1, 1),
               (500, 0, 0, 1, 0), (500, -7, 4, 1, 1), (800, 0, -6, 1, 0),
               (700, 5, -8, 1, 0), (900, 0, 0, 1, 1), (500, 8, 6, 1, 1),
               (600, -8, 6, 1, 1), (900, 0, -10, 1, 0), (800, 3, -4, 1, 0),
               (700, -4, 0, 1, 0), (1200, 0, 0, 1, 1)]),
    dict(name="ANTARCTICA", sub="ROSS ICE SHELF",
         surface="snow", grip=0.68,
         grad=[(3, 5, 10), (8, 10, 14), (14, 13, 13)],
         horizon="ice", hpal=[(8, 10, 13), (11, 13, 15), (15, 15, 15)],
         road=[(12, 13, 14), (13, 14, 15)], verge=(9, 11, 13),
         ground=[(15, 15, 15), (14, 15, 15)],
         scenery=["pole", "pole", "ridge", "penguin"],
         segs=[(1400, 0, 0, 1, 0), (1000, 3, 4, 1, 0), (800, 0, -4, 1, 0),
               (700, -6, 0, 1, 1), (1200, 0, 0, 1, 0), (600, 6, 8, 1, 0),
               (600, 0, -8, 1, 0), (900, -4, 0, 1, 1), (700, 7, 0, 1, 1),
               (1600, 0, 2, 1, 0), (800, -3, -2, 1, 0), (1200, 0, 0, 1, 1)]),
]

# gearbox: 5 gears. rpm = speed * ratio; 5th tops out at the redline at
# the car's top speed. Each gear pulls hardest mid-range; lower gears pull
# harder overall. Auto shifts up near the redline and down when the revs
# sag (or under braking); Manual uses the same model on Up/Down.
GEARS = (3.2, 2.2, 1.6, 1.25, 1.0)
REDLINE = 7200
SHIFT_UP = 6800
SHIFT_DOWN = 3000
IDLE = 1000
SHIFT_FRAMES = 6                    # no drive while the clutch is in

def torque(rpm):
    x = (rpm - IDLE) / (REDLINE - IDLE)
    return max(0.25, 0.55 + 0.45 * math.sin(math.pi * min(1.0, max(0.0, x))))

CARS = [  # original designs; stats for the doc and the autopilot
    dict(name="KIWI", kind="hatch", top=5800, acc=34, grip=1.08,
         body=(15, 15, 15), trim=(2, 6, 13), dark=(2, 2, 3)),
    dict(name="DINGO", kind="coupe", top=6600, acc=32, grip=1.05,
         body=(14, 9, 1), trim=(13, 2, 2), dark=(2, 2, 2)),
    dict(name="WOMBAT", kind="ute", top=5450, acc=31, grip=1.13,
         body=(4, 9, 4), trim=(14, 13, 3), dark=(2, 2, 1)),
]

# ---------------------------------------------------------------- track sampling
def build(stage):
    """per-STEP arrays: curve, height, scenery flags, and the pace notes"""
    curve, height, fans, seg_of = [], [], [], []
    h = 0.0
    for si, (ln, cv, sl, sc, fa) in enumerate(stage["segs"]):
        n = ln // STEP
        for k in range(n):
            # ease slope in and out so crests are round, not kinks
            t = (k + 0.5) / n
            ease = math.sin(math.pi * t)
            h += sl * STEP / 100.0 * ease * 4.5
            curve.append(cv)
            height.append(h)
            fans.append(fa)
            seg_of.append(si)
    stage["curve"] = np.array(curve, float)
    stage["height"] = np.array(height, float)
    stage["fans"] = np.array(fans, int)
    stage["seg_of"] = np.array(seg_of, int)
    stage["len"] = len(curve) * STEP
    # pace notes: one per bend, at its start
    notes, z = [], 0
    for (ln, cv, sl, sc, fa) in stage["segs"]:
        if cv != 0:
            a = abs(cv)
            word = "EASY" if a <= 2 else ("" if a <= 4 else ("SHARP" if a == 5 else ("HARD" if a == 6 else "HAIRPIN")))
            side = "RIGHT" if cv > 0 else "LEFT"
            notes.append((z, (word + " " + side).strip(), cv > 0, a))
        z += ln
    stage["notes"] = notes
    # scenery: a deterministic object every ~110 units each side
    rnd = np.random.default_rng(len(stage["name"]) * 7)
    objs = []
    for z in range(300, stage["len"] - 200, 70):
        i = z // STEP
        for side in (-1, 1):
            if rnd.random() < 0.8:
                kind = stage["scenery"][rnd.integers(len(stage["scenery"]))]
                off = side * (ROADW * (1.35 + rnd.random() * 1.3))
                objs.append((z + int(rnd.integers(0, 60)), off, kind))
            if stage["fans"][i] and rnd.random() < 0.6:   # spectators on bends
                off = side * ROADW * (1.18 + rnd.random() * 0.25)
                objs.append((z + 30, off, "fans"))
    stage["objs"] = objs
    return stage

def at(stage, arr, z):
    i = int(z // STEP) % len(stage[arr])
    return stage[arr][i]

def height_at(stage, z):
    zz = z % stage["len"]
    i = int(zz // STEP)
    j = (i + 1) % len(stage["height"])
    f = (zz % STEP) / STEP
    return stage["height"][i] * (1 - f) + stage["height"][j] * f

# ---------------------------------------------------------------- pixel art
def put(img, x, y, c):
    if 0 <= x < img.shape[1] and 0 <= y < img.shape[0]:
        img[y, x] = c

def blank(w, h):
    return np.zeros((h, w, 4), np.uint8)

def rect(a, x0, y0, x1, y1, c):
    a[max(0, y0):y1, max(0, x0):x1] = list(c) + [255]

def tri(a, cx, top, bot, halfw, c):
    for y in range(top, bot):
        w = int(halfw * (y - top + 1) / (bot - top))
        rect(a, cx - w, y, cx + w + 1, y + 1, c)

def scenery_sprite(kind, stage):
    """base size art (the nearest LOD); smaller LODs are made by scaling"""
    if kind == "gum":
        a = blank(32, 48)
        rect(a, 14, 22, 18, 48, rgb(14, 13, 11)); rect(a, 17, 22, 18, 48, rgb(11, 10, 8))
        for (x, y, r) in ((10, 14, 9), (21, 10, 9), (16, 6, 7), (24, 18, 6), (6, 20, 6)):
            for yy in range(y - r, y + r):
                for xx in range(x - r, x + r):
                    if (xx - x) ** 2 + ((yy - y) * 1.3) ** 2 < r * r:
                        put(a, xx, yy, list(rgb(5, 8, 4) if (xx + yy) % 5 else rgb(7, 10, 5)) + [255])
    elif kind == "spinifex":
        a = blank(24, 12)
        for k in range(14):
            x0 = 2 + k * 1.5
            for t in range(10):
                put(a, int(x0 + (k - 7) * t * 0.12), 11 - t, list(rgb(10, 11, 4) if k % 2 else rgb(8, 9, 3)) + [255])
    elif kind == "mound":
        a = blank(14, 26)
        tri(a, 7, 0, 26, 6, rgb(11, 5, 2)); rect(a, 6, 4, 8, 22, rgb(13, 7, 3))
    elif kind == "sign":
        a = blank(18, 30)
        rect(a, 8, 14, 10, 30, rgb(8, 8, 8))
        for y in range(0, 16):                      # yellow diamond
            w = 8 - abs(y - 8)
            rect(a, 9 - w, y, 9 + w + 1, y + 1, rgb(15, 13, 1))
        rect(a, 7, 5, 12, 10, rgb(2, 2, 2))         # a hopping silhouette
        rect(a, 5, 7, 8, 9, rgb(2, 2, 2))
    elif kind == "beech":
        a = blank(30, 56)
        rect(a, 13, 30, 17, 56, rgb(5, 3, 2))
        for k, (y, r) in enumerate(((10, 10), (20, 13), (30, 12), (6, 7))):
            for yy in range(y - r, y + r):
                for xx in range(15 - r - 2, 15 + r + 2):
                    if (xx - 15) ** 2 / 1.5 + (yy - y) ** 2 < r * r:
                        put(a, xx, yy, list(rgb(2, 6, 2) if (xx * 3 + yy) % 7 else rgb(4, 8, 3)) + [255])
    elif kind == "fern":
        a = blank(26, 34)
        rect(a, 12, 14, 14, 34, rgb(4, 3, 2))
        for k in range(8):
            ang = -math.pi + k * math.pi / 7
            for t in range(12):
                put(a, int(13 + math.cos(ang) * t), int(14 + math.sin(ang) * t * 0.6 + t * t * 0.03), list(rgb(3, 9, 3)) + [255])
    elif kind == "rockface":
        a = blank(34, 40)
        tri(a, 17, 0, 40, 17, rgb(5, 6, 6)); tri(a, 13, 8, 40, 9, rgb(7, 8, 8))
        rect(a, 22, 6, 23, 40, rgb(13, 14, 15))     # a thin waterfall
    elif kind == "pole":
        a = blank(6, 30)
        for y in range(30):
            rect(a, 2, y, 4, y + 1, rgb(15, 4, 1) if (y // 4) % 2 == 0 else rgb(15, 15, 15))
        rect(a, 1, 0, 5, 4, rgb(15, 6, 1))
    elif kind == "ridge":
        a = blank(40, 18)
        for x in range(40):
            hgt = int(10 + 6 * math.sin(x * 0.25) + 3 * math.sin(x * 0.7))
            rect(a, x, 18 - hgt, x + 1, 18, rgb(11, 13, 15) if x % 7 else rgb(9, 11, 14))
    elif kind == "penguin":
        a = blank(8, 14)
        rect(a, 2, 2, 6, 14, rgb(1, 1, 2)); rect(a, 3, 5, 5, 13, rgb(15, 15, 15))
        rect(a, 3, 0, 5, 3, rgb(1, 1, 2)); put(a, 4, 3, list(rgb(15, 11, 1)) + [255])
    elif kind == "fans":
        a = blank(30, 22)
        cols = [rgb(15, 2, 2), rgb(2, 6, 15), rgb(15, 13, 1), rgb(15, 15, 15), rgb(2, 12, 4)]
        for k in range(6):
            x = 2 + k * 5
            c = cols[k % len(cols)]
            rect(a, x, 8, x + 4, 18, c)               # body
            rect(a, x + 1, 3, x + 3, 7, rgb(13, 10, 8))   # head
            rect(a, x, 18, x + 1, 22, rgb(2, 2, 3)); rect(a, x + 3, 18, x + 4, 22, rgb(2, 2, 3))
            if k % 2 == 0:
                rect(a, x - 1, 0, x, 8, c)               # waving arm
        rect(a, 0, 0, 2, 3, rgb(15, 2, 2))              # a flag
    else:
        a = blank(8, 8)
    return a

LODS = (1.0, 0.5, 0.25, 0.125)     # the 4 sprite sizes the NGPC will have

def scaled(a, s):
    h, w = a.shape[:2]
    nw, nh = max(1, int(w * s)), max(1, int(h * s))
    return np.array(Image.fromarray(a).resize((nw, nh), Image.NEAREST))

def car_sprite(car, frame):
    """24x16 rear view. frame: 0 straight, 1 lean L, 2 lean R, 3 drift L, 4 drift R"""
    a = blank(24, 16)
    B, T, D = rgb(*car["body"]), rgb(*car["trim"]), rgb(*car["dark"])
    kind = car["kind"]
    yaw = {0: 0, 1: -1, 2: 1, 3: -3, 4: 3}[frame]
    top = 2 if kind != "ute" else 1
    # body block, with a side panel showing when yawed (drift)
    x0, x1 = 3, 21
    rect(a, x0, top + 4, x1, 13, B)
    roof_w = 5 if kind == "coupe" else 6
    rect(a, 12 - roof_w + yaw, top, 12 + roof_w + yaw, top + 5, B)
    rect(a, 12 - roof_w + 1 + yaw, top + 1, 12 + roof_w - 1 + yaw, top + 4, D)   # rear window
    if kind == "ute":
        rect(a, x0, top + 6, x1, top + 8, D)                # tray edge
    if kind == "coupe":
        rect(a, 2, top + 3, 22, top + 4, T)                 # wing
    rect(a, x0, 9, x1, 10, T)                               # livery stripe
    rect(a, 4, 10, 7, 12, rgb(15, 2, 2)); rect(a, 17, 10, 20, 12, rgb(15, 2, 2))  # tail lights
    if yaw:                                                 # side of the car swings into view
        side = x1 if yaw > 0 else x0 - abs(yaw)
        rect(a, side, top + 5, side + abs(yaw), 13, T)
    # wheels
    rect(a, 1, 11, 5, 16, D); rect(a, 19, 11, 23, 16, D)
    if frame in (3, 4):                                     # drift: shear the body sideways
        sh = blank(24, 16)
        for y in range(16):
            off = int(round(yaw * (12 - y) / 11.0))
            for x in range(24):
                if 0 <= x - off < 24:
                    sh[y, x] = a[y, x - off]
        a = sh
    if frame in (3, 4):                                     # dust / spray puff
        for k in range(6):
            put(a, (1 if frame == 4 else 21) + k % 3, 13 + k // 3, list(rgb(13, 12, 10)) + [180])
    return a

# ---------------------------------------------------------------- horizon
def horizon_layer(stage):
    """256-wide silhouette, 0 = see-through, 1-3 palette"""
    hh = 40
    idx = np.zeros((hh, 256), np.uint8)
    rnd = np.random.default_rng(3)
    kind = stage["horizon"]
    if kind == "mesa":
        x = 0
        while x < 256:
            w = int(rnd.integers(18, 50)); ht = int(rnd.integers(6, 16)); gap = int(rnd.integers(10, 40))
            for k in range(w):
                slope = min(k, w - 1 - k)
                hk = min(ht, slope * 2 + 2)
                idx[hh - hk:hh, (x + k) % 256] = 1 if hk >= ht - 1 else 2
                if hk >= ht - 1:
                    idx[hh - hk, (x + k) % 256] = 3
            x += w + gap
        idx[hh - 3:hh, :][idx[hh - 3:hh, :] == 0] = 2
    elif kind == "fiord":
        for x in range(256):
            v = 28 + 9 * math.sin(x * 0.07) + 6 * math.sin(x * 0.19 + 1) + 4 * math.sin(x * 0.43)
            spike = 10 * max(0, 1 - abs(((x - 120) % 256) - 0) / 14)     # a Mitre-ish peak
            hk = int(min(hh, v + spike))
            idx[hh - hk:hh, x] = 1
            cap = int(4 + 3 * math.sin(x * 0.3))
            if hk > 28:
                idx[hh - hk:hh - hk + cap, x] = 3
        for wx in (40, 41, 170, 171):                              # waterfalls
            idx[hh - 22:hh, wx][idx[hh - 22:hh, wx] == 1] = 3
        idx[hh - 4:hh, :] = 2
    elif kind == "ice":
        for x in range(256):
            v = 8 + 6 * max(0, math.sin(x * 0.05)) ** 3 * 3 + 2 * math.sin(x * 0.3)
            hk = int(min(hh, v))
            idx[hh - hk:hh, x] = 2
            if hk > 10:
                idx[hh - hk:hh - hk + 2, x] = 3
        idx[hh - 3:hh, :] = 3
    return idx

# ---------------------------------------------------------------- renderer
def gradient(stage, horizon_y):
    g = stage["grad"]
    out = np.zeros((H, 3), np.uint8)
    for y in range(H):
        t = min(1.0, max(0.0, y / max(1, horizon_y)))
        if t < 0.5:
            a, b, f = g[0], g[1], t * 2
        else:
            a, b, f = g[1], g[2], (t - 0.5) * 2
        out[y] = [int(round(p + (q - p) * f)) * 17 for p, q in zip(a, b)]
    return out

SPR_CACHE = {}

def render(stage, camz, px, car, frame, note, speed, t_race, hz_layer, rpm=0, gear=0, shifting=0):
    img = np.zeros((H, W, 3), np.uint8)
    cam_h = height_at(stage, camz + 180) + CAMH
    # pitch: look along the road ~1000 ahead, so climbing tilts the view up
    look = height_at(stage, camz + 900) - height_at(stage, camz + 180)
    hz = int(HZ - look * 0.06)
    hz = max(30, min(72, hz))
    sky = gradient(stage, hz)
    img[:, :] = sky[:, None, :]
    # horizon silhouette sits on the horizon line, scrolled by curves
    hp = [rgb(*c) for c in stage["hpal"]]
    sx = int(stage.get("_skyx", 0)) % 256
    lay = hz_layer
    hh = lay.shape[0]
    for y in range(hh):
        sy = hz - hh + y
        if 0 <= sy < H:
            row = np.roll(lay[y], -sx)[:W]
            for c in (1, 2, 3):
                img[sy, row == c] = hp[c - 1]
    # road: samples near to far, each fills lines above the last (crest clip)
    clip = H
    x = 0.0; dx = 0.0
    camx = px * ROADW / 256.0
    samples = []
    z = 60.0
    zs = []
    while z < ZFAR and clip > 0:
        dz = 6.0 + z * 0.035          # fine near the car, coarse far away
        wz = camz + z
        cv = at(stage, "curve", wz)
        dx += cv * 1.375e-4 * dz      # dx: slope of the road, per unit
        x += dx * dz
        hgt = height_at(stage, wz)
        y = int(hz + (cam_h - hgt) * F / z)
        cx = 80 + (x - camx) * F / z
        hw = ROADW * F / z
        band = int(wz // 160) % 2
        top = max(0, y)
        if top < clip:
            ground = rgb(*stage["ground"][band])
            road = rgb(*stage["road"][band])
            verge = rgb(*stage["verge"])
            for yy in range(top, clip):
                if yy >= H: continue
                img[yy, :] = ground
                l = int(cx - hw); r = int(cx + hw)
                vw = max(1, int(hw * 0.14))
                img[yy, max(0, l - vw):max(0, min(W, l))] = verge
                img[yy, max(0, min(W, r)):max(0, min(W, r + vw))] = verge
                img[yy, max(0, l):max(0, min(W, r))] = road
            clip = top
        samples.append((z, y, cx, F / z, clip))
        zs.append(z)
        z += dz
    # scenery, far to near, hidden behind crests
    lz = camz % stage["len"]
    vis = []
    for (oz, off, kind) in stage["objs"]:
        dz = (oz - lz) % stage["len"]
        if dz < 140 or dz > 3200:
            continue
        k = int(np.searchsorted(zs, dz))
        if k >= len(samples):
            continue
        z_s, y_s, cx_s, sc, clip_s = samples[k]
        if y_s > clip_s + 2:          # behind a crest
            continue
        vis.append((dz, kind, off, y_s, cx_s, sc))
    vis.sort(key=lambda v: -v[0])
    for dz, kind, off, y_s, cx_s, sc in vis:
        key = (stage["name"], kind)
        if key not in SPR_CACHE:
            SPR_CACHE[key] = scenery_sprite(kind, stage)
        base = SPR_CACHE[key]
        want = sc * 2.6                 # world scale -> sprite scale
        lod = min(LODS, key=lambda l: abs(l - want))
        if want < 0.09:
            continue
        spr = scaled(base, lod)
        sxp = int(cx_s + off * sc - spr.shape[1] / 2)
        syp = int(y_s - spr.shape[0])
        blit(img, spr, sxp, syp)
    # the car
    blit(img, car_sprite(car, frame), 68, 118)
    # HUD
    pil = Image.fromarray(img)
    d = ImageDraw.Draw(pil)
    font = ImageFont.load_default()
    tt = t_race
    d.text((2, 1), "%d:%04.1f" % (tt // 60, tt % 60), fill=(255, 255, 255), font=font)
    # bottom HUD: tach bar (6 sprites), gear (1), speed (3) + KM/H (4)
    d.rectangle((0, 138, 159, 151), fill=(10, 10, 20))
    segs = 12
    lit = int(rpm / REDLINE * segs + 0.5)
    for k in range(segs):
        x0 = 3 + k * 4
        col = (60, 200, 60) if k < 8 else ((240, 210, 40) if k < 10 else (240, 50, 40))
        if k >= lit:
            col = tuple(c // 5 for c in col)
        hgt = 3 + k // 3                     # rising bar, like a tach sweep
        d.rectangle((x0, 148 - hgt, x0 + 2, 148), fill=col)
    if rpm >= SHIFT_UP and (int(t_race * 10) % 2 == 0):
        d.rectangle((3, 140, 49, 141), fill=(240, 50, 40))   # shift light
    d.rectangle((56, 139, 68, 150), fill=(40, 40, 60))
    d.text((60, 139), "N" if shifting else str(gear + 1), fill=(255, 220, 40), font=font)
    d.text((72, 140), "A", fill=(150, 150, 170), font=font)  # AUTO / M
    d.text((104, 140), "%3d" % int(speed / 32), fill=(255, 255, 255), font=font)   # top ~190 km/h
    d.text((126, 140), "KM/H", fill=(200, 200, 200), font=font)
    if note:
        text, right, dist = note
        bw = 120
        d.rectangle((80 - bw // 2, 16, 80 + bw // 2, 40), fill=(10, 10, 20))
        d.text((80 - len(text) * 3, 18), text, fill=(255, 220, 40), font=font)
        if dist >= 50:
            d.text((80 - 12, 29), "%d M" % dist, fill=(255, 255, 255), font=font)
        draw_arrow(d, 80 + (44 if right else -44), 28, right)
    return np.array(pil)

def draw_arrow(d, cx, cy, right):
    s = 1 if right else -1
    d.polygon([(cx - 6 * s, cy - 2), (cx + 1 * s, cy - 2), (cx + 1 * s, cy - 6),
               (cx + 7 * s, cy), (cx + 1 * s, cy + 6), (cx + 1 * s, cy + 2), (cx - 6 * s, cy + 2)],
              fill=(255, 220, 40))

def blit(img, spr, x, y):
    h, w = spr.shape[:2]
    for yy in range(h):
        sy = y + yy
        if sy < 0 or sy >= H:
            continue
        row = spr[yy]
        for xx in range(w):
            if row[xx, 3] > 100:
                sx = x + xx
                if 0 <= sx < W:
                    img[sy, sx] = row[xx, :3]

# ---------------------------------------------------------------- the run
def run(stage, car, seconds=40, every=2):
    """autopilot time trial: brake for bends from the pace notes, let the
    rear slide on loose surfaces, counter-steer, and power out"""
    frames = []
    camz, px, speed, slip, skyx = 0.0, 0.0, 0.0, 0.0, 0.0
    gear, shifting = 0, 0
    r5 = REDLINE / car["top"]                       # 5th: redline at top speed
    hz_layer = horizon_layer(stage)
    notes = stage["notes"]
    grip = stage["grip"] * car["grip"]
    t = 0.0
    for f in range(int(seconds * 60)):
        cv = at(stage, "curve", camz + 180)
        # look ahead: the next bend within 1000 sets a target speed
        target = car["top"]
        nxt = None
        for (nz, text, right, a) in notes:
            d = (nz - (camz + 180)) % stage["len"]
            if d < 1000:
                if nxt is None or d < nxt[2]:
                    nxt = (text, right, d)
                safe = car["top"] * (1.0 - a * 0.075) * (0.75 + grip * 0.25)
                if d < 600:
                    target = min(target, safe)
        if abs(cv) > 0:
            target = min(target, car["top"] * (1.0 - abs(cv) * 0.075) * (0.75 + grip * 0.25))
        rpm = max(IDLE, speed * r5 * GEARS[gear])
        braking = speed > target
        if shifting:
            shifting -= 1
        elif not braking:
            # A: drive through the gearbox
            pull = torque(rpm) * (GEARS[gear] / GEARS[-1]) ** 0.5
            speed += car["acc"] * 0.5 * pull * 0.8
        if braking:
            speed -= max(8, (speed - target) * 0.05)       # B: brake
        # rev limiter in each gear, and the car's top speed
        speed = max(0.0, min(car["top"], speed, REDLINE / (r5 * GEARS[gear]) + 4))
        rpm = max(IDLE, speed * r5 * GEARS[gear])
        # automatic: up near the redline, down when the revs sag
        if not shifting:
            if rpm >= SHIFT_UP and gear < len(GEARS) - 1 and not braking:
                gear += 1; shifting = SHIFT_FRAMES
            elif gear > 0 and (rpm < SHIFT_DOWN or
                               (braking and speed * r5 * GEARS[gear - 1] < SHIFT_UP - 600)):
                gear -= 1; shifting = SHIFT_FRAMES // 2   # heel-and-toe on the brakes
        rpm = max(IDLE, speed * r5 * GEARS[gear])
        # drift: corner load beyond the grip slides the rear out
        load = abs(cv) * speed / 6000.0
        over = max(0.0, load - grip * 4.2)
        slip += (over * 1.2 - slip) * 0.08
        if abs(cv) == 0:
            slip *= 0.9
        # lateral: corners push out, the autopilot steers to the inside line
        push = cv * speed / 4096.0 * (1.0 + slip * 0.6)
        want = cv * 22.0
        steer = max(-16, min(16, (want - px) * 0.25 + push))
        px += steer - push
        px = max(-230, min(230, px))
        camz += speed / 512.0
        skyx += cv * speed / 40000.0
        stage["_skyx"] = skyx
        t = f / 60.0
        if f % every == 0:
            if slip > 0.35:
                frame = 4 if cv > 0 else 3
            elif abs(steer) > 6:
                frame = 2 if steer > 0 else 1
            else:
                frame = 0
            note = None
            if nxt:
                text, right, d = nxt
                m = int(d * M_PER_UNIT)
                # flash at 100 M and 50 M (shown 30 M each), steady inside 30 M
                if 70 <= m <= 100 or 35 <= m <= 50 or m < 20:
                    if not (35 <= m <= 50) or (f // 6) % 2 == 0:
                        note = (text, right, 100 if m > 60 else (50 if m > 25 else m))
            frames.append(render(stage, camz, px, car, frame, note, speed, t, hz_layer, rpm, gear, shifting))
    return frames

def save_gif(frames, path, scale=2, every=2):
    ims = [Image.fromarray(f).resize((W * scale, H * scale), Image.NEAREST) for f in frames]
    ims[0].save(path, save_all=True, append_images=ims[1:], duration=int(1000 / 60 * every), loop=0, optimize=False)

def sheets():
    # cars
    sheet = Image.new("RGB", (5 * 28 + 4, len(CARS) * 22 + 4), (40, 40, 48))
    for ci, car in enumerate(CARS):
        for fr in range(5):
            sheet.paste(Image.fromarray(car_sprite(car, fr)), (4 + fr * 28, 4 + ci * 22), Image.fromarray(car_sprite(car, fr)))
    sheet.resize((sheet.width * 4, sheet.height * 4), Image.NEAREST).save(os.path.join(OUT, "cars.png"))
    # scenery at its 4 LODs
    kinds = [("OUTBACK", k) for k in ("gum", "spinifex", "mound", "sign")] + \
            [("MILFORD", k) for k in ("beech", "fern", "rockface", "fans")] + \
            [("ANTARCTICA", k) for k in ("pole", "ridge", "penguin")]
    sheet = Image.new("RGB", (len(kinds) * 62 + 4, 130), (40, 40, 48))
    for i, (_, k) in enumerate(kinds):
        base = scenery_sprite(k, None)
        y = 4
        for l in LODS:
            s = scaled(base, l)
            im = Image.fromarray(s)
            sheet.paste(im, (4 + i * 62, y), im)
            y += s.shape[0] + 3
    sheet.resize((sheet.width * 2, sheet.height * 2), Image.NEAREST).save(os.path.join(OUT, "scenery.png"))

def main():
    os.makedirs(OUT, exist_ok=True)
    sheets()
    stills = []
    for si, st in enumerate(STAGES):
        build(st)
        car = CARS[si]
        frames = run(st, car, seconds=36, every=3)
        save_gif(frames, os.path.join(OUT, "stage%d.gif" % (si + 1)), every=3)
        picks = [frames[len(frames) * k // 6] for k in (1, 2, 3, 4)]
        for k, p in enumerate(picks):
            Image.fromarray(p).resize((W * 2, H * 2), Image.NEAREST).save(os.path.join(OUT, "stage%d_%d.png" % (si + 1, k)))
        stills.append(picks)
        print("%-11s %5d units, %d bends, %d objects, notes: %s" % (
            st["name"], st["len"], len(st["notes"]), len(st["objs"]),
            ", ".join(n[1] for n in st["notes"][:6])))
    # contact sheet: 3 stages x 4 stills
    cs = Image.new("RGB", (4 * (W + 4) + 4, 3 * (H + 4) + 4), (30, 30, 30))
    for r, picks in enumerate(stills):
        for c, p in enumerate(picks):
            cs.paste(Image.fromarray(p), (4 + c * (W + 4), 4 + r * (H + 4)))
    cs.resize((cs.width * 2, cs.height * 2), Image.NEAREST).save(os.path.join(OUT, "contact.png"))

if __name__ == "__main__":
    main()
