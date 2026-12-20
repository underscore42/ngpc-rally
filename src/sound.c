/* sound.c - WipeOut Pocket sound effects.
 *
 * The SFX driver runs on the Z80, so effects cost the main CPU nothing.
 * PlaySound() writes one mailbox the Z80 reads each V-blank, so only one
 * new effect can start per frame: sfx() keeps the most important request
 * and sfx_flush() sends it once a frame.
 *
 * Channels 1 and 2 only (channel 0 is contested: SDK says tone, the
 * sound checker says noise - see the ngpc-dev notes). 1 = UI, lights,
 * items; 2 = impacts, boost, rockets.
 *
 * Tone values work like the shipped tables (Blue Print Neo, Air Hockey):
 * the tone steps upward from InitialTone (pitch falls, a "zap"); ToneOWB 1
 * bounces between the limits (a warble). Arrays: not const, sized - cc900.
 */
#include "sound.h"

static const SOUNDEFFECT game_sounds[N_SFX] = {
 /*      Ch Len Rpt  Tone   Step  TSpd OWB  TLo    THi   Vol VS VSpd OWB VLo VHi */
 /* 1 LIGHT  */ { 1,  6, 0, 0x0180,0x0001,8,0, 0x0180,0x0190, 13,2,2,0,0,15 },
 /* 2 GO     */ { 1, 14, 0, 0x00C0,0x0001,8,0, 0x00C0,0x00D0, 15,1,2,0,0,15 },
 /* 3 BOOST  */ { 2, 10, 0, 0x0080,0x0020,1,1, 0x0060,0x0140, 13,1,2,0,0,15 },
 /* 4 PICKUP */ { 1,  6, 0, 0x0180,0x0040,1,1, 0x0080,0x0180, 14,2,1,0,0,15 },
 /* 5 ROCKET */ { 2, 10, 0, 0x0040,0x0030,1,0, 0x0040,0x0300, 14,1,2,0,0,15 },
 /* 6 HIT    */ { 2, 12, 0, 0x0030,0x0006,2,0, 0x0010,0x0080, 15,1,2,0,0,15 },
 /* 7 MINE   */ { 1,  3, 0, 0x0280,0x0040,1,0, 0x0200,0x0400, 10,3,1,0,0,15 },
 /* 8 MINEHIT*/ { 2, 14, 0, 0x0100,0x0020,2,0, 0x0080,0x0380, 15,1,3,0,0,15 },
 /* 9 LOCK   */ { 1,  2, 0, 0x0060,0x0004,1,0, 0x0060,0x0070, 11,4,1,0,0,15 },
 /*10 BUMP   */ { 2,  3, 0, 0x0200,0x0080,1,0, 0x0200,0x0400, 14,4,1,0,0,15 },
 /*11 ROLL   */ { 1,  8, 0, 0x00A0,0x0030,1,1, 0x0080,0x0180, 12,1,2,0,0,15 },
 /*12 LAP    */ { 1,  8, 0, 0x0090,0x0010,2,1, 0x0080,0x00A0, 14,1,2,0,0,15 },
 /*13 FINISH */ { 1, 24, 0, 0x00A0,0x0008,2,1, 0x0070,0x00C0, 15,1,2,1,6,15 },
 /*14 MOVE   */ { 1,  2, 0, 0x0180,0x0040,1,0, 0x0180,0x0200,  9,4,1,0,0,15 },
 /*15 OK     */ { 1,  5, 0, 0x00C0,0x0020,1,1, 0x00A0,0x00E0, 13,2,1,0,0,15 },
 /*16 WALL   */ { 2,  2, 0, 0x0300,0x0080,1,1, 0x0280,0x0380,  8,3,1,0,0,15 },
 /*17 SHIELD */ { 1, 12, 0, 0x0080,0x0010,1,1, 0x0070,0x0090, 12,1,2,1,6,12 }
};

/* which request wins a frame: bigger = more important */
static const u8 prio[N_SFX + 1] = {
    0,
    6, 7,        /* LIGHT GO */
    4, 4,        /* BOOST PICKUP */
    6, 8,        /* ROCKET HIT */
    3, 8,        /* MINE MINEHIT */
    5, 5,        /* LOCK BUMP */
    3,           /* ROLL */
    7, 9,        /* LAP FINISH */
    2, 3,        /* MOVE OK */
    1, 4         /* WALL SHIELD */
};

static u8 pending;

void sound_init(void) {
    InstallSoundDriver();
    /* no WaitVsync between the two (Air Hockey does the same; Blue Print
       waits two - contested in the ngpc-dev notes, settle on hardware) */
    InstallSounds(game_sounds, N_SFX);
    pending = 0;
}

void sfx(u8 id) {
    if (id == 0 || id > N_SFX) return;
    if (pending == 0 || prio[id] >= prio[pending]) pending = id;
}

void sfx_flush(void) {
    if (pending) {
        PlaySound(pending);
        pending = 0;
    }
}
