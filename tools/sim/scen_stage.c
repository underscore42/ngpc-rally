/* scenario: STAGE=s CAR=c MAN=0/1 [SHOTS=t1,t2..] - one autopilot run */
#include "shim/library.h"
#include <string.h>
extern u8 dbg_state(void); extern u8 dbg_auto(void); extern u16 dbg_racefr(void);
extern u16 dbg_rpm(void); extern u8 dbg_gear(void); extern u8 dbg_slip(void); extern s16 dbg_px(void);
extern int dbg_verbose;

int scenario_end = 20000;
static int q[64], nq, qi, hold, gap, last_state = -1, phase, shots[32], nshots, maxslip, offroad;
static int want_f[64], nw;
int scenario_frame(int f) { int i; for (i = 0; i < nw; i++) if (want_f[i] == f) return 1; return 0; }
static int env(const char *n, int d) { const char *e = getenv(n); return e ? atoi(e) : d; }
int script_pad(int f) {
    u8 st = dbg_state();
    int p = 0, i;
    dbg_verbose = getenv("VERBOSE") != 0;
    if (st != last_state) {
        last_state = st; nq = 0; qi = 0; gap = 10; hold = 0;
        if (st == 0 && phase == 0) { q[nq++] = J_A; phase = 1;
            if (getenv("SHOTS")) { char b[256], *t; strcpy(b, getenv("SHOTS")); for (t = strtok(b, ","); t; t = strtok(0, ",")) shots[nshots++] = atoi(t); } }
        if (st == 1) { for (i = 0; i < env("CAR", 0); i++) q[nq++] = J_RIGHT; if (env("MAN", 0)) q[nq++] = J_DOWN; q[nq++] = J_A; }
        if (st == 2) { for (i = 0; i < env("STAGE", 0); i++) q[nq++] = J_RIGHT; q[nq++] = J_A; }
        if (st == 4) { printf("RESULT stage %d car %d man %d time %.2f s  maxslip %d offroad %d frames\n",
                               env("STAGE",0), env("CAR",0), env("MAN",0), dbg_racefr() / 60.0, maxslip, offroad); exit(0); }
    }
    if (st == 3) {
        int t = dbg_racefr();
        p = dbg_auto();
        if (dbg_slip() > maxslip) maxslip = dbg_slip();
        if (dbg_px() > 300 || dbg_px() < -300) offroad++;
        if (env("MAN", 0)) {                                  /* a driver's shifting */
            static int lastshift;
            if (f - lastshift > 12) {
                if (dbg_rpm() > 6700 && dbg_gear() < 4 && (p & J_A)) { p |= J_UP; lastshift = f; }
                else if (dbg_gear() > 0 && (dbg_rpm() < 3200 || ((p & J_B) && dbg_rpm() < 4200))) { p |= J_DOWN; lastshift = f; }
            }
            if (p & (J_UP | J_DOWN)) { static int toggle; toggle ^= 1; if (!toggle) p &= ~(J_UP | J_DOWN); }
        }
        { static int cd; if (t == 0) cd++;
          for (i = 0; i < nshots; i++)
              if ((shots[i] > 0 && t == shots[i] * 60) || (shots[i] == 0 && cd == 100)) if (nw < 64) want_f[nw++] = f + 1; }
        if (getenv("RANGE")) { int a = 0, b = 0; sscanf(getenv("RANGE"), "%d,%d", &a, &b);
            if (t >= a * 60 && t < b * 60 && (t & 1) == 0) { if (nw < 64) want_f[nw++] = f + 1; else { nw = 0; want_f[nw++] = f + 1; } } }
        return p;
    }
    if (gap > 0) { gap--; return 0; }
    if (qi < nq) { if (hold < 2) { hold++; return q[qi]; } hold = 0; qi++; gap = 5; }
    return 0;
}
