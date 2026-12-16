/* sound.h - WipeOut Pocket sound effects (Studio So Not Kansai) */
#ifndef SOUND_H
#define SOUND_H
#include "ngpc.h"
#include "library.h"

/* ids are 1-based: PlaySound(1) plays the first row */
#define SFX_LIGHT     1    /* start light, red */
#define SFX_GO        2    /* start light, green */
#define SFX_BOOST     3    /* speed pad / turbo */
#define SFX_PICKUP    4    /* item pad */
#define SFX_ROCKET    5    /* rocket launch */
#define SFX_HIT       6    /* rocket hit */
#define SFX_MINE      7    /* mine dropped */
#define SFX_MINEHIT   8    /* mine hit: dead stop */
#define SFX_LOCK      9    /* CPU lock-on warning */
#define SFX_BUMP     10    /* ship to ship */
#define SFX_ROLL     11    /* barrel roll */
#define SFX_LAP      12    /* crossed the line */
#define SFX_FINISH   13    /* race over, Konami code */
#define SFX_MOVE     14    /* menu move */
#define SFX_OK       15    /* menu select */
#define SFX_WALL     16    /* wall scrape */
#define SFX_SHIELD   17    /* shield up */
#define N_SFX        17

void sound_init(void);
void sfx(u8 id);           /* ask for an effect this frame (highest priority wins) */
void sfx_flush(void);      /* once per frame, in V-blank: hand it to the Z80 */
#endif
