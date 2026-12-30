# Notes held under others, and chords of uneven notes

**Before:** a Rock Band 2 chord has one length for all its notes, and a note that starts ends the one before. Community
songs made for Clone Hero or YARG hold a note while others are played over it ("disjointed" or "extended" sustains), and
have chords whose notes end one after the other.

**Now**, with `rb2_note_lengths` (on), each note can have its own length, and lasts under those played over it:

- **The look:** a held note has one gem and one tail to its end. Only the new notes come over it.
- **The playing:** the new notes are judged by themselves: the fret of the held one may be down or not. Strums, hammer-ons
  and taps work as without it.
- **Letting go early** ends that note alone, and the rest of its tail goes dim, as any other sustain's. So does an
  overstrum, for all that are held.
- **The points:** each note's by its own length, up to where it is let go or the next note starts.

## In the chart

The text event `[NOTE_LENGTHS]` in `PART GUITAR` or `PART BASS`: the notes of that track end where their own note ends in
the `.mid`, and a sustain shorter than a third of a beat has a tail too. A note held under others is written in pieces: one that
starts at the very tick where its lane's last one ends goes on from it, and is not played again. All other notes end at
least a tick before the next. The importer (`src/song_import.cpp`) writes it so.

Without the event everything is as on the console: the first note that ends is the chord's length.

## How

`src/open_notes.cpp`, with the open notes, whose hooks it shares; its first lines list what it changes. The game's note
has the new lanes and the longest length; the lanes' own lengths, and which are held over, are kept beside it.

## Limits

- After a new note is missed, the note held under it goes on, but brings no points until the next one is hit.
- An open note cannot be in a chord, so it neither is held under others nor has others held under it: they end there.

## Tested

With timed key presses on Expert, in two songs full of held notes: 126 of 126 taps over held notes, and 41 of 41 notes
with the held fret let go each time, are hit; with a wrong fret added to 7 of 55 notes, those 7 are missed. A fret let
go for 50 ms ends the held note, and does not with `rb2_sustain_leniency_ms` at 100. Not tried: a real guitar, two
players.
