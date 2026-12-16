# Southern Cross Rally

A time-trial rally game for the Neo Geo Pocket Color. Original IP by Studio So Not Kansai.

**Status:** first NGPC build. It is checked on the PC harness (`tools/sim`) but not yet built with cc900 or run in Mednafen or on hardware.

![contact](screenshots/contact.png)

## Play

You drive one car on the stage, against the clock. Three stages of about 4.3 km each (just over a minute): Outback (sand), Milford (gravel) and Antarctica (snow). Three cars: KIWI (hatch, accel), DINGO (coupe, top speed) and WOMBAT (ute, grip).

| Button | Auto (default) | Manual |
|---|---|---|
| A | accelerate | accelerate |
| B | brake | brake |
| Left / Right | steer (counter-steer catches a slide) | same |
| Down | handbrake | shift down |
| Up | none | shift up |
| A + B | none | handbrake |
| Option | retire to stage select | same |

Choose Auto or Manual with Up/Down on the car-select screen.

- **Pace notes** appear in the black box: at 100 M, flashing at 50 M, and steady through the bend.
- **Progress bar** on the clock row, with ticks at the two splits. At each split a box shows SPLIT 1 or SPLIT 2 and your time, plus your gap to the ghost when it's on.
- **Best Times** keeps the top 5 per stage, with defaults to beat.

**Konami code on the title** (Up Up Down Down Left Right Left Right B A) turns on **GHOST ON**. Your fastest finish on each stage is then replayed as a flickering car. The clock row shows a live split against it: green `-1.2` when you're ahead, red `+0.8` when behind. Beat it and the result screen says NEW GHOST. Ghosts are recorded even before you enter the code; they're kept in RAM only, so they clear when you power off.

## Build

`make` in `devkit/ngpc-rally`, the same as WipeOut Pocket. Set `SHOW_IDLE 1` in `src/main.c` to show spare CPU in place of km/h.

- `tools/mkrally.py` regenerates `src/rally_data.c/h`: tiles, stages, scenery, cars and tables.
- `tools/sim/build.sh` builds the PC harness and renders frames.
- `design/` holds the design doc and the Python prototype.
