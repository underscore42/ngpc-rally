#!/usr/bin/env python3
"""
mkrally.py - bake Southern Cross Rally's data for the NGPC from the prototype.

Reads ../design/proto/rally.py (stages, horizons, art) and writes
src/rally_data.c and src/rally_data.h:

  road texture   256 wide, rows 0..99 = road at virtual depth r = row+1
                 (half width r*166>>8), colour 1 road, 2 ground, 3 verge;
                 rows 100..103 see-through (sky / blank)
  plane-1 rows   map rows 14 (time), 15-17 (pace-note box), 18-19 (bottom
                 HUD) are free for the HUD, selected per line by the ISR
  stages         segment curves, a height per 40 units, pace notes,
                 roadside objects, colours, sky gradient, horizon tiles+map
  scenery        per stage: 3-4 kinds + fans, each at 4 LODs as lists of
                 non-empty 8x8 parts (dx, dy, tile)
  cars           3 cars x 5 frames x 6 tiles (24x16)
  ui tiles       a 5x7 box font (black background), arrows, tach segments,
                 start lights, stat bars

Tile layout (see the header it writes): BIOS font 0-127, road, then the
largest horizon, then scenery (largest stage), then the selected car, then
the UI tiles. Everything that differs by stage or car loads into the same
range, so the budget is the worst case, not the sum.
"""
import os, sys, math
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "design", "proto"))
import rally as R

SRC = os.path.join(HERE, "..", "src")
NF = 100                      # virtual depth rows (flat dy 1..100)
ROW_BLANK = 100               # rows 100..103 see-through
TILE_BASE = 128

def word(px):
    w = 0
    for c in px:
        w = (w << 2) | int(c)
    return w

def tiles_from(idx):
    """8x8 tiles of an index image (h, w multiple of 8) -> list of 8-word tiles"""
    out = []
    h, w = idx.shape
    for ty in range(h // 8):
        for tx in range(w // 8):
            out.append([word(idx[ty * 8 + r, tx * 8:tx * 8 + 8]) for r in range(8)])
    return out

def dedupe(idx, base, table, index):
    """map an index image's tiles into a shared table, returns tile numbers"""
    h, w = idx.shape
    nums = []
    for ty in range(h // 8):
        row = []
        for tx in range(w // 8):
            t = tuple(word(idx[ty * 8 + r, tx * 8:tx * 8 + 8]) for r in range(8))
            if t not in index:
                index[t] = len(table)
                table.append(t)
            row.append(base + index[t])
        nums.append(row)
    return nums

def c4(t):
    return "RGB(%d,%d,%d)" % tuple(t)

# ------------------------------------------------------------------ road
tex = np.zeros((104, 256), np.uint8)
for r in range(1, NF + 1):
    hw = (r * 166) >> 8
    vw = max(1, int(hw * 0.14 + 0.5))
    y = r - 1
    for x in range(256):
        d = abs(x - 128 + 0.5)
        if d < hw:
            tex[y, x] = 1
        elif d < hw + vw:
            tex[y, x] = 3
        else:
            tex[y, x] = 2
road_table, road_index = [], {}
road_rows = dedupe(tex, TILE_BASE, road_table, road_index)      # 13 rows
N_ROAD = len(road_table)

# ------------------------------------------------------------------ stages
# ---- stage length -------------------------------------------------------
# The proto's stages are ~1.2 km (~20 s). A time trial wants about a minute,
# so each keeps its hand-made opening and gets a seeded, shaped tail: bends
# alternate, hairpins come in pairs, climbs pay back their descents so the
# height table stays in range, and it ends on a straight to the finish.
def extend(st, seed, target=44000):
    rng = np.random.default_rng(seed)
    segs = list(st["segs"][:-1])
    last = st["segs"][-1]
    z = sum(sg[0] for sg in segs)
    h = 0.0
    for sg in segs:
        h += sg[2] * sg[0] / 40.0 * 0.4 * 4.5 * 2 / math.pi
    side = 1
    while z < target - 1500:
        straight = rng.random() < 0.4
        ln = int(rng.choice([500, 600, 700, 800, 900, 1000, 1200]))
        if straight:
            cv = 0
        else:
            a = int(rng.choice([1, 2, 3, 3, 4, 4, 5, 5, 6, 7, 8]))
            side = -side if rng.random() < 0.7 else side
            cv = a * side
            if a >= 7:
                ln = int(rng.choice([400, 500, 600]))
        # slope: drift back toward the middle of the range
        sl = int(rng.integers(-12, 13))
        if h > 420: sl = -abs(sl)
        if h < 40: sl = abs(sl)
        if abs(cv) >= 7: sl = int(sl / 3)
        h += sl * ln / 40.0 * 0.4 * 4.5 * 2 / math.pi
        fans = 1 if (abs(cv) >= 5 or (cv and rng.random() < 0.25)) else 0
        segs.append((ln, cv, sl, 1, fans))
        if abs(cv) >= 7 and rng.random() < 0.6:          # the hairpin pair
            side = -side
            ln2 = int(rng.choice([400, 500]))
            segs.append((ln2, int(rng.choice([7, 8])) * side, 0, 1, 1))
            z += ln2
        z += ln
    segs.append((max(1200, last[0]), 0, 0, 1, 1))           # flat out to the line
    st["segs"] = segs

for i, st in enumerate(R.STAGES):
    extend(st, 1000 + i * 17)
for st in R.STAGES:
    R.build(st)

# horizons: 40 px tall silhouettes on scroll plane 2, map rows 0-4
SKY_BASE = TILE_BASE + N_ROAD
skies = []
for st in R.STAGES:
    lay = R.horizon_layer(st)                       # 40 x 256, 0..3
    img = np.zeros((40, 256), np.uint8)
    img[:, :] = lay
    table, index = [], {}
    rows = dedupe(img, SKY_BASE, table, index)
    skies.append((table, rows))
MAX_SKY = max(len(s[0]) for s in skies)

# ------------------------------------------------------------------ scenery
SCEN_BASE = SKY_BASE + MAX_SKY
# kinds per stage: (name, sprite palette 1..3)
KINDS = {
    "OUTBACK":    [("gum", 1), ("spinifex", 1), ("mound", 2), ("sign", 2)],
    "MILFORD":    [("beech", 1), ("fern", 1), ("rockface", 2), ("beech", 1)],
    "ANTARCTICA": [("pole", 1), ("penguin", 1), ("ridge", 2), ("pole", 1)],
}
# sprite palettes per stage: 1 = scenery A, 2 = scenery B (3 colours each);
# palette 3 = fans / lights (fixed: red, green, white)
SPAL = {
    "OUTBACK":    [[(4, 7, 3), (7, 10, 5), (13, 12, 10)], [(11, 5, 2), (15, 13, 1), (1, 1, 1)]],
    "MILFORD":    [[(1, 5, 2), (3, 8, 3), (5, 3, 2)], [(5, 6, 6), (8, 9, 9), (13, 14, 15)]],
    "ANTARCTICA": [[(15, 4, 1), (15, 15, 15), (2, 2, 3)], [(9, 11, 14), (11, 13, 15), (13, 14, 15)]],
}
PAL3 = [(14, 2, 2), (2, 11, 3), (15, 15, 15)]          # fans + lights
LOD_W = [(16, 32), (8, 16), (4, 8), (2, 4)]             # art box per LOD

def quantise(rgba, pal):
    """rgba art -> indices 0..3 against a 3-colour palette (8-bit compare)"""
    h, w = rgba.shape[:2]
    out = np.zeros((h, w), np.uint8)
    p = np.array([[c * 17 for c in col] for col in pal], float)
    for y in range(h):
        for x in range(w):
            if rgba[y, x, 3] > 100:
                d = ((p - rgba[y, x, :3].astype(float)) ** 2).sum(1)
                out[y, x] = 1 + int(d.argmin())
    return out

def fit(rgba, bw, bh):
    """scale art (nearest) to fit a bw x bh box, bottom-centred"""
    from PIL import Image
    h, w = rgba.shape[:2]
    s = min(bw / w, bh / h)
    nw, nh = max(1, int(round(w * s))), max(1, int(round(h * s)))
    im = np.array(Image.fromarray(rgba).resize((nw, nh), Image.NEAREST))
    box = np.zeros((bh, bw, 4), np.uint8)
    x0 = (bw - nw) // 2
    box[bh - nh:bh, x0:x0 + nw] = im
    return box

def parts_of(idx, base, table, index, ax, ay):
    """non-empty 8x8 parts of an index image padded to 8s; offsets are from
    the anchor (bottom-centre) -> list of (dx, dy, tile)"""
    h, w = idx.shape
    H8, W8 = (h + 7) // 8 * 8, (w + 7) // 8 * 8
    pad = np.zeros((H8, W8), np.uint8)
    pad[H8 - h:H8, (W8 - w) // 2:(W8 - w) // 2 + w] = idx
    parts = []
    for ty in range(H8 // 8):
        for tx in range(W8 // 8):
            blk = pad[ty * 8:ty * 8 + 8, tx * 8:tx * 8 + 8]
            if not blk.any():
                continue
            t = tuple(word(blk[r]) for r in range(8))
            if t not in index:
                index[t] = len(table)
                table.append(t)
            parts.append((tx * 8 - W8 // 2, ty * 8 - H8, base + index[t]))
    return parts

scen = []          # per stage: (tiles, parts[kind][lod], pal of kind)
for st in R.STAGES:
    table, index = [], {}
    kinds = KINDS[st["name"]] + [("fans", 3)]
    allparts = []
    for name, pal in kinds:
        art = R.scenery_sprite(name, st)
        palc = PAL3 if pal == 3 else SPAL[st["name"]][pal - 1]
        lods = []
        for (bw, bh) in LOD_W:
            idx = quantise(fit(art, bw, bh), palc)
            lods.append(parts_of(idx, SCEN_BASE, table, index, 0, 0))
        allparts.append((lods, pal))
    scen.append((table, allparts))
MAX_SCEN = max(len(s[0]) for s in scen)

# ------------------------------------------------------------------ cars
CAR_BASE = SCEN_BASE + MAX_SCEN
cars = []
for car in R.CARS:
    table = []
    pal = [car["body"], car["trim"], car["dark"]]
    for fr in range(5):
        art = R.car_sprite(car, fr)
        art[..., 3] = np.where(art[..., 3] > 200, 255, 0)
        idx = quantise(art, pal)                      # 16 x 24
        table += tiles_from(idx)                      # 6 tiles, row-major 3x2
    # far sizes for the ghost: 16x8 (2 tiles), 8x4 and 4x2 (1 tile each),
    # bottom-centred in their 8x8 cells
    from PIL import Image
    art = R.car_sprite(car, 0)
    art[..., 3] = np.where(art[..., 3] > 200, 255, 0)
    for (w, h, cells) in ((16, 8, 2), (8, 4, 1), (4, 2, 1)):
        small = np.array(Image.fromarray(art).resize((w, h), Image.NEAREST))
        box = np.zeros((8, cells * 8, 4), np.uint8)
        x0 = (cells * 8 - w) // 2
        box[8 - h:8, x0:x0 + w] = small
        table += tiles_from(quantise(box, pal))
    cars.append(table)
N_CAR = 34                    # 5 frames x 6, then ghost sizes 2 + 1 + 1

# ------------------------------------------------------------------ UI tiles
UI_BASE = CAR_BASE + N_CAR
FONT5 = {   # 5x7 glyphs, '#' = ink
 '0': ["###", "#.#", "#.#", "#.#", "#.#", "#.#", "###"],
 '1': [".#.", "##.", ".#.", ".#.", ".#.", ".#.", "###"],
 '2': ["###", "..#", "..#", "###", "#..", "#..", "###"],
 '3': ["###", "..#", "..#", "###", "..#", "..#", "###"],
 '4': ["#.#", "#.#", "#.#", "###", "..#", "..#", "..#"],
 '5': ["###", "#..", "#..", "###", "..#", "..#", "###"],
 '6': ["###", "#..", "#..", "###", "#.#", "#.#", "###"],
 '7': ["###", "..#", "..#", ".#.", ".#.", ".#.", ".#."],
 '8': ["###", "#.#", "#.#", "###", "#.#", "#.#", "###"],
 '9': ["###", "#.#", "#.#", "###", "..#", "..#", "###"],
 'A': [".#.", "#.#", "#.#", "###", "#.#", "#.#", "#.#"],
 'D': ["##.", "#.#", "#.#", "#.#", "#.#", "#.#", "##."],
 'E': ["###", "#..", "#..", "##.", "#..", "#..", "###"],
 'F': ["###", "#..", "#..", "##.", "#..", "#..", "#.."],
 'G': ["###", "#..", "#..", "#.#", "#.#", "#.#", "###"],
 'H': ["#.#", "#.#", "#.#", "###", "#.#", "#.#", "#.#"],
 'I': ["###", ".#.", ".#.", ".#.", ".#.", ".#.", "###"],
 'K': ["#.#", "#.#", "##.", "#..", "##.", "#.#", "#.#"],
 'L': ["#..", "#..", "#..", "#..", "#..", "#..", "###"],
 'M': ["#...#", "##.##", "#.#.#", "#...#", "#...#", "#...#", "#...#"],
 'N': ["#..#", "##.#", "##.#", "#.##", "#.##", "#..#", "#..#"],
 'P': ["###", "#.#", "#.#", "###", "#..", "#..", "#.."],
 'R': ["###", "#.#", "#.#", "##.", "#.#", "#.#", "#.#"],
 'S': ["###", "#..", "#..", "###", "..#", "..#", "###"],
 'T': ["###", ".#.", ".#.", ".#.", ".#.", ".#.", ".#."],
 'Y': ["#.#", "#.#", "#.#", ".#.", ".#.", ".#.", ".#."],
 '/': ["..#", "..#", ".#.", ".#.", ".#.", "#..", "#.."],
 ' ': [],
 ':': ["...", ".#.", "...", "...", "...", ".#.", "..."],
 '.': ["...", "...", "...", "...", "...", "...", ".#."],
 '+': ["...", "...", ".#.", "###", ".#.", "...", "..."],
 '-': ["...", "...", "...", "###", "...", "...", "..."],
}
FONT_CHARS = "0123456789ADEFGHIKLMNPRSTY/ :.+-"

def glyph_tile(ch):
    """ink colour 2 on colour 1 (box black)"""
    g = FONT5[ch]
    t = np.ones((8, 8), np.uint8)
    w = len(g[0]) if g else 0
    x0 = (8 - w) // 2
    for y, row in enumerate(g):
        for x, c in enumerate(row):
            if c == '#':
                t[y, x0 + x] = 2
    return [word(t[r]) for r in range(8)]

ui = []
font_at = {}
for ch in FONT_CHARS:
    font_at[ch] = len(ui)
    ui.append(glyph_tile(ch))

# arrows 16x16 (2x2 tiles), ink 2 on black 1: left and right
def arrow(right):
    a = np.ones((16, 16), np.uint8)
    for y in range(16):
        for x in range(16):
            xx = x if right else 15 - x
            if 2 <= y <= 13:
                if xx >= 8 and abs(y - 7.5) <= (15 - xx) * 0.9 + 0.5:
                    a[y, x] = 2
                elif 2 <= xx < 8 and 5 <= y <= 10:
                    a[y, x] = 2
    return a
ARROW_L = len(ui)
for t in tiles_from(arrow(False)):
    ui.append(t)
ARROW_R = len(ui)
for t in tiles_from(arrow(True)):
    ui.append(t)

# tach: 6 tiles of 2 segments each; segment k is 2 px wide, height 3+k//2;
# state 0 none lit, 1 first lit, 2 both lit. lit = colour 3, unlit = 2,
# background = 1 (black)
TACH = len(ui)
for pos in range(6):
    for state in range(3):
        t = np.ones((8, 8), np.uint8)
        for s in range(2):
            k = pos * 2 + s
            h = 3 + k // 2
            col = 3 if s < state else 2
            x0 = 1 + s * 4
            for y in range(8 - h, 8):
                t[y, x0:x0 + 2] = col
        ui.append([word(t[r]) for r in range(8)])

BLACK = font_at[' ']

# start lights (sprites, palette 3: red 1, green 2, white 3)
def light(fill, ring):
    t = np.zeros((8, 8), np.uint8)
    for y in range(8):
        for x in range(8):
            d = (x - 3.5) ** 2 + (y - 3.5) ** 2
            if d <= 12.5:
                t[y, x] = fill if d <= 8 else ring
    return [word(t[r]) for r in range(8)]
LIGHT_RED = len(ui); ui.append(light(1, 3))
LIGHT_GREEN = len(ui); ui.append(light(2, 3))
LIGHT_OFF = len(ui); ui.append(light(0, 3))
# menu stat bars (plane 1, palette with colour 3 = lit, 1 = dim)
BAR_FULL = len(ui); ui.append([0, 0, 0x3FFC, 0x3FFC, 0x3FFC, 0x3FFC, 0, 0])
BAR_EMPTY = len(ui); ui.append([0, 0, 0x1554, 0x1554, 0x1554, 0x1554, 0, 0])

# stage progress bar: 6 tiles, 48 px; tile k shows n px filled (colour 2)
# over the track (colour 1); the 'tick' set adds a split mark (colour 3) on
# the tile's left column - splits sit at 1/3 and 2/3 = tiles 2 and 4
PROG = len(ui)
for tick in (0, 1):
    for n in range(9):
        t = np.zeros((8, 8), np.uint8)
        t[3:6, :] = 1
        t[3:6, :n] = 2
        if tick:
            t[1:7, 0] = 3
        ui.append([word(t[r]) for r in range(8)])
N_UI = len(ui)
TOP = UI_BASE + N_UI
assert TOP <= 512, "tiles %d > 512" % TOP

# ------------------------------------------------------------------ write C
H = ["/* GENERATED by tools/mkrally.py - do not hand edit */",
     "#ifndef RALLY_DATA_H", "#define RALLY_DATA_H", '#include "ngpc.h"', "",
     "#define TILE_BASE   %d" % TILE_BASE,
     "#define N_ROAD      %d" % N_ROAD,
     "#define SKY_BASE    %d" % SKY_BASE,
     "#define MAX_SKY     %d" % MAX_SKY,
     "#define SCEN_BASE   %d" % SCEN_BASE,
     "#define MAX_SCEN    %d" % MAX_SCEN,
     "#define CAR_BASE    %d" % CAR_BASE,
     "#define N_CAR_TILES %d" % N_CAR,
     "#define UI_BASE     %d" % UI_BASE,
     "#define N_UI        %d" % N_UI,
     "#define TILES_TOP   %d   /* of 512 */" % TOP, "",
     "#define NFLOOR      %d   /* virtual depth rows */" % NF,
     "#define ROW_BLANK   %d" % ROW_BLANK,
     "#define ROAD_MAP_ROWS %d" % len(road_rows),
     "#define STEP        %d   /* height table spacing */" % R.STEP,
     "#define CAMH        %d" % R.CAMH, "",
     "/* ui tiles (add UI_BASE) */",
     "#define T_FONT0     (UI_BASE + %d)   /* glyphs: \"%s\" */" % (0, FONT_CHARS),
     "#define T_ARROW_L   (UI_BASE + %d)   /* 2x2 */" % ARROW_L,
     "#define T_ARROW_R   (UI_BASE + %d)" % ARROW_R,
     "#define T_TACH      (UI_BASE + %d)   /* pos*3 + state */" % TACH,
     "#define T_BLACK     (UI_BASE + %d)" % BLACK,
     "#define T_LIGHT_RED   (UI_BASE + %d)" % LIGHT_RED,
     "#define T_LIGHT_GREEN (UI_BASE + %d)" % LIGHT_GREEN,
     "#define T_LIGHT_OFF   (UI_BASE + %d)" % LIGHT_OFF,
     "#define T_BAR       (UI_BASE + %d)   /* full, empty */" % BAR_FULL,
     "#define T_PROG      (UI_BASE + %d)   /* 0-8 px filled; +9 with split tick */" % PROG,
     "#define FONT_CHARS  \"%s\"" % FONT_CHARS, "",
     "typedef struct { s8 dx, dy; u16 tile; } PART;",
     "typedef struct { u8 first, n; } PARTS;          /* into a stage's parts */",
     "#define N_KINDS 5                              /* 4 scenery + fans */",
     "#define KIND_FANS 4",
     "typedef struct {",
     "    const char *name, *sub;",
     "    u16 len;                 /* stage length, units (10 units = 1 m) */",
     "    u8  n_segs;",
     "    const u16 *seg_len;",
     "    const s8  *seg_curve;",
     "    u16 n_h;",
     "    const s16 *height;       /* one per STEP units */",
     "    u8  n_notes;",
     "    const u16 *note_z;",
     "    const u8  *note_code;    /* bit7 right, bits 0-2: 0 plain 1 EASY 2 SHARP 3 HARD 4 HAIRPIN */",
     "    u16 n_objs;",
     "    const u16 *obj_z;",
     "    const s16 *obj_x;        /* x 256 = road half width */",
     "    const u8  *obj_kind;",
     "    u16 road_a, road_b, ground_a, ground_b, verge;",
     "    u8  grip;                /* surface grip, 8.0 (256 = 1.0) */",
     "    const u16 *grad;         /* 160 lines, horizon at line 60 (52 + 8 slack) */",
     "    u16 n_sky;",
     "    const u16 (*sky_tiles)[8];",
     "    const u16 *sky_map;      /* 5 rows x 32 */",
     "    u16 hz1, hz2, hz3;",
     "    u16 n_scen;",
     "    const u16 (*scen_tiles)[8];",
     "    const PART *parts;",
     "    const PARTS *lods;       /* [kind*4 + lod] */",
     "    const u8 *kind_pal;      /* sprite palette per kind */",
     "    u16 spal[2][3];          /* sprite palettes 1 and 2 */",
     "} STAGE;",
     "#define N_STAGES %d" % len(R.STAGES),
     "extern const STAGE stages[N_STAGES];", "",
     "typedef struct {",
     "    const char *name;",
     "    u16 top;                 /* top speed, 8.8 units/frame*512 */",
     "    u8  acc;                 /* thrust per frame at full pull */",
     "    u8  grip;                /* 256 = 1.0 */",
     "    u8  bars[3];             /* menu: speed, accel, grip (of 8) */",
     "    u16 col[3];              /* body, trim, dark */",
     "    const u16 (*tiles)[8];   /* 5 frames x 6 */",
     "} CAR;",
     "#define N_CARS %d" % len(R.CARS),
     "extern const CAR cars[N_CARS];", "",
     "extern const u16 road_tiles[N_ROAD][8];",
     "extern const u16 road_map[ROAD_MAP_ROWS * 32];",
     "extern const u16 z_of_r[NFLOOR + 1];     /* depth of virtual row r */",
     "extern const u8  hw_of_r[NFLOOR + 1];    /* road half width at row r */",
     "extern const u16 ui_tiles[N_UI][8];",
     "extern const u8  pull_tab[5][16];        /* gear x (rpm>>9): torque*ratio, 64 = 1 */",
     "#endif", ""]

C = ["/* GENERATED by tools/mkrally.py - do not hand edit */", '#include "rally_data.h"', ""]
def emit_tiles(name, tiles, static=True):
    C.append("%sconst u16 %s[%d][8] = {" % ("static " if static else "", name, max(1, len(tiles))))
    for t in tiles:
        C.append("  {" + ",".join("0x%04X" % w for w in t) + "},")
    if not tiles:
        C.append("  {0,0,0,0,0,0,0,0},")
    C.append("};")

emit_tiles("road_tiles", road_table, static=False)
C.append("const u16 road_map[ROAD_MAP_ROWS * 32] = {")
for row in road_rows:
    C.append("  " + ",".join(str(v) for v in row) + ",")
C.append("};")
C.append("const u16 z_of_r[NFLOOR + 1] = {0," + ",".join(str(min(65535, 16384 // r)) for r in range(1, NF + 1)) + "};")
C.append("const u8 hw_of_r[NFLOOR + 1] = {0," + ",".join(str((r * 166) >> 8) for r in range(1, NF + 1)) + "};")
emit_tiles("ui_tiles", ui, static=False)

# gearbox pull: torque(rpm) * sqrt(ratio / top ratio), 64 = 1.0
C.append("const u8 pull_tab[5][16] = {")
for g in range(5):
    vals = []
    for i in range(16):
        rpm = i * 512 + 256
        v = R.torque(max(R.IDLE, rpm)) * (R.GEARS[g] / R.GEARS[-1]) ** 0.5
        vals.append(str(min(255, int(round(v * 64)))))
    C.append("  {" + ",".join(vals) + "},")
C.append("};")

stage_entries = []
for si, st in enumerate(R.STAGES):
    nm = "s%d" % si
    segs = st["segs"]
    C.append("/* ---- stage %d: %s ---- */" % (si + 1, st["name"]))
    C.append("static const u16 %s_seg_len[] = {%s};" % (nm, ",".join(str(s[0]) for s in segs)))
    C.append("static const s8 %s_seg_curve[] = {%s};" % (nm, ",".join(str(s[1]) for s in segs)))
    hts = [int(round(h)) for h in st["height"]]
    C.append("static const s16 %s_height[] = {%s};" % (nm, ",".join(str(h) for h in hts)))
    codes = []
    for (z, text, right, a) in st["notes"]:
        word_ = 1 if a <= 2 else (0 if a <= 4 else (2 if a == 5 else (3 if a == 6 else 4)))
        codes.append(word_ | (0x80 if right else 0))
    C.append("static const u16 %s_note_z[] = {%s};" % (nm, ",".join(str(n[0]) for n in st["notes"])))
    C.append("static const u8 %s_note_code[] = {%s};" % (nm, ",".join(str(c) for c in codes)))
    kinds = [k for k, _ in KINDS[st["name"]]] + ["fans"]
    objs = sorted(st["objs"], key=lambda o: o[0])
    def kind_index(name):
        # duplicate kind names (Milford/Antarctica list one twice): first match
        return kinds.index(name) if name in kinds else 0
    C.append("static const u16 %s_obj_z[] = {%s};" % (nm, ",".join(str(int(o[0])) for o in objs)))
    C.append("static const s16 %s_obj_x[] = {%s};" % (nm, ",".join(str(int(round(o[1] / R.ROADW * 256))) for o in objs)))
    C.append("static const u8 %s_obj_kind[] = {%s};" % (nm, ",".join(str(kind_index(o[2])) for o in objs)))
    # gradient: 160 lines, horizon at line 60 (52 + 8 slack) (proto's 3-stop sky)
    g = st["grad"]
    grad = []
    for y in range(160):
        t = min(1.0, max(0.0, (y - 8) / 52.0))   # 8 lines of slack above: hills tilt the sky
        if t < 0.5:
            a, b, f = g[0], g[1], t * 2
        else:
            a, b, f = g[1], g[2], (t - 0.5) * 2
        grad.append(tuple(int(round(p + (q - p) * f)) for p, q in zip(a, b)))
    C.append("static const u16 %s_grad[160] = {%s};" % (nm, ",".join(c4(x) for x in grad)))
    sk_table, sk_rows = skies[si]
    emit_tiles("%s_sky_tiles" % nm, sk_table)
    C.append("static const u16 %s_sky_map[160] = {" % nm)
    for row in sk_rows:
        C.append("  " + ",".join(str(v) for v in row) + ",")
    C.append("};")
    sc_table, allparts = scen[si]
    emit_tiles("%s_scen_tiles" % nm, sc_table)
    plist, lods, kpal = [], [], []
    for (lodparts, pal) in allparts:
        kpal.append(pal)
        for lp in lodparts:
            lods.append((len(plist), len(lp)))
            plist += lp
    C.append("static const PART %s_parts[] = {" % nm)
    for (dx, dy, t) in plist:
        C.append("  {%d,%d,%d}," % (dx, dy, t))
    C.append("};")
    C.append("static const PARTS %s_lods[] = {%s};" % (nm, ",".join("{%d,%d}" % l for l in lods)))
    C.append("static const u8 %s_kind_pal[] = {%s};" % (nm, ",".join(str(p) for p in kpal)))
    sp = SPAL[st["name"]]
    road = st["road"]; gr = st["ground"]
    stage_entries.append(
        '  {"%s", "%s", %d, %d, %s_seg_len, %s_seg_curve, %d, %s_height,\n'
        '   %d, %s_note_z, %s_note_code, %d, %s_obj_z, %s_obj_x, %s_obj_kind,\n'
        '   %s, %s, %s, %s, %s, %d, %s_grad, %d, %s_sky_tiles, %s_sky_map, %s, %s, %s,\n'
        '   %d, %s_scen_tiles, %s_parts, %s_lods, %s_kind_pal,\n'
        '   {{%s, %s, %s}, {%s, %s, %s}}},' % (
            st["name"], st["sub"], st["len"], len(segs), nm, nm, len(hts), nm,
            len(codes), nm, nm, len(objs), nm, nm, nm,
            c4(road[0]), c4(road[1]), c4(gr[0]), c4(gr[1]), c4(st["verge"]),
            int(st["grip"] * 256 + 0.5) if st["grip"] < 1 else 255,
            nm, len(sk_table), nm, nm, c4(st["hpal"][0]), c4(st["hpal"][1]), c4(st["hpal"][2]),
            len(sc_table), nm, nm, nm, nm,
            c4(sp[0][0]), c4(sp[0][1]), c4(sp[0][2]), c4(sp[1][0]), c4(sp[1][1]), c4(sp[1][2])))
C.append("const STAGE stages[N_STAGES] = {")
C += stage_entries
C.append("};")

BARS = {"KIWI": (5, 8, 7), "DINGO": (8, 4, 4), "WOMBAT": (4, 6, 8)}
for ci, car in enumerate(R.CARS):
    emit_tiles("car%d_tiles" % ci, cars[ci])
C.append("const CAR cars[N_CARS] = {")
for ci, car in enumerate(R.CARS):
    b = BARS[car["name"]]
    C.append('  {"%s", %d, %d, %d, {%d,%d,%d}, {%s, %s, %s}, car%d_tiles},' % (
        car["name"], car["top"], car["acc"] // 2, min(255, int(car["grip"] * 200)),
        b[0], b[1], b[2], c4(car["body"]), c4(car["trim"]), c4(car["dark"]), ci))
C.append("};")

open(os.path.join(SRC, "rally_data.h"), "w").write("\n".join(H))
open(os.path.join(SRC, "rally_data.c"), "w").write("\n".join(C) + "\n")
print("road %d at %d | sky max %d at %d %s | scenery max %d at %d %s | car %d at %d | ui %d at %d | top %d/512"
      % (N_ROAD, TILE_BASE, MAX_SKY, SKY_BASE, [len(s[0]) for s in skies], MAX_SCEN, SCEN_BASE,
         [len(s[0]) for s in scen], N_CAR, CAR_BASE, N_UI, UI_BASE, TOP))
for si, st in enumerate(R.STAGES):
    print("  %-11s len %5d  segs %2d  heights %3d  notes %d  objects %d" % (
        st["name"], st["len"], len(st["segs"]), len(st["height"]), len(st["notes"]), len(st["objs"])))
