/* main.c - Southern Cross Rally for the Neo Geo Pocket Color
 * Studio So Not Kansai. Original IP.
 *
 * A time trial: one car, three stages (Outback, Milford, Antarctica),
 * hills, roadside scenery and fans, pace notes, a gearbox and drift.
 *
 * The road is WipeOut Pocket's raster engine with hills added. An H-blank
 * interrupt writes, every line, from tables built a frame ahead:
 *     scroll plane 1 X and Y   (texture row = width, plus curve/steer shift)
 *     palette 0 colours 1, 2   (road and ground bands)
 *     the backdrop colour      (sky gradient, moved by the camera pitch)
 * Hills: the track is sampled at 100 depths (the WipeOut rows). Each sample
 * is projected with its height and fills only the lines above the highest
 * line drawn so far, so a crest hides the road behind it.
 *
 * Plane 1 also holds the HUD, chosen per line by the same tables:
 *     map row 14       stage clock (top lines)
 *     map rows 15-17   pace-note box (when a call is up)
 *     map rows 18-19   bottom bar: tach, gear, A/M, speed
 * so the HUD costs no sprites, and sprites go to the car and scenery.
 *
 * Race: A accelerate, B brake, Left/Right steer, Down handbrake (Auto) or
 * Up/Down shift and A+B handbrake (Manual), Option retire.
 * Konami code on the title: GHOST ON - race your fastest run.
 */

#define CARTHDR_IMPL
#include "carthdr.h"
#include "ngpc.h"
#include "library.h"
#include "rally_data.h"
#include "sound.h"

/* ---- registers --------------------------------------------------------- */
#define R_TRUN     (*(volatile u8 *)0x0020)
#define R_TREG0    (*(volatile u8 *)0x0022)
#define R_T01MOD   (*(volatile u8 *)0x0024)
#define R_INTET10  (*(volatile u8 *)0x0073)
#define R_SCR1_X   (*(volatile u8 *)0x8032)
#define R_SCR1_Y   (*(volatile u8 *)0x8033)
#define R_SCR2_X   (*(volatile u8 *)0x8034)
#define R_SCR2_Y   (*(volatile u8 *)0x8035)
#define R_RAS_Y    (*(volatile u8 *)0x8009)
#define R_COL1     (*(volatile u16 *)0x8282)   /* scroll 1 palette 0, colour 1: road */
#define R_COL2     (*(volatile u16 *)0x8284)   /*                     colour 2: ground */
#define R_COL3     (*(volatile u16 *)0x8286)   /*                     colour 3: verge */

#define RASTER_LEVEL 5
#define LINES      152
#define HZ         52          /* horizon on the flat */
#define HZ_MIN     44
#define HZ_MAX     60
#define PLAYER_Z   190         /* the car sits this far ahead of the camera */
#define ZFAR       4096        /* lookups past this reuse it */
#define ROWB       102         /* middle of the 4 see-through texture rows */

/* plane-1 map rows for the HUD */
#define MAP_TIME   14
#define MAP_BOX    15
#define MAP_HUD    18
#define TIME_Y0    1           /* lines 1-8   -> map row 14 */
#define BOX_Y0     14          /* lines 14-37 -> map rows 15-17 */
#define HUD_Y0     140         /* lines 140-151 -> map rows 18-19 */

/* plane-1 palettes */
#define PAL_ROAD   0
#define PAL_TXT    2           /* white text (BIOS font is colour 3) */
#define PAL_HI     3           /* yellow text */
#define PAL_BOX    4           /* black box, yellow ink */
#define PAL_BOXW   5           /* black box, white ink */
#define PAL_TACH   6           /* 6 green, 7 yellow, 8 red */
#define PAL_AHEAD  9           /* ghost split: green */
#define PAL_BEHIND 10          /*              red */
#define PAL_PROG   11          /* progress bar: track, fill, split ticks */
#define PAL_BOXG   12          /* black box, green ink */
#define PAL_BOXR   13          /* black box, red ink */
#define SPLIT_T    150         /* a split stays up 2.5 s */

/* sprites */
#define SPR_CAR    0           /* 0-5 */
#define SPR_GHOST  6           /* 6-11 */
#define SPR_WORLD  12          /* 12-49 scenery */
#define N_WORLD    38
#define SPR_TEXT   50          /* 50-63 lights, grid text, FINISH */
#define N_SPR      64

/* gearbox and handling */
#define REDLINE    7200
#define SHIFT_UP   6800
#define SHIFT_DN   3000
#define SHIFT_T    6
#define OFFROAD    300         /* |px| past this is ground */
#define CD_LIGHT   60
#define CD_GO      (CD_LIGHT * 3)
#define STEER      11

/* ghost */
#define G_EVERY_SH 4           /* a sample every 16 frames */
#define G_MAX      420         /* 112 s */

static const u16 gears[5] = {320, 220, 160, 125, 100};      /* ratio x100 */

/* ---- double-buffered per-line tables ----------------------------------- */
static u8  tab_x[2][LINES];
static u8  tab_y[2][LINES];
static u16 tab_c1[2][LINES];
static u16 tab_c2[2][LINES];
static u16 tab_c3[2][LINES];
static u8  tab_hz[2];
static u8  tab_goff[2];
static volatile u8 front;
static u8  * volatile isr_x;
static u8  * volatile isr_y;
static u16 * volatile isr_c1;
static u16 * volatile isr_c2;
static u16 * volatile isr_c3;
static volatile u8 isr_hz, isr_goff;
static volatile u16 isr_below;
static u16 below;
static u16 verge_a, verge_b;          /* kerb stripes: the verge and a lighter one */
static const u16 * volatile grad;
static volatile u8 ras_adj;
static volatile u8 raster_on;

/* per-sample projection, for scenery and the ghost */
static s16 samp_y[NFLOOR + 1];
static s16 samp_cx[NFLOOR + 1];
static s16 samp_clip[NFLOOR + 1];

/* sprites waiting for V-blank */
typedef struct { u16 tile; u8 x, y, pal, on; } SPR;
static SPR pend[N_SPR];

/* stage, car, state */
static const STAGE *S;
static const CAR *C;
static u8  stage, car, manual;
static u32 camz;
static u16 zfrac;
static s16 speed, px;
static u8  slip, gear, shifting, frame_c;
static u16 rpm;
static u16 ratio_q[5], vmax[5];
static u16 hlim;                       /* stage grip x car grip */
static u16 sky_x;
static u8  started, done, cd_t;
static u16 race_fr;
static u8  note_i, box_note, box_band, box_on;
static u16 obj_i;
static u16 last_speed_shown;
static u8  last_gear_shown, last_tach_shown;
static u8  state;

/* ghost: per-stage best, and the run being recorded */
static u8  g_dz[N_STAGES][G_MAX];
static s8  g_px[N_STAGES][G_MAX];
static u16 g_n[N_STAGES], g_time[N_STAGES];
static u8  g_car[N_STAGES];
static u8  r_dz[G_MAX];
static s8  r_px[G_MAX];
static u16 r_n, r_lastz;
static u8  ghost_ok;                   /* Konami code entered */
static u16 gh_i, gh_z;                 /* playback: sample, z at that sample */
static u16 gd_i, gd_z;                 /* split: ghost sample reached by your z */
static u8  new_ghost;
static u16 g_split[N_STAGES][2], r_split[2];
static u8  split_n, split_t, prog_last;

static u8 game_snd;
static void gsfx(u8 id) { if (game_snd) sfx(id); }

/* ---- sign-safe helpers -------------------------------------------------- */
static s32 sar32(s32 v, u8 n) {
    u32 m;
    if (v >= 0) { m = (u32)v; return (s32)(m >> n); }
    m = (u32)(0 - v);
    return (s32)(0 - (s32)(m >> n));
}
static s16 absv(s16 v) { if (v < 0) return (s16)(0 - v); return v; }

/* ---- the H-blank interrupt --------------------------------------------- */
void __interrupt hbl_isr(void) {
    u8 y;
    if (!raster_on) return;
    y = (u8)(R_RAS_Y + ras_adj);
    if (y < LINES) {
        R_SCR1_X = isr_x[y];
        R_SCR1_Y = isr_y[y];
        R_COL1 = isr_c1[y];
        R_COL2 = isr_c2[y];
        R_COL3 = isr_c3[y];
        if (y < isr_hz) BG_PAL = grad[(u8)(y + isr_goff)];
        else if (y == isr_hz) BG_PAL = isr_below;
    }
}

static void raster_start(void) {
    __asm(" di");
    HBL_INT = hbl_isr;
    R_T01MOD = (u8)(R_T01MOD & 0xFC);
    R_TREG0 = 1;
    R_INTET10 = (u8)((R_INTET10 & 0xF0) | RASTER_LEVEL);
    R_TRUN = (u8)(R_TRUN | 0x81);
    __asm(" ei");
}

/* ---- track lookups ------------------------------------------------------ */
/* height between table entries i and i+1, frac of STEP */
static s16 lerp_h(u16 i, u8 frac) {
    s16 a, d;
    u16 m;
    a = S->height[i];
    if (i + 1 >= S->n_h) return a;
    d = (s16)(S->height[i + 1] - a);
    if (d >= 0) { m = (u16)((u16)d * frac / STEP); return (s16)(a + (s16)m); }
    m = (u16)((u16)(0 - d) * frac / STEP);
    return (s16)(a - (s16)m);
}

/* height at world z (past the finish: level) */
static s16 height_at(u32 z) {
    u16 i;
    if (z >= (u32)S->len) return S->height[S->n_h - 1];
    i = (u16)((u16)z / STEP);
    if (i >= S->n_h) return S->height[S->n_h - 1];
    return lerp_h(i, (u8)((u16)z - i * STEP));
}

/* curve at world z (past the finish: straight) */
static s8 curve_at(u32 z) {
    u16 zz;
    u8 i;
    if (z >= (u32)S->len) return 0;
    zz = (u16)z;
    i = 0;
    while (i < S->n_segs && zz >= S->seg_len[i]) { zz = (u16)(zz - S->seg_len[i]); i++; }
    if (i >= S->n_segs) return 0;
    return S->seg_curve[i];
}

/* ---- build next frame's tables ----------------------------------------- */
static void build_tables(u8 b) {
    u32 xu, wz;
    s16 dx, sh, c, lim, y, clip, hcam, dh, hz_s;
    u16 pb, hw, z, t, segend, hz_acc, hi;
    u8 k, l, si, hz, row;
    u16 ca, cb, ga, gb, ccol1, ccol2, ccol3;
    s16 hrow;

    ca = S->road_a; cb = S->road_b; ga = S->ground_a; gb = S->ground_b;

    /* pitch: the horizon follows the slope ahead of the car */
    hcam = height_at(camz + PLAYER_Z);
    hz_s = (s16)(HZ - (s16)sar32((s32)(height_at(camz + 900) - hcam), 4));
    if (hz_s < HZ_MIN) hz_s = HZ_MIN;
    if (hz_s > HZ_MAX) hz_s = HZ_MAX;
    hz = (u8)hz_s;
    tab_hz[b] = hz;
    tab_goff[b] = (u8)(HZ + 8 - hz);       /* grad[] horizon at 52, +8 slack */

    /* everything sky until a sample claims it */
    for (l = 0; l < LINES; l++) {
        tab_x[b][l] = 0;
        tab_y[b][l] = (u8)(ROWB - l);
        tab_c1[b][l] = ca;
        tab_c2[b][l] = ga;
        tab_c3[b][l] = verge_a;
    }

    /* walk the samples near to far */
    si = 0; segend = 0;
    if (camz < (u32)S->len) {
        z = (u16)camz;
        while (si < S->n_segs && z >= S->seg_len[si]) { z = (u16)(z - S->seg_len[si]); si++; }
        segend = (u16)(S->seg_len[si] - z);          /* units to the next segment */
    }
    hi = 0; hz_acc = 0;
    if (camz < (u32)S->len) { hi = (u16)((u16)camz / STEP); hz_acc = (u16)(hi * STEP); }
    xu = 0x800000UL; dx = 0;
    pb = (u16)(px + 512);                       /* px -420..420 kept positive */
    clip = LINES;
    for (k = NFLOOR; k >= 1; k--) {
        z = z_of_r[k];
        if (z > ZFAR) z = ZFAR;
        wz = camz + z;
        /* curve: advance segments as z grows */
        if (si < S->n_segs) {
            while (si < S->n_segs && z >= segend) { si++; if (si < S->n_segs) segend = (u16)(segend + S->seg_len[si]); }
        }
        if (si < S->n_segs && wz < (u32)S->len) dx = (s16)(dx + S->seg_curve[si]);
        xu += (u32)(s32)dx;
        /* height: advance the table as z grows */
        if (wz < (u32)S->len) {
            while ((u32)hz_acc + STEP <= wz && hi + 1 < S->n_h) { hi++; hz_acc = (u16)(hz_acc + STEP); }
            dh = (s16)(lerp_h(hi, (u8)(wz - hz_acc)) - hcam);
        } else {
            dh = (s16)(S->height[S->n_h - 1] - hcam);
        }
        if (dh > 1000) dh = 1000;
        if (dh < -1000) dh = -1000;
        /* y = hz + k - dh*k/256, in unsigned 16-bit: dh biased by 1024, /4 */
        t = (u16)((u16)((u16)(dh + 1024) >> 2) * k) >> 6;
        y = (s16)(hz + 5 * (s16)k - (s16)t);
        hw = hw_of_r[k];
        sh = (s16)((u16)((u16)(pb * hw) >> 8) - (u16)(hw << 1));
        c = (s16)((s16)((u16)(xu >> 8) - 0x8000U) - sh);
        lim = (s16)(176 - hw - (hw >> 1));
        if (c > lim) c = lim;
        if (c < -lim) c = (s16)(0 - lim);
        samp_y[k] = y;
        samp_cx[k] = (s16)(80 + c);
        samp_clip[k] = clip;
        if (y < clip) {
            /* bands every 64 units */
            /* bands every 32 units (as WipeOut's stripes): the speed you feel */
            if ((wz >> 5) & 1) { ccol1 = ca; ccol2 = ga; ccol3 = verge_a; }
            else { ccol1 = cb; ccol2 = gb; ccol3 = verge_b; }
            row = (u8)(k - 1);
            hrow = y;
            if (hrow < 0) hrow = 0;
            for (l = (u8)hrow; l < (u8)clip; l++) {
                tab_x[b][l] = (u8)(48 - c);
                tab_y[b][l] = (u8)(row - l);
                tab_c1[b][l] = ccol1;
                tab_c2[b][l] = ccol2;
                tab_c3[b][l] = ccol3;
            }
            clip = hrow;
            if (clip <= 0) { k--; break; }
        }
    }
    for (; k >= 1; k--) { samp_y[k] = 1000; samp_clip[k] = 0; }   /* not reached */

    /* HUD lines */
    for (l = TIME_Y0; l < TIME_Y0 + 8; l++) {
        tab_x[b][l] = 0;
        tab_y[b][l] = (u8)(MAP_TIME * 8 - TIME_Y0);
    }
    if (box_on) {
        for (l = BOX_Y0; l < BOX_Y0 + 24; l++) {
            tab_x[b][l] = (u8)(0 - 20);              /* box at x 20..139 */
            tab_y[b][l] = (u8)(MAP_BOX * 8 - BOX_Y0);
        }
    }
    for (l = HUD_Y0; l < LINES; l++) {
        tab_x[b][l] = 0;
        tab_y[b][l] = (u8)(MAP_HUD * 8 - HUD_Y0);
    }
}

/* menus: plane 1 unscrolled, a dark panel under the sky */
static void flat_tables(void) {
    u8 b, l;
    for (b = 0; b < 2; b++) {
        for (l = 0; l < LINES; l++) {
            tab_x[b][l] = 0; tab_y[b][l] = 0;
            tab_c1[b][l] = RGB(1, 1, 3); tab_c2[b][l] = RGB(1, 1, 3); tab_c3[b][l] = RGB(1, 1, 3);
        }
        tab_hz[b] = HZ; tab_goff[b] = 8;
    }
}

/* ---- sprites ------------------------------------------------------------ */
static void put_spr(u8 slot, u16 tile, s16 x, s16 y, u8 pal) {
    pend[slot].tile = tile;
    pend[slot].pal = pal;
    pend[slot].on = (u8)(x > -8 && x < 160 && y > -8 && y < 152);
    pend[slot].x = (u8)x;
    pend[slot].y = (u8)y;
}

static void apply_sprites(void) {
    u8 i;
    for (i = 0; i < N_SPR; i++) {
        if (pend[i].on) SetSprite(i, pend[i].tile, 0, pend[i].x, pend[i].y, pend[i].pal);
        else UnsetSprite(i);
    }
}

static void sprites_off(void) {
    u8 i;
    for (i = 0; i < N_SPR; i++) pend[i].on = 0;
}

/* a 24x16 car frame (6 tiles, 3x2) */
static void place_car(u8 slot, u16 first, s16 x, s16 y, u8 pal) {
    u8 i;
    for (i = 0; i < 6; i++)
        put_spr((u8)(slot + i), (u16)(first + i), (s16)(x + ((i % 3U) << 3)), (s16)(y + ((i / 3U) << 3)), pal);
}

static u8 nxt;
static u8 slen(const char *t) { u8 n; n = 0; while (t[n]) n++; return n; }

static void spr_text(s16 x, s16 y, const char *t) {
    u8 i;
    for (i = 0; t[i] && nxt < N_SPR; i++)
        if (t[i] != ' ') put_spr(nxt++, (u16)(u8)t[i], (s16)(x + (i << 3)), y, 3);
}

/* scenery: nearest first, each at the size its depth calls for, hidden
   behind crests */
static void place_scenery(u8 n_max) {
    u16 j, dz, hw;
    u8 k, n, lod, p, kind;
    s16 x, y;
    const PARTS *lp;
    const PART *pt;

    n = 0;
    while (obj_i < S->n_objs && (u32)S->obj_z[obj_i] < camz + 170) obj_i++;
    for (j = obj_i; j < S->n_objs && n < n_max; j++) {
        if ((u32)S->obj_z[j] >= camz + 3300) break;
        dz = (u16)((u32)S->obj_z[j] - camz);
        k = (u8)(16384U / dz);
        if (k > NFLOOR) continue;
        if (k < 6) break;
        y = samp_y[k];
        if (y > samp_clip[k] + 2 || y > 150) continue;   /* behind a crest */
        if (k >= 60) lod = 0;
        else if (k >= 30) lod = 1;
        else if (k >= 14) lod = 2;
        else lod = 3;
        hw = hw_of_r[k];
        x = (s16)(samp_cx[k] + (s16)((u16)((u32)(u16)(S->obj_x[j] + 1024) * hw >> 8)) - (s16)(hw << 2));
        kind = S->obj_kind[j];
        lp = &S->lods[kind * 4 + lod];
        for (p = 0; p < lp->n && n < n_max; p++) {
            pt = &S->parts[lp->first + p];
            put_spr((u8)(SPR_WORLD + n), pt->tile, (s16)(x + pt->dx), (s16)(y + pt->dy), S->kind_pal[kind]);
            n++;
        }
    }
    for (; n < n_max; n++) pend[SPR_WORLD + n].on = 0;
}

/* ---- HUD on plane 1 ----------------------------------------------------- */
static u16 font_tile(char ch) {
    u8 i;
    const char *f;
    f = FONT_CHARS;
    for (i = 0; f[i]; i++) if (f[i] == ch) return (u16)(T_FONT0 + i);
    return T_BLACK;
}

static void put_text(u8 x, u8 y, const char *t, u8 pal) {
    u8 i;
    for (i = 0; t[i]; i++) PutTile(SCR_1_PLANE, pal, (u8)(x + i), y, font_tile(t[i]));
}

static void fmt_time(char *t, u16 fr) {
    u16 d;
    d = (u16)(fr / 6);
    t[0] = (char)('0' + (d / 600) % 10);
    t[1] = ':';
    t[2] = (char)('0' + (d / 100) % 6);
    t[3] = (char)('0' + (d / 10) % 10);
    t[4] = '.';
    t[5] = (char)('0' + d % 10);
}

/* the race's plane-1 map: road rows, then the HUD rows */
static void race_map(void) {
    u16 i;
    u16 *map;
    u8 x;
    map = SCROLL_PLANE_1;
    for (i = 0; i < 1024; i++) map[i] = (u16)(' ' | (PAL_TXT << 9));
    for (i = 0; i < ROAD_MAP_ROWS * 32; i++) map[i] = road_map[i];
    for (x = 0; x < 15; x++) {
        PutTile(SCR_1_PLANE, PAL_BOX, x, MAP_BOX, T_BLACK);
        PutTile(SCR_1_PLANE, PAL_BOX, x, MAP_BOX + 1, T_BLACK);
        PutTile(SCR_1_PLANE, PAL_BOX, x, MAP_BOX + 2, T_BLACK);
    }
    for (x = 0; x < 32; x++) {
        PutTile(SCR_1_PLANE, PAL_BOX, x, MAP_HUD, T_BLACK);
        PutTile(SCR_1_PLANE, PAL_BOX, x, MAP_HUD + 1, T_BLACK);
    }
    put_text(16, MAP_HUD, "KM/H", PAL_BOXW);
    last_speed_shown = 0xFFFF; last_gear_shown = 0xFF; last_tach_shown = 0xFF;
}

static void hud_time(void) {
    char t[7];
    u8 i;
    fmt_time(t, race_fr);
    for (i = 0; i < 6; i++) PutTile(SCR_1_PLANE, PAL_TXT, (u8)(i + 1), MAP_TIME, (u16)(u8)t[i]);
}

static void hud_bar(void) {
    u8 lit, p, st, pal, gs;
    u16 v;
    char t[4];
    lit = (u8)((u32)rpm * 12 / REDLINE);
    if (lit > 12) lit = 12;
    if (lit != last_tach_shown) {
        for (p = 0; p < 6; p++) {
            st = 0;
            if (lit > (u8)(p * 2)) st = (u8)(lit - p * 2);
            if (st > 2) st = 2;
            pal = PAL_TACH;
            if (p == 4) pal = PAL_TACH + 1;
            if (p == 5) pal = PAL_TACH + 2;
            PutTile(SCR_1_PLANE, pal, p, MAP_HUD, (u16)(T_TACH + p * 3 + st));
        }
        last_tach_shown = lit;
    }
    gs = gear;
    if (shifting) gs = (u8)(gs | 0x80);
    if (gs != last_gear_shown) {
        if (shifting) PutTile(SCR_1_PLANE, PAL_BOX, 7, MAP_HUD, font_tile('N'));
        else PutTile(SCR_1_PLANE, PAL_BOX, 7, MAP_HUD, font_tile((char)('1' + gear)));
        if (manual) PutTile(SCR_1_PLANE, PAL_BOXW, 9, MAP_HUD, font_tile('M'));
        else PutTile(SCR_1_PLANE, PAL_BOXW, 9, MAP_HUD, font_tile('A'));
        last_gear_shown = gs;
    }
    v = (u16)((u32)(u16)speed * 17U >> 9);     /* ~220 km/h at top */
    if (v != last_speed_shown) {
        t[0] = (char)('0' + v / 100 % 10);
        t[1] = (char)('0' + v / 10 % 10);
        t[2] = (char)('0' + v % 10);
        t[3] = 0;
        if (t[0] == '0') { t[0] = ' '; if (t[1] == '0') t[1] = ' '; }
        put_text(12, MAP_HUD, t, PAL_BOXW);
        last_speed_shown = v;
    }
}

/* pace-note box: rows MAP_BOX..+2, columns 0..14 */
static const char * const note_words[5] = {"", "EASY ", "SHARP ", "HARD ", "HAIRPIN "};

static void draw_box(u8 code, u8 band) {
    char t[16];
    const char *w;
    u8 i, n, right, x0;
    for (i = 0; i < 15; i++) {
        PutTile(SCR_1_PLANE, PAL_BOX, i, MAP_BOX + 1, T_BLACK);
        PutTile(SCR_1_PLANE, PAL_BOX, i, MAP_BOX + 2, T_BLACK);
    }
    right = (u8)(code & 0x80);
    w = note_words[code & 7];
    n = 0;
    for (i = 0; w[i]; i++) t[n++] = w[i];
    if (right) { t[n++] = 'R'; t[n++] = 'I'; t[n++] = 'G'; t[n++] = 'H'; t[n++] = 'T'; }
    else { t[n++] = 'L'; t[n++] = 'E'; t[n++] = 'F'; t[n++] = 'T'; }
    t[n] = 0;
    x0 = (u8)((13 - n) >> 1);                 /* 13 columns beside the arrow */
    if (!right) x0 = (u8)(x0 + 2);
    put_text(x0, MAP_BOX + 1, t, PAL_BOX);
    x0 = 4;
    if (!right) x0 = 6;
    if (band == 1) put_text(x0, MAP_BOX + 2, "100 M", PAL_BOXW);
    if (band == 2) put_text(x0, MAP_BOX + 2, " 50 M", PAL_BOXW);
    if (right) {
        PutTile(SCR_1_PLANE, PAL_BOX, 13, MAP_BOX + 1, T_ARROW_R);
        PutTile(SCR_1_PLANE, PAL_BOX, 14, MAP_BOX + 1, (u16)(T_ARROW_R + 1));
        PutTile(SCR_1_PLANE, PAL_BOX, 13, MAP_BOX + 2, (u16)(T_ARROW_R + 2));
        PutTile(SCR_1_PLANE, PAL_BOX, 14, MAP_BOX + 2, (u16)(T_ARROW_R + 3));
    } else {
        PutTile(SCR_1_PLANE, PAL_BOX, 0, MAP_BOX + 1, T_ARROW_L);
        PutTile(SCR_1_PLANE, PAL_BOX, 1, MAP_BOX + 1, (u16)(T_ARROW_L + 1));
        PutTile(SCR_1_PLANE, PAL_BOX, 0, MAP_BOX + 2, (u16)(T_ARROW_L + 2));
        PutTile(SCR_1_PLANE, PAL_BOX, 1, MAP_BOX + 2, (u16)(T_ARROW_L + 3));
    }
}

/* the next call: shown at 100 M, again at 50 M (flashing), and inside 20 M */
static void pace_notes(void) {
    u32 carz;
    u16 d, m;
    u8 band, show;
    carz = camz + PLAYER_Z;
    while (note_i < S->n_notes && (u32)S->note_z[note_i] + 60 < carz) note_i++;
    if (split_t) { box_on = 1; return; }
    show = 0; band = 0;
    if (note_i < S->n_notes && (u32)S->note_z[note_i] + 60 >= carz) {
        if ((u32)S->note_z[note_i] > carz) d = (u16)((u32)S->note_z[note_i] - carz);
        else d = 0;
        m = (u16)(d / 10);
        if (m >= 70 && m <= 100) { show = 1; band = 1; }
        if (m >= 35 && m <= 50) { show = (u8)(((race_fr >> 3) & 1) == 0); band = 2; }
        if (m < 20) { show = 1; band = 3; }
    }
    if (show && (note_i != box_note || band != box_band)) {
        draw_box(S->note_code[note_i], band);
        box_note = note_i; box_band = band;
    }
    box_on = show;
}

/* ---- physics ------------------------------------------------------------ */
static void car_setup(void) {
    u8 g;
    for (g = 0; g < 5; g++) {
        ratio_q[g] = (u16)((u32)gears[g] * REDLINE * 256UL / (100UL * C->top));
        vmax[g] = (u16)((u32)C->top * 100UL / gears[g]);
    }
    hlim = (u16)((u32)S->grip * C->grip / 522);       /* proto: grip x 4.2, load /6000 */
}

static void physics(u8 pad, u8 press) {
    s8 cv;
    u8 acv, a, b, hand, steer_l, steer_r, counter, ri;
    u16 load, pull, over;
    s16 push;

    if (!started) pad = 0;
    a = (u8)(pad & J_A);
    b = (u8)(pad & J_B);
    steer_l = (u8)(pad & J_LEFT);
    steer_r = (u8)(pad & J_RIGHT);
    hand = 0;
    if (manual) {
        if (a && b) { hand = 1; a = 0; b = 0; }
        if ((press & J_UP) && gear < 4 && !shifting) { gear++; shifting = SHIFT_T; }
        if ((press & J_DOWN) && gear > 0 && !shifting) { gear--; shifting = SHIFT_T >> 1; }
    } else {
        if (pad & J_DOWN) hand = 1;
    }

    /* engine */
    rpm = (u16)((u32)(u16)speed * ratio_q[gear] >> 8);
    if (rpm < 1000) rpm = 1000;
    if (shifting) shifting--;
    else if (a) {
        ri = (u8)(rpm >> 9);
        if (ri > 15) ri = 15;
        pull = pull_tab[gear][ri];
        speed = (s16)(speed + (s16)(((u16)C->acc * pull * 21U) >> 10));   /* x1.3 */
    }
    if (!a) speed = (s16)(speed - (speed >> 10) - 1);          /* engine braking */
    if (b) speed = (s16)(speed - 20 - (speed >> 8));            /* B: brake */
    if (hand) speed = (s16)(speed - (speed >> 7));
    if ((u16)speed > vmax[gear]) speed = (s16)(speed - (s16)(((u16)speed - vmax[gear]) >> 4) - 1);
    if (absv(px) > OFFROAD) {                                    /* on the ground */
        speed = (s16)(speed - (speed >> 7));
        if ((race_fr & 15) == 0 && speed > 600) gsfx(SFX_WALL);
    }
    if (speed > (s16)C->top) speed = (s16)C->top;
    if (speed < 0) speed = 0;
    rpm = (u16)((u32)(u16)speed * ratio_q[gear] >> 8);
    if (rpm < 1000) rpm = 1000;

    /* automatic gearbox: up near the redline, down when the revs sag,
       heel-and-toe on the brakes */
    if (!manual && !shifting) {
        if (rpm >= SHIFT_UP && a && gear < 4) { gear++; shifting = SHIFT_T; }
        else if (gear > 0 && (rpm < SHIFT_DN ||
                 (b && (u16)((u32)(u16)speed * ratio_q[gear - 1] >> 8) < SHIFT_UP - 600))) {
            gear--; shifting = SHIFT_T >> 1;
        }
    }

    /* drift: corner load beyond the grip slides the rear out (proto:
       slip eases toward 1.2 x the overload, 8% a frame) */
    cv = curve_at(camz + PLAYER_Z);
    acv = (u8)absv(cv);
    load = (u16)(((u16)acv * (u16)speed) >> 8);
    over = 0;
    if (load > hlim) over = (u16)((load - hlim) << 3);
    if (hand) over = (u16)(over + 200);                          /* handbrake: throw it in */
    if (!a && acv && load + (hlim >> 2) > hlim) over = (u16)(over + 24);   /* lift-off */
    if (over > 255) over = 255;
    if (over > slip) slip = (u8)(slip + (((over - slip) * 5U) >> 6) + 1);
    else slip = (u8)(slip - (((slip - over) * 5U) >> 6));
    if (acv == 0) slip = (u8)(slip - (slip >> 3));
    if (slip && over == 0) slip--;
    counter = (u8)((cv > 0 && steer_l) || (cv < 0 && steer_r));
    if (counter && slip > 3) slip = (u8)(slip - 3);             /* catch it */
    speed = (s16)(speed - (slip >> 5));                          /* scrub */

    /* corners push out, more when sliding; steering pulls back */
    push = (s16)sar32(Multiply32bit(Multiply32bit((s32)cv, (s32)speed), (s32)(256 + slip)), 20);
    if (steer_l) px = (s16)(px - STEER);
    if (steer_r) px = (s16)(px + STEER);
    px = (s16)(px - push);
    if (px > 420) px = 420;
    if (px < -420) px = -420;

    /* sprite frame: drift beats lean */
    if (slip > 64) { if (cv > 0) frame_c = 4; else frame_c = 3; }
    else if (steer_l) frame_c = 1;
    else if (steer_r) frame_c = 2;
    else frame_c = 0;

    /* move */
    zfrac = (u16)(zfrac + (u16)speed + ((u16)speed >> 2) + ((u16)speed >> 4));   /* x1.31 */
    camz += (u32)(zfrac >> 9);
    zfrac = (u16)(zfrac & 511);
    sky_x = (u16)(sky_x + (s16)sar32(Multiply32bit((s32)cv, (s32)speed), 7));
}

/* ---- ghost -------------------------------------------------------------- */
static void ghost_record(void) {
    u32 carz;
    u16 d;
    if ((race_fr & ((1 << G_EVERY_SH) - 1)) != 0 || r_n >= G_MAX) return;
    carz = camz + PLAYER_Z;
    d = (u16)((u16)(carz - r_lastz) >> 1);           /* stored /2 */
    if (d > 255) d = 255;
    r_dz[r_n] = (u8)d;
    r_px[r_n] = (s8)sar32(px, 2);
    r_lastz = (u16)(r_lastz + (d << 1));
    r_n++;
}

static void ghost_keep(void) {
    u16 i;
    if (r_n == 0) return;
    if (g_n[stage] && race_fr >= g_time[stage]) return;
    new_ghost = 1;
    for (i = 0; i < r_n; i++) { g_dz[stage][i] = r_dz[i]; g_px[stage][i] = r_px[i]; }
    g_n[stage] = r_n;
    g_time[stage] = race_fr;
    g_split[stage][0] = r_split[0];
    g_split[stage][1] = r_split[1];
    g_car[stage] = car;
}

/* where the ghost is now: the recorded samples, smoothed between them */
static void place_ghost(void) {
    u16 i, f, z, dz;
    s16 gx, x0, x1, x, y;
    u8 k, hw;
    for (k = 0; k < 6; k++) pend[SPR_GHOST + k].on = 0;
    if (!ghost_ok || !g_n[stage] || !started) return;
    if (race_fr & 1) return;                          /* flicker: see-through */
    i = (u16)(race_fr >> G_EVERY_SH);
    f = (u16)(race_fr & ((1 << G_EVERY_SH) - 1));
    while (gh_i < i && gh_i < g_n[stage]) { gh_z = (u16)(gh_z + ((u16)g_dz[stage][gh_i] << 1)); gh_i++; }
    if (i >= g_n[stage]) return;                      /* ghost has finished */
    z = (u16)(gh_z + (((u16)g_dz[stage][i] * f) >> (G_EVERY_SH - 1)));
    x0 = 0;
    if (i > 0) x0 = (s16)(g_px[stage][i - 1] * 4);
    x1 = (s16)(g_px[stage][i] * 4);
    gx = (s16)(x0 + (s16)sar32(Multiply32bit((s32)(x1 - x0), (s32)f), G_EVERY_SH));
    if ((u32)z <= camz + 164) return;                 /* level with you or behind */
    dz = (u16)((u32)z - camz);
    if (dz > 3300) return;
    k = (u8)(16384U / dz);
    if (k > NFLOOR) k = NFLOOR;
    if (k < 6) return;
    y = samp_y[k];
    if (y > samp_clip[k] + 2 || y > 150) return;      /* behind a crest */
    hw = hw_of_r[k];
    x = (s16)(samp_cx[k] + (s16)((u16)((u32)(u16)(gx + 1024) * hw >> 8)) - (s16)(hw << 2));
    if (k >= 70) place_car(SPR_GHOST, (u16)CAR_BASE, (s16)(x - 12), (s16)(y - 16), 0);
    else if (k >= 35) {
        put_spr(SPR_GHOST, (u16)(CAR_BASE + 30), (s16)(x - 8), (s16)(y - 8), 0);
        put_spr(SPR_GHOST + 1, (u16)(CAR_BASE + 31), x, (s16)(y - 8), 0);
    } else if (k >= 16) put_spr(SPR_GHOST, (u16)(CAR_BASE + 32), (s16)(x - 4), (s16)(y - 8), 0);
    else put_spr(SPR_GHOST, (u16)(CAR_BASE + 33), (s16)(x - 4), (s16)(y - 8), 0);
}

/* stage progress: 48 px on the clock row (cols 8-13), ticks at the splits */
static void hud_progress(void) {
    u8 p, k, n;
    u32 carz;
    carz = camz + PLAYER_Z;
    if (carz >= (u32)S->len) p = 48;
    else p = (u8)(carz * 48UL / S->len);
    if (p == prog_last) return;
    prog_last = p;
    for (k = 0; k < 6; k++) {
        n = 0;
        if (p > (u8)(k << 3)) n = (u8)(p - (k << 3));
        if (n > 8) n = 8;
        if (k == 2 || k == 4) n = (u8)(n + 9);
        PutTile(SCR_1_PLANE, PAL_PROG, (u8)(8 + k), MAP_TIME, (u16)(T_PROG + n));
    }
}

/* split boxes at 1/3 and 2/3: "SPLIT 1", your time, and with a ghost the
   gap to it (green ahead, red behind) */
static void draw_split(u8 n, u16 fr) {
    char t[8];
    u8 i, pal;
    u16 d, g;
    for (i = 0; i < 15; i++) {
        PutTile(SCR_1_PLANE, PAL_BOX, i, MAP_BOX + 1, T_BLACK);
        PutTile(SCR_1_PLANE, PAL_BOX, i, MAP_BOX + 2, T_BLACK);
    }
    put_text(4, MAP_BOX + 1, "SPLIT", PAL_BOX);
    t[0] = (char)('1' + n); t[1] = 0;
    put_text(10, MAP_BOX + 1, t, PAL_BOX);
    fmt_time(t, fr); t[6] = 0;
    if (ghost_ok && g_n[stage] && g_split[stage][n]) {
        put_text(1, MAP_BOX + 2, t, PAL_BOXW);
        g = g_split[stage][n];
        if (fr > g) { d = (u16)(fr - g); t[0] = '+'; pal = PAL_BOXR; }
        else { d = (u16)(g - fr); t[0] = '-'; pal = PAL_BOXG; }
        d = (u16)(d / 6);
        if (d > 999) d = 999;
        t[1] = (char)('0' + d / 100);
        t[2] = (char)('0' + d / 10 % 10);
        t[3] = '.';
        t[4] = (char)('0' + d % 10);
        t[5] = 0;
        if (t[1] == '0') { t[1] = t[0]; t[0] = ' '; }
        put_text(9, MAP_BOX + 2, t, pal);
    } else put_text(4, MAP_BOX + 2, t, PAL_BOXW);
}

static void splits(void) {
    u32 at;
    if (split_t) split_t--;
    if (split_n >= 2 || !started) return;
    at = (u32)S->len * (split_n + 1) / 3;
    if (camz + PLAYER_Z < at) return;
    r_split[split_n] = race_fr;
    draw_split(split_n, race_fr);
    split_n++;
    split_t = SPLIT_T;
    box_on = 1;
    box_note = 0xFF;                       /* the pace note redraws after */
    gsfx(SFX_LAP);
}

/* the split: when did the ghost pass the point you're at now?
   +s.d behind (red), -s.d ahead (green) */
static void hud_split(void) {
    u16 carz, tg, dz, d;
    u8 pal, i;
    char t[6];
    if (!ghost_ok || !g_n[stage] || !started || (race_fr & 7)) return;
    carz = (u16)(camz + PLAYER_Z);
    while (gd_i < g_n[stage] && gd_z + ((u16)g_dz[stage][gd_i] << 1) <= carz) { gd_z = (u16)(gd_z + ((u16)g_dz[stage][gd_i] << 1)); gd_i++; }
    if (gd_i >= g_n[stage]) tg = g_time[stage];
    else {
        dz = (u16)((u16)g_dz[stage][gd_i] << 1);
        tg = (u16)(gd_i << G_EVERY_SH);
        if (dz) tg = (u16)(tg + (u16)((u16)(carz - gd_z) << G_EVERY_SH) / dz);
    }
    if (race_fr >= tg) { d = (u16)(race_fr - tg); t[0] = '+'; pal = PAL_BEHIND; }
    else { d = (u16)(tg - race_fr); t[0] = '-'; pal = PAL_AHEAD; }
    d = (u16)(d / 6);
    if (d > 999) d = 999;
    t[1] = (char)('0' + d / 100);
    t[2] = (char)('0' + d / 10 % 10);
    t[3] = '.';
    t[4] = (char)('0' + d % 10);
    if (t[1] == '0') { t[1] = t[0]; t[0] = ' '; }
    t[5] = 0;
    for (i = 0; i < 5; i++) PutTile(SCR_1_PLANE, pal, (u8)(14 + i), MAP_TIME, (u16)(u8)t[i]);
}

/* ---- loading ------------------------------------------------------------ */
static void load_common(void) {
    InstallTileSetAt(road_tiles, N_ROAD * 8, TILE_BASE);
    InstallTileSetAt(ui_tiles, N_UI * 8, UI_BASE);
    SetColors(SCR_1_PLANE, PAL_TXT, RGB(4, 4, 7), RGB(4, 4, 7), RGB(15, 15, 15));
    SetColors(SCR_1_PLANE, PAL_HI, RGB(4, 4, 7), RGB(4, 4, 7), RGB(15, 13, 3));
    SetColors(SCR_1_PLANE, PAL_BOX, RGB(1, 1, 2), RGB(15, 13, 2), RGB(15, 15, 15));
    SetColors(SCR_1_PLANE, PAL_BOXW, RGB(1, 1, 2), RGB(15, 15, 15), RGB(15, 15, 15));
    SetColors(SCR_1_PLANE, PAL_TACH, RGB(1, 1, 2), RGB(1, 4, 1), RGB(3, 14, 3));
    SetColors(SCR_1_PLANE, PAL_TACH + 1, RGB(1, 1, 2), RGB(4, 4, 1), RGB(15, 13, 2));
    SetColors(SCR_1_PLANE, PAL_TACH + 2, RGB(1, 1, 2), RGB(4, 1, 1), RGB(15, 3, 2));
    SetColors(SCR_1_PLANE, PAL_PROG, RGB(3, 3, 4), RGB(15, 13, 2), RGB(15, 15, 15));
    SetColors(SCR_1_PLANE, PAL_BOXG, RGB(1, 1, 2), RGB(4, 15, 4), RGB(4, 15, 4));
    SetColors(SCR_1_PLANE, PAL_BOXR, RGB(1, 1, 2), RGB(15, 5, 4), RGB(15, 5, 4));
    SetColors(SPRITE_PLANE, 3, RGB(14, 2, 2), RGB(2, 11, 3), RGB(15, 15, 15));
    SetColors(SCR_1_PLANE, PAL_AHEAD, RGB(4, 4, 7), RGB(4, 4, 7), RGB(4, 15, 4));
    SetColors(SCR_1_PLANE, PAL_BEHIND, RGB(4, 4, 7), RGB(4, 4, 7), RGB(15, 5, 4));
}

/* each channel +4, to 15 */
static u16 lighten(u16 c) {
    u16 r, g, b;
    r = (u16)(c & 15); g = (u16)((c >> 4) & 15); b = (u16)((c >> 8) & 15);
    r = (u16)(r + 4); if (r > 15) r = 15;
    g = (u16)(g + 4); if (g > 15) g = 15;
    b = (u16)(b + 4); if (b > 15) b = 15;
    return (u16)(r | (g << 4) | (b << 8));
}

static void load_stage(u8 s) {
    u16 i;
    u16 *map;
    stage = s;
    S = &stages[s];
    __asm(" di");
    grad = S->grad;
    __asm(" ei");
    SetColors(SCR_1_PLANE, PAL_ROAD, S->road_a, S->ground_a, S->verge);
    verge_a = S->verge;
    verge_b = lighten(S->verge);
    InstallTileSetAt(S->sky_tiles, S->n_sky * 8, SKY_BASE);
    map = SCROLL_PLANE_2;
    for (i = 0; i < 1024; i++) map[i] = 0;
    for (i = 0; i < 160; i++) map[i] = S->sky_map[i];
    SetColors(SCR_2_PLANE, 0, S->hz1, S->hz2, S->hz3);
    InstallTileSetAt(S->scen_tiles, S->n_scen * 8, SCEN_BASE);
    SetColors(SPRITE_PLANE, 1, S->spal[0][0], S->spal[0][1], S->spal[0][2]);
    SetColors(SPRITE_PLANE, 2, S->spal[1][0], S->spal[1][1], S->spal[1][2]);
    SetBackgroundColour(S->grad[0]);
}

static void load_car(u8 c) {
    car = c;
    C = &cars[c];
    InstallTileSetAt(C->tiles, N_CAR_TILES * 8, CAR_BASE);
    SetColors(SPRITE_PLANE, 0, C->col[0], C->col[1], C->col[2]);
}

static void reset_run(void) {
    camz = 0; zfrac = 0; speed = 0; px = 0; slip = 0; gear = 0; shifting = 0;
    rpm = 1000; sky_x = 0; frame_c = 0;
    started = 0; done = 0; cd_t = 0; race_fr = 0;
    note_i = 0; box_note = 0xFF; box_band = 0; box_on = 0; obj_i = 0;
    r_n = 0; r_lastz = PLAYER_Z; gh_i = 0; gh_z = PLAYER_Z;
    gd_i = 0; gd_z = PLAYER_Z;
    split_n = 0; split_t = 0; prog_last = 0xFF; r_split[0] = 0; r_split[1] = 0;
    car_setup();
}

/* ======================================================================
 * Menus and records
 * ==================================================================== */
#define GAME_TITLE "SOUTHERN CROSS"
#define ST_TITLE    0
#define ST_CAR      1
#define ST_STAGE    2
#define ST_RACE     3
#define ST_RESULT   4
#define ST_RECORDS  5
#define N_REC       5
#define NO_TIME     0xFFFF

typedef struct { u16 frames; u8 car; char init[3]; } RECORD;
static RECORD rec[N_STAGES][N_REC];
static char last_init[3];
static u8 cursor, redraw, timer, ini_pos, rec_slot;
static u16 anim;
static char ini[3];
static const u8 konami[10] = {J_UP, J_UP, J_DOWN, J_DOWN, J_LEFT, J_RIGHT, J_LEFT, J_RIGHT, J_B, J_A};
static u8 kpos;

/* default best times: 1st is ~1.5 s under the autopilot's best car on that
   stage (sim: 66.0, 63.7, 65.7 s), then 3 s apart */
static const u16 def_time[N_STAGES] = {3870, 3730, 3850};
static const char def_init[N_REC][3] = {
    {'S','N','K'}, {'U','4','2'}, {'K','I','W'}, {'D','N','G'}, {'W','M','B'}};
static const u8 def_car[N_REC] = {1, 0, 0, 1, 2};

static void records_init(void) {
    u8 s, i, j;
    for (s = 0; s < N_STAGES; s++) {
        for (i = 0; i < N_REC; i++) {
            rec[s][i].frames = (u16)(def_time[s] + i * 180);
            rec[s][i].car = def_car[i];
            for (j = 0; j < 3; j++) rec[s][i].init[j] = def_init[i][j];
        }
        g_n[s] = 0;
    }
    last_init[0] = 'A'; last_init[1] = 'A'; last_init[2] = 'A';
}

static void cls(void) {
    u16 i;
    u16 *map;
    map = SCROLL_PLANE_1;
    for (i = 0; i < 1024; i++) map[i] = (u16)(' ' | (PAL_TXT << 9));
}
static void txt(u8 x, u8 y, const char *t, u8 pal) { PrintString(SCR_1_PLANE, pal, x, y, t); }
static void txtc(u8 y, const char *t, u8 pal) {
    u8 n;
    n = slen(t);
    if (n > 20) n = 20;
    txt((u8)((20 - n) >> 1), y, t, pal);
}

static void time_str(char *t, u16 fr) {
    if (fr == NO_TIME) { t[0] = '-'; t[1] = ':'; t[2] = '-'; t[3] = '-'; t[4] = '.'; t[5] = '-'; }
    else fmt_time(t, fr);
    t[6] = 0;
}

static void bar(u8 x, u8 y, u8 n) {
    u8 i;
    for (i = 0; i < 8; i++) {
        if (i < n) PutTile(SCR_1_PLANE, PAL_TXT, (u8)(x + i), y, T_BAR);
        else PutTile(SCR_1_PLANE, PAL_TXT, (u8)(x + i), y, (u16)(T_BAR + 1));
    }
}

static void enter_attract(void);
static void enter_race(void);

static void menu_mode(void) {
    below = RGB(1, 1, 3);
    flat_tables();
    cls();
    sprites_off();
    box_on = 0;
}

static void go(u8 st) {
    state = st;
    cursor = 0;
    redraw = 1;
    timer = 0;
    game_snd = 0;
    if (st == ST_TITLE) enter_attract();
    else menu_mode();
}

/* the car-select screen shows all three: their straight frames go into the
   scenery tiles (no scenery in menus) */
static void load_car_previews(void) {
    u8 c;
    for (c = 0; c < N_CARS; c++)
        InstallTileSetAt(cars[c].tiles, 6 * 8, (u16)(SCEN_BASE + c * 6));
    SetColors(SPRITE_PLANE, 1, cars[0].col[0], cars[0].col[1], cars[0].col[2]);
    SetColors(SPRITE_PLANE, 2, cars[1].col[0], cars[1].col[1], cars[1].col[2]);
    SetColors(SPRITE_PLANE, 3, cars[2].col[0], cars[2].col[1], cars[2].col[2]);
}

static void draw_car_select(void) {
    u8 i, x;
    char t[14];
    txtc(1, "SELECT CAR", PAL_TXT);
    for (i = 0; i < N_CARS; i++) {
        x = (u8)(2 + i * 6);
        if (i == car) { txt(x, 3, "---", PAL_HI); txt(x, 7, "---", PAL_HI); }
        else { txt(x, 3, "   ", PAL_TXT); txt(x, 7, "   ", PAL_TXT); }
    }
    txt(0, 9, "                    ", PAL_TXT);
    t[0] = '<'; t[1] = ' ';
    for (i = 0; C->name[i]; i++) t[2 + i] = C->name[i];
    t[2 + i] = ' '; t[3 + i] = '>'; t[4 + i] = 0;
    txtc(9, t, PAL_HI);
    txt(2, 11, "SPEED", PAL_TXT);  bar(10, 11, C->bars[0]);
    txt(2, 12, "ACCEL", PAL_TXT);  bar(10, 12, C->bars[1]);
    txt(2, 13, "GRIP", PAL_TXT);   bar(10, 13, C->bars[2]);
    txt(0, 15, "                    ", PAL_TXT);
    if (manual) txtc(15, "GEARS: MANUAL", PAL_HI);
    else txtc(15, "GEARS: AUTO", PAL_HI);
    txtc(17, "UP/DN GEARS  A: GO", PAL_TXT);
}

static void car_sprites(void) {
    u8 i;
    for (i = 0; i < N_CARS; i++)
        place_car((u8)(i * 6), (u16)(SCEN_BASE + i * 6), (s16)(16 + i * 48), 34, (u8)(i + 1));
}

static void draw_stage_select(void) {
    char t[22];
    u8 i, n;
    txtc(1, "SELECT STAGE", PAL_TXT);
    txt(0, 9, "                    ", PAL_TXT);
    n = slen(S->name);
    t[0] = '<'; t[1] = ' ';
    for (i = 0; i < n; i++) t[2 + i] = S->name[i];
    t[2 + n] = ' '; t[3 + n] = '>'; t[4 + n] = 0;
    txtc(9, t, PAL_HI);
    txt(0, 11, "                    ", PAL_TXT);
    txtc(11, S->sub, PAL_TXT);
    txt(0, 13, "                    ", PAL_TXT);
    t[0] = 'B'; t[1] = 'E'; t[2] = 'S'; t[3] = 'T'; t[4] = ' ';
    time_str(t + 5, rec[stage][0].frames);
    txtc(13, t, PAL_TXT);
    txt(0, 15, "                    ", PAL_TXT);
    if (ghost_ok && g_n[stage]) {
        t[0] = 'G'; t[1] = 'H'; t[2] = 'O'; t[3] = 'S'; t[4] = 'T'; t[5] = ' ';
        time_str(t + 6, g_time[stage]);
        txtc(15, t, PAL_HI);
    }
    txtc(17, "A: RACE  B: BACK", PAL_TXT);
}

static void draw_result(void) {
    char t[22];
    u8 i;
    txtc(2, "STAGE COMPLETE", PAL_TXT);
    txtc(4, S->name, PAL_HI);
    txt(4, 7, "TIME", PAL_TXT);
    time_str(t, race_fr); txt(10, 7, t, PAL_HI);
    if (rec_slot < N_REC) {
        t[0] = (char)('1' + rec_slot); t[1] = 0;
        txt(4, 9, "PLACE", PAL_TXT); txt(10, 9, t, PAL_TXT);
    }
    if (ghost_ok && new_ghost) txtc(18, "NEW GHOST", PAL_HI);
    if (ini_pos < 3) {
        txtc(11, "NEW BEST TIME!", PAL_HI);
        txt(4, 13, "ENTER", PAL_TXT);
        for (i = 0; i < 3; i++) {
            t[0] = ini[i]; t[1] = 0;
            if (i == ini_pos) txt((u8)(11 + i * 2), 13, t, PAL_HI);
            else txt((u8)(11 + i * 2), 13, t, PAL_TXT);
        }
        txt(0, 16, "                    ", PAL_TXT);
        txtc(16, "UP/DN  A: NEXT", PAL_TXT);
    } else {
        txt(0, 11, "                    ", PAL_TXT);
        txt(0, 13, "                    ", PAL_TXT);
        if (rec_slot < N_REC) txtc(11, "RECORD SAVED", PAL_HI);
        txt(0, 16, "                    ", PAL_TXT);
        txt(1, 16, "RETRY", PAL_TXT);
        txt(7, 16, "STAGES", PAL_TXT);
        txt(14, 16, "TIMES", PAL_TXT);
        if (cursor == 0) txt(1, 16, "RETRY", PAL_HI);
        if (cursor == 1) txt(7, 16, "STAGES", PAL_HI);
        if (cursor == 2) txt(14, 16, "TIMES", PAL_HI);
    }
}

static void draw_records(void) {
    char t[22];
    u8 i, j;
    RECORD *r;
    for (i = 0; i < 19; i++) txt(0, i, "                    ", PAL_TXT);
    txtc(1, "BEST TIMES", PAL_TXT);
    txtc(2, S->name, PAL_HI);
    for (i = 0; i < N_REC; i++) {
        r = &rec[stage][i];
        t[0] = (char)('1' + i); t[1] = ' ';
        t[2] = r->init[0]; t[3] = r->init[1]; t[4] = r->init[2]; t[5] = ' ';
        time_str(t + 6, r->frames);
        t[12] = ' ';
        for (j = 0; j < 3; j++) t[13 + j] = cars[r->car].name[j];
        t[16] = 0;
        if (i == 0) txt(2, (u8)(8 + (i << 1)), t, PAL_HI);
        else txt(2, (u8)(8 + (i << 1)), t, PAL_TXT);
    }
    txtc(18, "< >: STAGE  B: BACK", PAL_TXT);
}

/* QR hook (DESIGN: records), stubbed: shows nothing yet */
void qr_show(const char *payload) { (void)payload; }

static void finish_run(void) {
    u8 i, j;
    new_ghost = 0;
    ghost_keep();
    rec_slot = N_REC;
    for (i = 0; i < N_REC; i++) if (race_fr < rec[stage][i].frames) { rec_slot = i; break; }
    for (i = 0; i < 3; i++) ini[i] = last_init[i];
    if (rec_slot < N_REC) ini_pos = 0; else ini_pos = 3;
    (void)j;
    go(ST_RESULT);
}

static void store_record(void) {
    u8 i;
    for (i = N_REC - 1; i > rec_slot; i--) rec[stage][i] = rec[stage][i - 1];
    rec[stage][rec_slot].frames = race_fr;
    rec[stage][rec_slot].car = car;
    for (i = 0; i < 3; i++) { rec[stage][rec_slot].init[i] = ini[i]; last_init[i] = ini[i]; }
}

/* ---- the race ----------------------------------------------------------- */
static void lights_pal(void) {
    /* colour 3 is the sprite text (and the unlit lamp): white, but navy on
       the snow stage, where white text vanished */
    if (S == &stages[2]) SetColors(SPRITE_PLANE, 3, RGB(14, 2, 2), RGB(2, 11, 3), RGB(1, 2, 6));
    else SetColors(SPRITE_PLANE, 3, RGB(14, 2, 2), RGB(2, 11, 3), RGB(15, 15, 15));
}

static void enter_race(void) {
    sprites_off();
    load_stage(stage);
    lights_pal();
    below = S->grad[159];                  /* sky down to the ground past a crest */
    load_car(car);
    race_map();
    reset_run();
    build_tables(0);
    build_tables(1);
    state = ST_RACE;
    game_snd = 1;
}

/* the autopilot (attract mode): the fastest speed a bend allows before
   the rear lets go, a little over (it likes a slide); brake for the next
   call from 700 out; steer the inside line */
static u16 bend_speed(s8 cv) {
    u8 a;
    u32 v;
    a = (u8)absv(cv);
    if (a == 0) return C->top;
    v = (u32)hlim * 256UL * 9UL / ((u32)a * 8UL);
    if (v > C->top) v = C->top;
    return (u16)v;
}

static u8 autopilot(void) {
    u8 pad, i;
    s8 cv;
    u16 target, d, v;
    s16 want;
    u32 carz;
    pad = 0;
    carz = camz + PLAYER_Z;
    cv = curve_at(carz);
    target = bend_speed(cv);
    for (i = note_i; i < S->n_notes && i < note_i + 2; i++) {
        if ((u32)S->note_z[i] < carz) continue;
        d = (u16)((u32)S->note_z[i] - carz);
        if (d < 700) {
            v = bend_speed(curve_at((u32)S->note_z[i] + 20));
            v = (u16)(v + (d >> 1));               /* brake late */
            if (v < target) target = v;
        }
    }
    if ((u16)speed < target) pad = J_A;
    else if ((u16)speed > target + 150) pad = J_B;
    want = (s16)(cv * 22);
    if (px < want - 20) pad = (u8)(pad | J_RIGHT);
    if (px > want + 20) pad = (u8)(pad | J_LEFT);
    return pad;
}

static void place_lights(void) {
    u8 k;
    u16 tl;
    u8 n;
    n = SPR_TEXT;
    if (cd_t < CD_GO + 60) {
        for (k = 0; k < 3; k++) {
            if (started) tl = T_LIGHT_GREEN;
            else if (cd_t >= (u8)((u16)k * CD_LIGHT)) tl = T_LIGHT_RED;
            else tl = T_LIGHT_OFF;
            put_spr(n++, tl, 76, (s16)(44 + k * 10), 3);
        }
    }
    nxt = n;
    if (!started) spr_text((s16)(80 - (slen(S->name) << 2)), 80, S->name);
    if (done) spr_text(56, 70, "FINISH");
    while (nxt < N_SPR) pend[nxt++].on = 0;
}

static void race_frame(u8 pad, u8 press, u8 back) {
    if (!started) {
        if (cd_t == 0 || cd_t == CD_LIGHT || cd_t == CD_LIGHT * 2) gsfx(SFX_LIGHT);
        cd_t++;
        if (cd_t >= CD_GO) { started = 1; gsfx(SFX_GO); }
    } else if (cd_t < CD_GO + 60) cd_t++;
    if (started && !done) race_fr++;
    physics(pad, press);
    if (started && !done) ghost_record();
    if (!done && camz + PLAYER_Z >= (u32)S->len) { done = 1; gsfx(SFX_FINISH); timer = 0; }
    splits();
    pace_notes();
    build_tables(back);
    place_car(SPR_CAR, (u16)(CAR_BASE + frame_c * 6), 68, 118, 0);
    place_ghost();
    place_scenery(N_WORLD);
    place_lights();
    hud_time();
    hud_progress();
    hud_split();
    hud_bar();
}

/* ---- title: attract mode ----------------------------------------------- */
static void lights_pal(void);
static void enter_attract(void) {
    sprites_off();
    load_stage(stage);
    lights_pal();
    below = S->grad[159];
    load_car((u8)(stage % (u16)N_CARS));
    race_map();
    reset_run();
    started = 1; cd_t = CD_GO + 60;
    build_tables(0);
    build_tables(1);
}

static void attract_frame(u8 back) {
    race_fr++;
    physics(autopilot(), 0);
    pace_notes();
    build_tables(back);
    place_car(SPR_CAR, (u16)(CAR_BASE + frame_c * 6), 68, 118, 0);
    pend[SPR_GHOST].on = 0;
    place_scenery(18);                     /* title text takes 30-63 */
    nxt = SPR_WORLD + 18;
    spr_text(24, 52, GAME_TITLE);
    spr_text(60, 64, "RALLY");
    if (cursor == 0) spr_text(48, 84, "> START");
    else spr_text(48, 84, "> TIMES");
    if (ghost_ok) spr_text(52, 96, "GHOST ON");
    while (nxt < N_SPR) pend[nxt++].on = 0;
    hud_time();
    hud_bar();
    if (camz + PLAYER_Z >= (u32)S->len) {          /* next stage */
        stage = (u8)((stage + 1) % (u16)N_STAGES);
        enter_attract();
    }
}

static void menu_input(u8 press) {
    if (press & (J_UP | J_DOWN | J_LEFT | J_RIGHT)) sfx(SFX_MOVE);
    if (press & (J_A | J_B)) sfx(SFX_OK);
    switch (state) {
    case ST_TITLE:
        if (press) {
            if (press == konami[kpos]) kpos++;
            else if (press == konami[0]) kpos = 1;
            else kpos = 0;
            if (kpos == 10) { kpos = 0; ghost_ok = 1; sfx(SFX_FINISH); break; }
        }
        if (press & (J_UP | J_DOWN)) cursor = (u8)(cursor ^ 1);
        if (press & J_A) {
            if (cursor == 0) { go(ST_CAR); load_car(car); load_car_previews(); }
            else go(ST_RECORDS);
        }
        break;
    case ST_CAR:
        if (press & J_LEFT)  { load_car((u8)((car + N_CARS - 1) % (u16)N_CARS)); redraw = 1; }
        if (press & J_RIGHT) { load_car((u8)((car + 1) % (u16)N_CARS)); redraw = 1; }
        if (press & (J_UP | J_DOWN)) { manual = (u8)(manual ^ 1); redraw = 1; }
        if (press & J_A) { go(ST_STAGE); load_stage(stage); }
        if (press & J_B) go(ST_TITLE);
        break;
    case ST_STAGE:
        if (press & J_LEFT)  { load_stage((u8)((stage + N_STAGES - 1) % (u16)N_STAGES)); redraw = 1; }
        if (press & J_RIGHT) { load_stage((u8)((stage + 1) % (u16)N_STAGES)); redraw = 1; }
        if (press & J_A) enter_race();
        if (press & J_B) { go(ST_CAR); load_car_previews(); }
        break;
    case ST_RESULT:
        if (ini_pos < 3) {
            if (press & J_UP)   { ini[ini_pos]++; if (ini[ini_pos] > 'Z') ini[ini_pos] = 'A'; redraw = 1; }
            if (press & J_DOWN) { ini[ini_pos]--; if (ini[ini_pos] < 'A') ini[ini_pos] = 'Z'; redraw = 1; }
            if ((press & J_B) && ini_pos > 0) { ini_pos--; redraw = 1; }
            if (press & J_A) { ini_pos++; if (ini_pos == 3) store_record(); redraw = 1; }
        } else {
            if (press & J_LEFT)  { cursor = (u8)((cursor + 2) % 3U); redraw = 1; }
            if (press & J_RIGHT) { cursor = (u8)((cursor + 1) % 3U); redraw = 1; }
            if (press & J_A) {
                if (cursor == 0) enter_race();
                else if (cursor == 1) { go(ST_STAGE); load_stage(stage); }
                else go(ST_RECORDS);
            }
        }
        break;
    case ST_RECORDS:
        if (press & J_LEFT)  { load_stage((u8)((stage + N_STAGES - 1) % (u16)N_STAGES)); redraw = 1; }
        if (press & J_RIGHT) { load_stage((u8)((stage + 1) % (u16)N_STAGES)); redraw = 1; }
        if (press & J_B) go(ST_TITLE);
        break;
    }
}

static void menu_draw(void) {
    if (!redraw) return;
    redraw = 0;
    switch (state) {
    case ST_CAR:     draw_car_select();   break;
    case ST_STAGE:   draw_stage_select(); break;
    case ST_RESULT:  draw_result();       break;
    case ST_RECORDS: draw_records();      break;
    }
}

void main(void) {
    u8 pad, prev, press, vb, back;

    InitNGPC();
    SysSetSystemFont();
    ClearScreen(SCR_1_PLANE);
    ClearScreen(SCR_2_PLANE);
    load_common();
    sound_init();
    records_init();
    stage = 0; car = 0; manual = 0; ghost_ok = 0;
    S = &stages[0]; C = &cars[0];
    grad = stages[0].grad;
    front = 0; ras_adj = 1; raster_on = 1;
    go(ST_TITLE);
    isr_x = tab_x[0]; isr_y = tab_y[0]; isr_c1 = tab_c1[0]; isr_c2 = tab_c2[0]; isr_c3 = tab_c3[0];
    isr_hz = tab_hz[0]; isr_goff = tab_goff[0];
    raster_start();

    prev = 0; anim = 0;
    WaitVsync();
    while (1) {
        /* V-blank: show last frame's tables, prime line 0 */
        front = (u8)(front ^ 1);
        isr_x = tab_x[front]; isr_y = tab_y[front];
        isr_c1 = tab_c1[front]; isr_c2 = tab_c2[front]; isr_c3 = tab_c3[front];
        isr_hz = tab_hz[front]; isr_goff = tab_goff[front];
        isr_below = below;
        R_SCR1_X = tab_x[front][0];
        R_SCR1_Y = tab_y[front][0];
        R_COL1 = tab_c1[front][0];
        R_COL2 = tab_c2[front][0];
        R_COL3 = tab_c3[front][0];
        BG_PAL = grad[(u8)(0 + isr_goff)];
        R_SCR2_X = (u8)(sky_x >> 8);
        R_SCR2_Y = (u8)(40 - isr_hz);
        apply_sprites();
        sfx_flush();

        pad = JOYPAD;
        press = (u8)(pad & (u8)~prev);
        prev = pad;
        anim++;
        back = (u8)(front ^ 1);

        if (state == ST_RACE) {
            if (press & J_OPTION) go(ST_STAGE);
            else {
                race_frame(pad, press, back);
                if (done) { timer++; if (timer > 120) finish_run(); }
            }
        } else if (state == ST_TITLE) {
            attract_frame(back);
            menu_input(press);
        } else {
            sky_x = (u16)(sky_x + 24);
            menu_input(press);
            menu_draw();
            if (state == ST_CAR) car_sprites();
        }

        vb = VBCounter;
        while (VBCounter == vb) ;
    }
}
