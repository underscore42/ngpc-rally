/* sim-only: appended to main.c */
u8 dbg_state(void) { return state; }
u8 dbg_auto(void) { return autopilot(); }
u8 dbg_rasadj(void) { return ras_adj; }
u8 dbg_done(void) { return done; }
u8 dbg_started(void) { return started; }
u16 dbg_racefr(void) { return race_fr; }
u8 dbg_ini(void) { return ini_pos; }
int dbg_verbose = 0;
void dbg_print(int f) {
    if (state == ST_RACE && dbg_verbose && (f % 30) == 0)
        printf("f%05d st%u z%6lu/%u spd%5d g%u rpm%4u slip%3u px%4d hz%u t%u gh%u/%u box%u\n", f, state,
               (unsigned long)(camz + PLAYER_Z), S->len, speed, gear + 1, rpm, slip, px, tab_hz[front], race_fr,
               gh_i, g_n[stage], box_on);
}
u16 dbg_rpm(void) { return rpm; }
u8 dbg_gear(void) { return gear; }
u8 dbg_slip(void) { return slip; }
s16 dbg_px(void) { return px; }
