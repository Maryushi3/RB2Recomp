# Open notes for guitar and bass

**Before:** Rock Band 2 has no open note (strummed with no fret held). Community songs made for Clone Hero or YARG may
have them; the game ignored those notes.

**Now**, with `rb2_open_notes` (on):

- **The look:** the drums' orange kick bar across the highway. One that need not be strummed (a hammer-on or pull-off) has
  silver front and back edges, like the ends of the hammer-on notes. A sustain is two tails along the highway's edges, where they are in no lane's way. Overdrive and
  missed notes look as they do for the kick.
- **The playing:** strum with no fret held; a fret held is a miss. A strum just before the last fret is let go counts,
  within Mods > Gameplay's strum leniency. Letting go of the last fret plays an open pull-off, and pressing a fret plays a
  hammer-on after an open note. Frets pressed during an open sustain do not end it.
- **The hit:** the highway bounces as on the drums' kick, by the game's own effect for it (`kick_drummer.trig`, which every
  instrument's highway has). With `rb2_open_note_smashers` (launcher: Mods > Gameplay, "Open notes hit all five frets",
  off) all five frets show a hit instead.
- Points, streaks and autoplay treat it as any single note.

## In the chart

As Clone Hero and YARG have them in a `.mid`: the text event `[ENHANCED_OPENS]` in `PART GUITAR` or `PART BASS`, and notes
59 (Easy), 71, 83 and 95 (Expert), one below green. Without the event those notes keep their Rock Band meaning (59 is a
position of the animated hand), so official songs are unaffected.

## How

`src/open_notes.cpp`, whose first lines list the game's functions it changes. An open note is a green one with a mark in a
byte that the game's note leaves unused; only what must know the difference looks at the mark. The judging hooks are the
`RB2Open...` entries of `rb2_functions.toml`. The bar with silver edges is
a shape made in code when a guitar's highway is set up, with the kick bar's own material.

## Limits

- **Chords:** Rock Band cannot judge an open note within a chord; the chord stays without it.
- **Guitar Hero III's controller layout**, where each fret strums by itself, has no way to strum without one: an open note
  is meant to be played there with green. Not confirmed by a test.
- Phase Shift's way of writing open notes (SysEx events) and `.chart` files are not read.

## Tested

With a song made for it and timed key presses, on Expert: guitar and bass, every note hit as charted, open notes missed with
a fret held; hammer-ons and pull-offs both ways, chords, sustains, late release. A disc song on guitar plays as before, and
drums look as before. Not tried: a real guitar, two players, Mods > Gameplay's infinite front end.
