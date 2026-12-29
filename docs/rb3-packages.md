# Rock Band 3's song packages

**What:** packages made for Rock Band 3 (title ID `45410914`) are played as they are: Harmonix's song DLC and the
community's songs, also with UTF-8 texts and lyrics. Turn them on on the DLC page like any other package. Nothing is
converted on the disk and no package is written to.

**Setting:** `rb2_rb3_songs` (on). Off, the game gets the packages' own files again, whose songs it leaves out.

## How

The SDK mounts a package file as a device. `ContentManager::set_package_wrapper` lets the game put a device of its own
around it; `src/rb3_songs.cpp` does so for this title ID. The game then sees the same folders with these files changed:

| File | What the game gets |
| --- | --- |
| `songs/songs.dta` | Rock Band 2's entries: keys, pro guitar and unknown fields out; `midi_file`, `format`, `decade`... in |
| `<song>.mid` | the drums, bass, guitar, vocals, events and beat as they are; a VENUE track of Rock Band 2's kind |
| `gen/<song>.milo_xbox` | the lead's lip sync in Rock Band 2's container |
| `gen/<song>_weights.bin`, `<song>.pan` | made: when the singer sings, and an empty file |
| the audio, the picture | the package's own, read in place |

The list is translated when a package is first mounted, a song when it is opened (a few milliseconds).
`src/rb3_translate.cpp` does it, with nothing of the game's or the SDK's in it, so it can be compiled alone and run over
extracted files. Songs that are Rock Band 2's already (they have a `midi_file`) are passed on unchanged.

- **Cameras, lights, screen effects:** the community's songs have them as texts in the `.mid`'s VENUE track, Harmonix's in
  the `.milo` (`song.anim`). Effects Rock Band 2 lacks become the nearest it has. A song with fewer than 20 cuts gets
  made up ones, the same every time.
- **Keys:** not in Rock Band 2. In a song with keys and no guitar, the guitar plays them.
- **Harmonies:** the lead only.
- **Pro drums** work: Rock Band 3's charts tell toms from cymbals.
- **Source:** Deluxe's sorting "By location" groups the songs by their `game_origin`. Official songs are "Rock Band 3
  DLC" (`rb3dlc`, as Deluxe itself calls the ones it knows), others what their package says: "Guitar Hero 5", "Lane
  Breakers", "Custom Songs". One that says nothing gets "Rock Band 3 DLC" or "Custom Songs" by its package's type.
  Deluxe's `rb_blitz`, which has no name in its texts, becomes "Rock Band Blitz".
- **Texts:** UTF-8 if valid as such, else Windows-1252, for each text on its own; then as in
  [polish-letters.md](polish-letters.md). The lyrics too, whose track has no encoding of its own to tell.

## Limits

- Audio encrypted for Rock Band 3 (a `.mogg` whose first byte is above `0x0B`) cannot be played: such a song is left out
  of the list, with a line in the log.
- Packages extracted to folders are not translated, only package files.
- **Onyx** writes the lyrics of a CON as Latin-1 whatever its encoding setting: letters outside it are "?" in the
  package already. Its setting for UTF-8 covers the title, artist and album.
- A package listed before this version may be in the game's song cache without songs: clear the cache once (DLC page).
- A song that two packages have (an original and a converted copy) is in the list once.
