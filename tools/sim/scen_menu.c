#include "shim/library.h"
extern u8 dbg_state(void);
int scenario_end = 900;
static int seq[][2] = { {200, J_DOWN}, {230, J_A}, {300, J_RIGHT}, {360, J_RIGHT}, {420, J_B}, {480, J_UP}, {500, J_A}, {560, J_DOWN}, {600, J_DOWN}, {660, J_A}, {700, J_LEFT}, {760, J_B} };
int scenario_frame(int f) { return f == 150 || f == 280 || f == 340 || f == 400 || f == 540 || f == 640 || f == 740; }
int script_pad(int f) { int i; for (i = 0; i < 12; i++) if (f >= seq[i][0] && f < seq[i][0] + 2) return seq[i][1]; return 0; }
