/* scenario: title (Konami), car select, stage, race 1 on autopilot, initials,
   retry: race 2 starts slower so the ghost of run 1 pulls ahead */
#include "shim/library.h"
#include <string.h>
extern u8 dbg_state(void); extern u8 dbg_auto(void); extern u8 dbg_ini(void);
extern u8 dbg_started(void); extern u16 dbg_racefr(void); extern int dbg_verbose;
int scenario_end = 20000;
static int q[64], nq, qi, hold, gap, phase, run, last_state = -1, entered;
static int render_at[256], nr;
static void push(int b) { q[nq++] = b; }
static void want(int f) { render_at[nr++] = f; }
int scenario_frame(int f) {
    int i;
    for (i = 0; i < nr; i++) if (render_at[i] == f) return 1;
    return 0;
}
int script_pad(int f) {
    u8 st = dbg_state();
    int p = 0, i;
    const char *e = getenv("VERBOSE"); dbg_verbose = e != 0;
    if (st != last_state) {
        entered = f; last_state = st; nq = 0; qi = 0; gap = 20; hold = 0;
        printf("frame %d: state %u\n", f, st);
        if (st == 0 && phase == 0) {                  /* title: Konami, then START */
            int k[10] = {J_UP,J_UP,J_DOWN,J_DOWN,J_LEFT,J_RIGHT,J_LEFT,J_RIGHT,J_B,J_A};
            for (i = 0; i < 10; i++) push(k[i]);
            push(J_A); gap = 300; want(f + 120); want(f + 299); want(f + 400);
            phase = 1;
        }
        if (st == 1) { push(J_RIGHT); push(J_LEFT); push(J_A); want(f + 10); }
        if (st == 2) { push(J_A); want(f + 10); }
        if (st == 3) { run++; if (run == 1) { want(f + 100); want(f + 200); } }
        if (st == 4) { push(J_A); push(J_A); push(J_A); push(J_A); want(f + 5); want(f + 60); }
        if (st == 5) { want(f + 10); push(J_B); }
    }
    if (st == 3) {
        int t = dbg_racefr();
        p = dbg_auto();
        if (run == 2 && t < 150) p &= ~J_A;           /* a slow start: let the ghost go */
        if (run == 1 && (t == 300 || t == 900 || t == 1500 || t == 2100 || t == 2700 || t == 3300)) want(f + 1);
        if (run == 2 && (t == 160 || t == 400 || t == 1290 || t == 1420)) want(f + 1);
        if (run == 2 && t > 2700 && scenario_end == 20000) scenario_end = f + 2;
        return p;
    }
    if (gap > 0) { gap--; return 0; }
    if (qi < nq) {
        if (hold < 2) { hold++; return q[qi]; }
        hold = 0; qi++; gap = 5; return 0;
    }
    return 0;
}
