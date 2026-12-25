# Pro drums

**Status: built (2026-12-25), checked in the game with the keyboard as a kit; not yet with a real kit.** Rock Band 2
Launcher's Mods > Gameplay > "Pro drums" (`rb2_pro_drums`, off as on the console) and, under it, "Yellow cymbal", "Blue
cymbal" and "Green cymbal" (`rb2_pro_cymbal_yellow`, `_blue`, `_green`, on). Code: `src/pro_drums.cpp`.

## What it does

- **The look.** The notes of the yellow, blue and green cymbals are round, in their color, with Overdrive's color too. A
  cymbal turned off has the pad's notes.
- **What is a cymbal.** The charts' own tom markers (PART DRUMS' notes 110, 111 and 112), which Rock Band 2 reads for the
  smashers' effects: a yellow, blue or green note outside a marker is a cymbal. Rock Band Network songs (`UGC_`) without
  one marker were charted without them: they keep the pads.
- **Disco flip.** Where the chart's mix event is `drums<n>d` the hi-hat is on red and the snare on yellow. With the yellow
  cymbal on, the two change places, the hi-hat on the yellow cymbal and the snare on red, and the audio with them. With
  it off they stay as charted. Yellow toms are left alone.
- **The hits.** An Xbox 360 Rock Band kit reports with each hit a pad (right stick click) or a cymbal (right shoulder; the
  D-pad's up with yellow, down with blue). A note hit on the wrong one is a miss, as in Rock Band 3
  (`rb2_pro_drums_strict = false`: both count). Without either signal (the keyboard, a controller, a kit without cymbals)
  both count. The SDK gives the Wii's and the PlayStation 3's kits the same signals (`sdl_input_driver.cpp`).

The settings are read when the first song loads: a change applies at the game's next start.

## Not covered

- Scores and leaderboards are the drums' own: there is no separate pro drums score.
- The meshes are made at run time in place of the drum highway's unused HOPO gems, so a texture mod of the gems applies.
