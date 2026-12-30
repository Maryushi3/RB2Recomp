# Notes held under others, and chords of uneven notes

**Before:** a Rock Band 2 chord has one length for all its notes, and a note that starts ends the one before. Community
songs made for Clone Hero or YARG hold a note while others are played over it ("disjointed" or "extended" sustains), and
have chords whose notes end one after the other.

**Now**, with `rb2_note_lengths` (on), each note of a chord can have its own length:

- **The look:** each has a tail of its own length, or none.
- **The playing:** the sustain goes on as long as the frets of the chord's longest notes are held; the others can be let
  go, and other frets pressed.
- **The points:** each note's by its own length.

A note held under others is written as chords, by the importer (`src/song_import.cpp`): each note that starts is a chord with
the ones still held, whose tails go on from one chord to the next. The held fret stays down, and the next one is strummed or
hammered on over it, as in Clone Hero.

## In the chart

The text event `[NOTE_LENGTHS]` in `PART GUITAR` or `PART BASS`: the notes of that track's chords end where their own note
ends in the `.mid`, and a sustain shorter than a third of a beat has a tail too. Without the event everything is as on the
console: the first note that ends is the chord's length.

## How

`src/open_notes.cpp`, with the open notes, whose hooks it shares; its first lines list what it changes. The game's note
keeps the longest length; the lanes' own are kept beside it.

## Limits

- The held note is part of each chord: letting go of it early misses the chord, where Clone Hero lets the others be played.
- Its head is shown again with each chord, and counts as a note for points.
- An open note cannot be in a chord, so it neither is held under others nor has others held under it: they end there.

## Tested

With timed key presses on Expert, in a song with 864 such chords: 88 notes with 55 of them hit, for the points calculated
from the chart; the next frets pressed 80 ms early do not end the held note. Not tried: a real guitar, two players.
