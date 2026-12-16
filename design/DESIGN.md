# Southern Cross Rally: design

A time-trial rally game for the Neo Geo Pocket Color. Original IP by Studio So Not Kansai.

You drive one car against the clock on three stages under southern skies, with a co-driver's pace notes flashing up before every bend. The engine is WipeOut Pocket's raster road with one addition: hills.

The prototype is `design/proto/rally.py`. It renders all three stages at 160×152 with an autopilot driving. Its output is in `out/`: `stage1-3.gif`, the stills, `contact.png`, `cars.png` and `scenery.png`.

---

## 1. Scope

| | |
|---|---|
| Mode | Time trial. One car on the stage, no rivals. |
| Stages | 3: Outback, Milford, Antarctica. Reverse stages later. |
| Cars | 3 original rally cars, each with its own handling |
| Length | About 40 to 60 s per stage at first. Longer stages are just more segment data. |
| Records | Top 5 per stage plus best splits, with initials and the QR hook (as in WipeOut) |
| Later | Voice pace notes (DAC samples), more stages, a ghost car |

## 2. Controls

| Button | Action |
|---|---|
| **A** | Accelerate |
| **B** | Brake |
| **Left / Right** | Steer |
| **Down** | Handbrake: kicks the rear out for hairpins (Auto) |
| **Option** | Pause and retire |

**Gearbox:** you choose Auto or Manual on the car-select screen.

| Mode | Gears | Handbrake |
|---|---|---|
| **Auto** (default) | Shifts itself | Down |
| **Manual** | **Up** shifts up, **Down** shifts down | **A + B** together: a flick into the hairpin |

In menus: the D-pad moves, A selects, B goes back.

## 3. What comes from WipeOut Pocket

Reused as-is or nearly so:
- **Raster road:** the H-blank interrupt writes the texture row, X shift and stripe colour each line, double-buffered. The sky gradient comes from the backdrop colour. It runs at 60 fps.
- **Track format:** segments, with `mktex.py` baking tables from the Python prototype.
- **Horizons:** a 3-colour silhouette on scroll plane 2 over a per-line gradient.
- **Sprites at depth:** used for scenery, as the gantry and pads were. The start gantry and lights come over as they are.
- **Front end:** the menus, records with initials, the QR stub, attract mode, the HUD packing and the speed readout.
- **Sound:** the SFX driver and its one-per-frame queue.

Dropped: CPU ships, weapons, the item stack, the barrel roll and lap counting (a stage is point to point).

## 4. Hills: the one engine change

WipeOut maps each screen line below the horizon to a fixed depth, so its road is flat. Southern Cross Rally projects the track instead:

1. Walk the road from the car outward in samples. Each step grows with distance: `dz = 6 + z × 0.035`, fine near the car and coarse far away.
2. Each sample has a world height, from the segments' `slope`, eased in and out so crests are round. Its screen line is `y = horizon + (camera height − ground height) × 64 / z`.
3. **Crest clip:** a sample fills only the lines above the highest line drawn so far. Beyond a crest the road goes out of sight. Down in a dip, the far side rises into view.
4. The filled lines get the same per-line values as now (texture row for the stripe band, X shift, stripe colour), so the ISR doesn't change. Only `build_tables` changes.
5. **Camera pitch:** the horizon line moves up and down with the slope ahead. Climbing tilts the view up. Scroll plane 2's Y follows the horizon, and the sky gradient table is indexed relative to it.

Cost: one sample per few screen lines, with unsigned 16-bit maths as in the optimised WipeOut loop. That's about the same work as now.

**Scenery behind a crest:** each sample also records the clip line at the moment it's drawn. An object is drawn only if its base line isn't below its sample's clip.

## 5. Scenery and fans

Roadside objects are sprites at depth, each at 4 LOD sizes (1, ½, ¼, ⅛). See `scenery.png`.

| Stage | Objects |
|---|---|
| Outback | Gum trees, spinifex, termite mounds, wildlife crossing signs |
| Milford | Beech trees, tree ferns, rock faces with waterfalls |
| Antarctica | Orange-and-white marker poles, ice ridges, penguins |
| All | Fans: groups of spectators in bright jackets, waving, on the bends the track data marks |

- **Placement:** generated from the track: about one object every 70 units on each side, deterministic per stage.
- **Budget:** without rivals, the car (6) and HUD (~20) leave about 38 sprites. That's roughly 6 to 10 objects on screen, by size.
- **Picking:** nearest first, and anything that doesn't fit is dropped.
- **Tiles:** about 12 to 20 a stage for scenery, loaded per stage like the horizons.

## 6. Pace notes

These are generated from the track data, so nothing is written by hand. Each bend's `|curve|` sets the call:

| \|curve\| | Call |
|---|---|
| 1–2 | EASY LEFT / RIGHT |
| 3–4 | LEFT / RIGHT |
| 5 | SHARP |
| 6 | HARD |
| 7+ | HAIRPIN |

- **When:** the call flashes in a box top-centre, with an arrow on the side of the bend, at **100 M** and again at **50 M** (the second flashes faster). It stays up through the last 20 M.
- **Units:** 10 track units = 1 m.
- **Sprites:** the box takes about 14 sprites: an arrow tile plus the font.
- **Later:** a beep from the SFX driver on each flash. Then voice: short DAC samples ("hairpin left") are the planned upgrade.

Crests could get a "CREST" note too. The height data already knows where they are.

## 7. Driving and drift

The physics is WipeOut's model (8.8 fixed point, 60 fps), plus a **slip** state:

- **Load:** `load = |curve| × speed`. Over a bend, the grip limit is `surface grip × car grip`.
- **Slip:** when the load is over the limit, slip builds and the rear steps out. Lifting off mid-bend adds slip. So does **Down** (handbrake), which kicks it out sharply.
- **While sliding:**
  - The corner pushes you out harder.
  - Steering *into* the slide (counter-steer) bleeds the slip off.
  - A held drift keeps more speed through a hairpin than braking to grip-level speed.
- **Car sprites:** drift frames show the body yawed, its side panel and a dust or spray puff (`cars.png`).
- **Walls:** none. Running wide puts you on the verge and the ground, which slows you, as gravel and snow banks do.

| Surface | Grip | Feel |
|---|---|---|
| Outback | sand 0.78 | Loose. Drifts are long and wide. |
| Milford | gravel 0.85 | The most planted. Tight and technical. |
| Antarctica | snow 0.68 | Slides everywhere. Counter-steer early. |

### Gearbox

There are 5 gears, with ratios `3.2, 2.2, 1.6, 1.25, 1.0`.
- **Revs:** `rpm = speed × ratio`. 5th reaches the 7200 rpm redline at the car's top speed, and each gear has a rev limiter.
- **Pull:** each gear pulls hardest mid-range (the torque peaks around 4000 to 5000 rpm). Lower gears pull harder overall.
- **Shifting:** the clutch takes 6 frames, with no drive while it's in.
- **Auto:** shifts up at 6800 rpm and down below 3000. It also drops a gear under braking when the lower gear would stay under 6200 (heel and toe), so hairpins come out in 2nd or 3rd.
- **Manual:** the same model, with you choosing the moment. Shifting at the shift light and dropping a gear early for a hairpin gets slightly faster exits than Auto.

### HUD (bottom bar, see `hairpin_strip.png`)

| Part | Sprites |
|---|---|
| Tach: 12 rising segments, green, then yellow, then red past 6000. The top line flashes red at 6800: the shift light. | 6 |
| Gear: 1 to 5, or N while the clutch is in | 1 |
| A / M (Auto or Manual) | 1 |
| Speed | 3 |
| KM/H | 4 |
| Stage time, top-left | 6 |

The speed readout is `speed / 32`, so top speeds read about 175 to 200 km/h.

## 8. Cars

The art is placeholder, for proportions only. Each car is 24×16, with frames for straight, lean L/R and drift L/R.

| Car | Top | Accel | Grip | Notes |
|---|---|---|---|---|
| **Kiwi** (hatchback, white and blue) | 5800 | 34 | 1.08 | Nimble. The safest on the tight Milford stage. |
| **Dingo** (coupé, orange and red) | 6400 | 28 | 0.96 | Fastest, and slides the most |
| **Wombat** (ute, green and yellow) | 5600 | 30 | 1.15 | Heavy and grippy. Best on snow and sand. |

## 9. Stages

| Stage | Setting | Horizon | Character |
|---|---|---|---|
| **Outback** | Red Centre, Australia | Red mesas under a hot sky | Long straights and big crests into hairpins. Fast. |
| **Milford** | Fiordland, NZ | Steep fiord peaks with snow caps and waterfalls | Climbing switchbacks, the most bends. Technical. |
| **Antarctica** | Ross Ice Shelf | Flat ice and distant peaks under a low sun | Wide and white. Marker poles show the line. Slippery. |

The segment data has 12 to 15 segments per stage. Each is `(length, curve, slope, scenery, fans)`, and the slopes give two or three proper crests per stage.

## 10. Screens and flow

**Title** (attract: an autopilot stage run) → **Car select** → **Stage select** → **Start**.

The start uses WipeOut's three lights, then green. The clock starts on green.

**Checkpoints:** splits at 1/3 and 2/3 of the stage, shown against your best as +/−.

**Finish:** stage time, then the records with initials. **Records** shows the top 5 per stage, and A runs the QR hook on the fastest run.

## 11. Budgets (first estimate)

| | |
|---|---|
| Tiles | Road texture ~180. Horizon ≤ 80 per stage. Scenery ~20 per stage. Car ~3 × 30. Font 128. Arrows, box and lights ~10. Roughly 500 of 512. Tight, the same as WipeOut. Scenery and horizon load per stage. |
| Sprites | Car 6, pace note ~14, HUD ~21 (tach, gear, mode, speed, time), scenery the rest (~23). |
| CPU | The road loop is about the same as WipeOut's. Scenery placement is cheaper than CPU ships. Micro-DMA for the raster is still the big saving to make before adding voice. |

## 12. Ghost (Konami code)

- **Recording.** Every run records one sample every 16 frames: the distance covered (u8) and the lateral position (s8, px/4). That is 420 samples (112 s) per stage, about 2.5 KB of RAM across the three stages plus the run in progress.
- **Keeping it.** A finished run replaces the stored ghost when it is faster. Retiring discards the run.
- **Playback.** The ghost replays its samples with linear interpolation. It is projected through the same per-sample tables as the scenery, so it hides behind crests. It flickers every other frame to read as see-through, and has full, 16x8, 8x4 and 4x2 sizes.
- **Split.** For the point you're at now, it looks up the time the ghost passed it, interpolated within a sample, and refreshes every 8 frames on the clock row.

## 13. Open questions

- Stage length: 1 minute to start, or longer from day one?
- Should a hairpin's 50 M call also show a speed hint ("SLOW")?
- Fans: should hitting them be impossible (they stand back), or a penalty?
- Voice samples: which notes get voiced first?
- Engine note from the revs: the SFX driver plays one-shot effects, so a continuous rev tone needs NeoTracker or a re-triggered short tone. Try it on hardware.
