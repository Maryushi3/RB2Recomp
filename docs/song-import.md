# Songs of Clone Hero and YARG

`import_songs` turns a library of Clone Hero's and YARG's songs (folders with a `song.ini` and `notes.chart` or `notes.mid`)
into one folder package of Rock Band 2. It reads the library only.

    cmake --build --preset win-amd64-release --target import_songs
    import_songs LIBRARY PACKAGE [--notes FOLDER] [--only TEXT]

`PACKAGE` goes to `<user data>/0000000000000000/45410869/00000002/<name>`. The game remembers a package's songs by its name:
after another import give the folder a new name, or clear the song cache in the launcher. `PACKAGE/import.tsv` says what
became of each song. `--only` takes the folders whose path has the text in it; `--notes` writes every song's notes, also of
those left out of the package.

## What comes over

- **Guitar, bass** with all levels, open notes, sustains, Overdrive and solos. Which notes are hammered is worked out by the
  source's rules (Clone Hero's gap for .chart, `hopo_frequency` or a third of a beat for .mid, forced notes, taps) and
  written down for each note of Hard and Expert; the game has no such marks for Easy and Medium. Taps stay taps
  ([tap-notes.md](tap-notes.md)). A note held while others start becomes chords of it and those, one after the other, each
  note with its own length ([held-chords.md](held-chords.md)).
  Rhythm guitar is the bass, and keys the guitar, of songs without one.
- **Drums** with cymbals, for [pro drums](pro-drums.md), fills and solos. Five lanes become four. Second-pedal kicks are left
  out. One set of cymbal marks serves all levels: Expert's.
- **Vocals** of .mid songs. A .chart's lyrics have no pitches and are left out. Harmonies are not played.
- **The band's movements**, for charts that lack them (Rock Band's own have hidden notes for them): the drummer's strokes
  from the drum notes, hand by hand, the guitarists' left hands along the neck from the frets, the solo pose in solos, and
  rest in breaks of more than four bars. The hands and pieces are chosen as they mostly are in official charts. Someone
  without a part has nothing to follow. `anim_tempo` goes by the song's average tempo.
- **Sections**, the texts of the song, its picture, and a venue made as for [Rock Band 3's songs](dlc.md).
- **Audio**: a song with a single Vorbis file of 44.1 kHz keeps that file as it is, behind a seek table. Vorbis of another
  rate, Opus, MP3 and songs of several files are decoded, mixed and written as one Vorbis file of 44.1 kHz
  (`src/song_audio.cpp`). Files of drums, bass, guitar and vocals get channels of their own, so a missed note silences
  them; the rest is the backing. In a song of one file all instruments share it, and a missed note silences nothing.
- **Loudness**: each song's is measured (ITU-R BS.1770) and brought to -8.5 LUFS, the middle of Rock Band 3's own songs, by
  the volumes in `songs.dta`. The game ignores volumes above 0, so for a quiet song the scale of the Vorbis file's codebooks
  is raised instead, without encoding it again, as far as its peaks allow. `import.tsv` has the numbers.

## Left as they are

- A note held on while others start ends where the next one starts, and a chord's notes all last as long as its longest:
  Rock Band's charts have neither, and `import.tsv` counts them.
- Open notes within a chord lose the open note: the game cannot judge both.
- Drum hits, and notes of a chord, a few ticks apart (1/48 of a beat) are one.
- `delay` and `Offset` move the notes (positive: later), by the tempo of the first bar.

## In the game

The drums of a song whose instruments share the audio have no channels of their own, for which the game crashed
(`src/mixed_songs.cpp`). Such packages need this build.
