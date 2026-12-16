/* sim.c - PC harness for Southern Cross Rally.
 * Runs the real main.c (registers remapped into R[]), drives it from a
 * script, and renders chosen frames the way the K2GE would: per line, the
 * H-blank ISR runs, then plane 2, plane 1 and sprites are composed from
 * tile RAM, the palettes and the sprite table. */
#include "shim/library.h"
#include <string.h>

u8 R[0x10000] __attribute__((aligned(4)));
u8 sim_joy; u16 sim_bgpal; u16 sim_p1[1024], sim_p2[1024]; Interrupt *sim_hbl;
int played[40];

static u16 tileram[512][8];
static u16 bgcol;
typedef struct { u16 tile; u8 x, y, pal, on; } HSPR;
static HSPR hs[64];
static int frame;

/* ---- framework shims ---- */
#include "font8.inc"
void InitNGPC(void){} void SysSetSystemFont(void){ memcpy(tileram, font8, sizeof font8); }
void ClearScreen(u8 p){ if (p == 1) memset(sim_p1, 0, sizeof sim_p1); else memset(sim_p2, 0, sizeof sim_p2); }
void InstallTileSetAt(const unsigned short T[][8], u16 L, u16 O){
    u16 i, n = (u16)(L / 8);
    for (i = 0; i < n && O + i < 512; i++) memcpy(tileram[O + i], T[i], 16);
    if (O + n > 512) { printf("TILE OVERFLOW %u+%u\n", O, n); exit(1); }
}
static u16 *palp(u8 plane, u8 p) {
    u16 base = plane == 1 ? 0x8280 : (plane == 2 ? 0x8300 : 0x8200);
    return (u16 *)(R + base + p * 8);
}
void SetColors(u8 plane, u8 p, u16 a, u16 b, u16 c){
    u16 *q = palp(plane, p);
    if (p > 15) { printf("PALETTE %u OUT OF RANGE\n", p); exit(1); }
    q[1] = a; q[2] = b; q[3] = c;
}
void SetBackgroundColour(u16 c){ bgcol = c; }
void PutTile(u8 plane, u8 pal, u8 x, u8 y, u16 t){
    if (x >= 32 || y >= 32) { printf("PutTile out of range %u,%u\n", x, y); exit(1); }
    if (plane == 1) sim_p1[y * 32 + x] = (u16)(t | (pal << 9)); else sim_p2[y * 32 + x] = (u16)(t | (pal << 9));
}
void PrintString(u8 plane, u8 pal, u8 x, u8 y, const char *s){ while (*s) { PutTile(plane, pal, x, y, (u8)*s); x++; s++; } }
void SetSprite(u8 n, u16 t, u8 ch, u8 x, u8 y, u8 pal){ (void)ch; if (n >= 64) { printf("SPRITE %u\n", n); exit(1); }
    if (pal > 3) { printf("SPRITE PAL %u\n", pal); exit(1); }
    hs[n].tile = t; hs[n].x = x; hs[n].y = y; hs[n].pal = pal; hs[n].on = 1; }
void UnsetSprite(u8 n){ hs[n].on = 0; }
s32 Multiply32bit(s32 a, s32 b){ return a * b; }
void InstallSoundDriver(void){}
void InstallSounds(const SOUNDEFFECT S[], u8 N){ (void)S; (void)N; }
void PlaySound(u8 n){ if (n < 40) played[n]++; }

/* ---- renderer ---- */
static u8 img[152][160][3];
static void c4(u16 c, u8 *o){ o[0] = (u8)((c & 15) * 17); o[1] = (u8)(((c >> 4) & 15) * 17); o[2] = (u8)(((c >> 8) & 15) * 17); }
static int tpix(u16 tile, int x, int y){ return (tileram[tile & 511][y] >> (14 - 2 * x)) & 3; }
static int plane_px(u16 *map, int px, int py, u8 plane, u16 *col){
    u16 e = map[((py >> 3) & 31) * 32 + ((px >> 3) & 31)];
    int v = tpix((u16)(e & 511), px & 7, py & 7);
    if (!v) return 0;
    *col = palp(plane, (u8)((e >> 9) & 15))[v];
    return 1;
}
void render(const char *path){
    int l, x, i;
    u16 c;
    FILE *f;
    extern u8 dbg_rasadj(void);
    for (l = 0; l < 152; l++) {
        if (l > 0) { R[0x8009] = (u8)(l - dbg_rasadj()); if (sim_hbl) sim_hbl(); }
        for (x = 0; x < 160; x++) {
            u8 *o = img[l][x];
            c4(sim_bgpal, o);
            if (plane_px(sim_p2, (x + R[0x8034]) & 255, (l + R[0x8035]) & 255, 2, &c)) c4(c, o);
            if (plane_px(sim_p1, (x + R[0x8032]) & 255, (l + R[0x8033]) & 255, 1, &c)) c4(c, o);
        }
        for (i = 63; i >= 0; i--) {
            int sy, sx, v;
            if (!hs[i].on) continue;
            sy = (u8)(l - hs[i].y);
            if (sy >= 8) continue;
            for (sx = 0; sx < 8; sx++) {
                int px = (hs[i].x + sx) & 255;
                if (px >= 160) continue;
                v = tpix(hs[i].tile, sx, sy);
                if (v) c4(palp(3, hs[i].pal)[v], img[l][px]);
            }
        }
    }
    f = fopen(path, "wb");
    fprintf(f, "P6 160 152 255\n");
    fwrite(img, 1, sizeof img, f);
    fclose(f);
}

/* ---- script ---- */
extern u8 dbg_state(void);
extern u8 dbg_auto(void);
extern void dbg_print(int f);
extern int script_pad(int f);       /* from the scenario file */
extern int scenario_frame(int f);   /* returns 1 to render this frame */
extern int scenario_end;

void WaitVsync(void){
    char p[64];
    frame++;
    if (scenario_frame(frame)) { sprintf(p, "out/f%05d.ppm", frame); render(p); }
    dbg_print(frame);
    sim_joy = (u8)script_pad(frame);
    if (frame >= scenario_end) {
        int i;
        printf("SOUNDS:");
        for (i = 1; i < 20; i++) if (played[i]) printf(" %d:%d", i, played[i]);
        printf("\n");
        exit(0);
    }
}
u8 sim_tick(void){ static int n; n++; if (n % 2 == 0) WaitVsync(); return (u8)n; }
