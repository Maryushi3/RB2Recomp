# Tap notes for guitar and bass

**Before:** Rock Band 2 has hammer-ons and pull-offs, which need no strum only while the streak of hits goes on. Community
songs made for Clone Hero or YARG also have taps, which never need one.

**Now**, with `rb2_tap_notes` (on):

- **The look:** the ends of the note are purple instead of silver; an open tap has purple ends and keeps its silver edges.
  Overdrive's gold and white notes have the purple ends too.
- **The playing:** a tap is hit by its frets alone, also after a missed note or an overstrum, and a wrong fret pressed
  before it does no harm. Strumming it counts as well. An open tap is played by letting go of all frets; with none held
  (two in a row), it is strummed.
- Points, streaks and autoplay treat it as any note.

## In the chart

As Clone Hero has them in a `.mid`: note 104 of `PART GUITAR` or `PART BASS` over the notes, for all difficulties. The
Rock Band charts looked at (400) do not use that note.

## How

`src/open_notes.cpp`, with the open notes, whose hooks it shares; its first lines list what it changes. A tap is a hammer-on
with a mark in a byte that the game's note leaves unused. The purple ends are a second widget over the note, with a shape
and a material made in code when a guitar's highway is set up.

## Tested

With timed key presses on Expert: 63 taps in a row hit without a strum, and hit with one for the same score. Pressing frets
at random without a strum hits taps after missed notes, and nothing with `rb2_tap_notes = false`. Not tried: a real guitar,
two players.
