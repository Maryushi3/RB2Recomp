# Polish letters in song texts

**Status: built and tested (2026-12-29) in the song list (title, artist, album), its alphabetical orders, the difficulty
screen, the title shown when a song starts and the results. Addresses are those of Rock Band 2 Deluxe's executable.**

## Symptom

A song whose title, artist or album has Polish letters shows wrong characters or gaps in their place.

## Cause

- The game's texts have one byte per letter, in the order of ISO 8859-1. That has ó and Ó, but not the other 16 Polish
  letters. Custom songs come in UTF-8 as well as in ISO 8859-1, and the game shows each byte of UTF-8 as a letter.
- The fonts are pictures with a table of 256 letters, and have no Polish ones except ó and Ó.

## Fix

`src/polish_letters.cpp`, on with `rb2_polish_letters` (the default). The 16 letters get codes from 0x80 to 0x9F, which
the fonts and ISO 8859-1 leave unused.

- **Song texts** (`sub_8266EEA0`, which reads the strings of a `songs.dta`): UTF-8 becomes the game's bytes. Letters of
  other languages that the fonts lack become the plain ones (ž is z), typographic quotes and dashes the simple ones.
- **Fonts** (`sub_8220A230`, after a font has loaded): the letters are made from the font's own, so they fit it: the
  accent of é, the dot of ë; the ogonek and the stroke of ł are drawn as thick as the font's stem. They go into the
  picture's free rows, or the picture gets twice as high. Nothing from the game is stored in this repository. Fonts of
  icons only are left alone; a font that can't be changed shows the plain letters.
- **Capitals** (`sub_82281B08`): a text shown in capitals has its Polish letters changed too.
- **Alphabetical order** (`sub_824F75A8`): the game sorts by a table of plain letters, which gets the Polish ones, so
  "Łąka" is under L. ł sorts as l, not after it. The table exists twice in a row, and the game reads the letters from
  0x80 in the first one, because it takes them as negative numbers. Both have to be filled.

## Limits

- The game keeps the texts of each package it has seen in its song cache (`rb2rbdxcache` in the profile), by the
  package's file name. A package that was there before this fix keeps its old texts until the cache is cleared; one edited
  later is noticed by the launcher (see [song-cache.md](song-cache.md)).
- Texts that are pictures are not changed.
- The disc's executable has other addresses for all of the above.
