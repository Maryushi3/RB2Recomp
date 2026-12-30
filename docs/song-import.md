# Songs of Clone Hero and YARG

`import_songs` turns a library of Clone Hero's and YARG's songs (folders with a `song.ini` and `notes.chart` or `notes.mid`)
into one folder package of Rock Band 2. It reads the library only.

## In the launcher

Rock Band 2 Launcher's DLC page, **Import songs…**: choose the library's folder. A few hundred songs take minutes. The
import can be stopped, and nothing changes until it has finished. The library is then listed under "Imported songs" with a
switch and Remove, as other installed packages. **Import again** brings every imported library up to date: only new and
changed songs are converted, and songs that are gone from the library leave the game. Songs that could not be converted are
named with the reason.

The buttons are there when `import_songs.exe` is beside the launcher.

## Packs

Every folder directly in the library's with five songs or more is a pack. In the song list sorted **By location** (Deluxe)
it is a group of its own with the folder's name, and its songs have its icon in every sorting. Rename or move the folders
and import again to arrange them differently; that converts nothing anew. Songs of smaller folders are "Custom Songs".

A pack's icon is the first of these there is:

1. `icon.png` or `icon.jpg` in the pack's folder,
2. the picture that comes with its songs, named as the `icon` of their `song.ini` (`jrb.png`),
3. YARG's own icon for that name, if YARG is installed beside the library's folder or by its launcher. Its icons are read
   from there; none come with this program,
4. the first four covers.

## The program

    cmake --build --preset win-amd64-release --target import_songs
    import_songs LIBRARY --into TITLE
    import_songs LIBRARY PACKAGE [--notes FOLDER] [--only TEXT]

With `--into`, as the launcher runs it, `TITLE` is `<user data>/0000000000000000/45410869`:

- The songs are converted into `TITLE/Importing`. Only then the library's old package is moved to `TITLE/Import replaced`,
  the songs that did not change are moved over from it, and the new one takes its place in `00000002` (or `Disabled DLC`,
  if it was turned off). If a file is in use (the game runs) the old package stays.
- An import that ended halfway, by a power cut for example, is put right by the next one, or when the launcher opens
  (`import_songs --into TITLE`).
- Each package has a new name (`Imported-<date>-<time>`), since the game remembers a package's songs by its name.
- The package's `import.txt` has the library's folder (from `TITLE` when on the same drive, so a portable copy may get
  another drive letter), and for each song a sum of its files: of the texts, notes and picture whole, of the audio the
  names, sizes, beginnings and ends. Dates do not count. After a change to what the converter writes, `kVersion` in
  `src/import_songs.cpp` goes up, and all songs are converted again.

Without it, `PACKAGE` is written from nothing; put it into `00000002` under a name that was not there before. `--only` takes
the folders whose path has the text in it; `--notes` writes every song's notes, also of those left out of the package.

A package's `import.tsv` says what became of each song.

## What comes over

- **Guitar, bass** with all levels, open notes, sustains, Overdrive and solos. Which notes are hammered is worked out by the
  source's rules (Clone Hero's gap for .chart, `hopo_frequency` or a third of a beat for .mid, forced notes, taps) and
  written down for each note of Hard and Expert; the game has no such marks for Easy and Medium. Taps stay taps
  ([tap-notes.md](tap-notes.md)). A note held while others start stays one
  note, with the others played over it ([held-chords.md](held-chords.md)).
  Rhythm guitar is the bass, and keys the guitar, of songs without one.
- **Drums** with cymbals, for [pro drums](pro-drums.md), fills and solos. Five lanes become four. Second-pedal kicks are left
  out. One set of cymbal marks serves all levels: Expert's.
- **Vocals** of .mid songs. A .chart's lyrics have no pitches, so they are
  not for singing, but the singer on stage moves the lips to them. Harmonies are not played.
- **The band's movements**, for charts that lack them (Rock Band's own have hidden notes for them): the drummer's strokes
  from the drum notes, hand by hand, the guitarists' left hands along the neck from the frets, the solo pose in solos, and
  rest in breaks of more than four bars. The hands and pieces are chosen as they mostly are in official charts. `anim_tempo`
  goes by the song's average tempo.
- **Those without a part** (two in three songs lack one) play along on stage: the bassist a simpler line along the guitar,
  or the guitarist along the bass, the drummer a plain beat. The singer mouths a .chart's lyrics, and with none plays the
  tambourine and claps. This is in tracks of their own, `MOVES DRUMS`, `MOVES BASS`, `MOVES GUITAR` and `MOVES VOCALS`, that
  only this port hands to the characters (`src/band_moves.cpp`): nothing of it is played, scored or listed as a part.
- **The singer's lips**: the chart's own, from the track `LIPSYNC1`. Hardly any song has one, Rock Band keeps them in a file
  apart (`.milo`), so for the others they are made from the lyrics (`src/song_lips.cpp`). The mouth's poses come from the
  syllables' spelling, by rules for romanized Japanese, English and Polish. How the face moves (when a pose comes before
  its note, how poses overlap, how a phrase opens and closes the mouth, the brows and lids) is measured from the game's
  own songs. Songs without lyrics have none.
- **Difficulties** (`diff_guitar`...). An instrument without one gets the song's (`diff_band`), which is all that Guitar Hero
  III's songs have; with neither it is the easiest.
- **Sections**, the texts of the song, its picture, and a venue made as for [Rock Band 3's songs](dlc.md).
- **Audio**: a song with a single Vorbis file of 44.1 kHz keeps that file as it is, behind a seek table. Vorbis of another
  rate, Opus, MP3 and songs of several files are decoded, mixed and written as one Vorbis file of 44.1 kHz
  (`src/song_audio.cpp`). Files of drums, bass, guitar and vocals get channels of their own, so a missed note silences
  them; the rest is the backing. In a song of one file all instruments share it, and a missed note silences nothing.
- **Loudness**: each song's is measured (ITU-R BS.1770) and brought to -8.5 LUFS, the middle of Rock Band 3's own songs, by
  the volumes in `songs.dta`. The game ignores volumes above 0, so for a quiet song the scale of the Vorbis file's codebooks
  is raised instead, without encoding it again, as far as its peaks allow. `import.tsv` has the numbers.

## Left as they are

- Open notes within a chord lose the open note: the game cannot judge both.
- Drum hits, and notes of a chord, a few ticks apart (1/48 of a beat) are one.
- `delay` and `Offset` move the notes (positive: later), by the tempo of the first bar.

## In the game

A package's folder `packs` has `packs.txt`, with the packs and their songs, and two pictures for each pack. The songs name
their pack as `game_origin` in `songs.dta`. `src/song_packs.cpp` reads the folder when the game starts, gives the groups
their names and pictures, and the songs' rows their icons.

The drums of a song whose instruments share the audio have no channels of their own, for which the game crashed
(`src/mixed_songs.cpp`). Such packages need this build.
