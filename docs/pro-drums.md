# Pro drums

**Status: built (2026-12-25), checked in the game with the keyboard as a kit, alone and with two players (a band of drums and guitar, two drummers in a Score Duel); not yet with a real kit.** Rock Band 2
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
- **The hits.** An Xbox 360 Rock Band kit (and a Santroller adapter) reports with each hit a pad (right stick click) or a
  cymbal (right shoulder; the D-pad's up with yellow, down with blue). A cymbal's note needs a cymbal's hit, a pad's note
  one that is not: a hit without either signal (a kit without cymbals, a controller, the keyboard) is a pad's. Whoever
  has no cymbals turns their switches off, or picks drums (`rb2_pro_drums_strict = false`: both count). The SDK gives the
  Wii's and the PlayStation 3's kits the same signals (`sdl_input_driver.cpp`).
- **The hit's effect.** A cymbal that is hit rocks and jumps, with the pads' flash and glass but without the gem's caps and
  debris, as in Rock Band 3. Rock Band 2's own effect for cymbals is nearly the pads', and Deluxe plays the plain one
  instead. The effect is put together from the smasher's own objects; Deluxe's "no flames" and "flashbang" modifiers keep
  theirs, and so do regular drums.
- **The choice.** Before the difficulty a drummer is asked "Drums" or "Pro Drums", as a guitarist is asked guitar or
  bass, and going back asks again (`src/pro_drums_menu.cpp`). The last answer is highlighted, pro drums at first. The
  head to head modes do not ask: the last answer counts.
- **The mark.** In the song list, the difficulties below the album's cover say "pro drum" for the songs whose charts have
  cymbals: Harmonix's, and those of the Rock Band Network's with tom markers, looked up in the packages.
- **Songs charted without markers.** Most of the Rock Band Network's first songs, and a few of Harmonix's, do not tell
  cymbals from toms. The community's markers for them are song updates of
  [Rock Band 3 Deluxe](https://github.com/hmxmilohax/rock-band-3-deluxe) (`_ark/songs/updates/<song>/<song>_update.mid`).
  Those put into the folder `pro_drums` of the user data are read when such a song loads
  (`src/pro_drums_charts.cpp`): the tom markers only, so the notes and the scores stay the song's own. A Network song
  without any keeps pads. None come with the recomp.
- **A model for the cymbals.** With `cymbals.mesh`, `rb2_cymbal.png_xbox`, `rb2_cymbal_ems.png_xbox` and
  `rb2_cymbal_norm.png_xbox` in the same folder `pro_drums`, the cymbals' notes take that model and those textures
  (diffuse, emissive, normal map) in place of the plain round shape. The mesh's format is in `src/pro_drums_charts.cpp`.
  None come with the recomp.
The game's scripts are not replaced: a few commands of `ui/seldiff.dta` and `ui/song_select.dta` are wrapped as the game
reads them.
The settings of the launcher are read once: a change applies at the game's next start.

## Not covered

- Scores and leaderboards are the drums' own: there is no separate pro drums score.
- The meshes are made at run time in place of the drum highway's unused HOPO gems, so a texture mod of the gems applies.
