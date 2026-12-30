# What this fork changes

The branch `rb2-deluxe` is [RB2Recomp](https://github.com/ElGuslml/RB2Recomp) by ElGuslml with the changes below. The
other branches are as in the original.

**It runs a different game executable.** This branch is built from [Rock Band 2
Deluxe](https://github.com/hmxmilohax/rock-band-2-deluxe)'s `default.xex`, not the disc's, and does not work with the
disc's own. No game files are included, here or in the original: you need your own copy of the game, and Deluxe's files
over it ([docs/deluxe.md](docs/deluxe.md)). To play, see the [releases](https://github.com/Maryushi3/RB2Recomp/releases).

## Rock Band 2 Deluxe

- Every change the recomp makes to the game moved to Deluxe's executable, which includes the title update. Rock Band
  Network songs are unlocked without changing their packages.
- Deluxe's options are kept after closing the game.
- USB microphones work with the title update's newer microphone library.
- The launcher's first run installs Deluxe too: it asks for your ISO, then for Deluxe's zip. It looks for updates in this
  fork's releases, and saves stay in the game's folder.
- Left out: the original's strum limit and song key changes.

## New

| | Setting | More |
|---|---|---|
| **Pro drums**: round cymbal notes told apart from the pads, disco flip, a choice before the difficulty, a mark in the song list | Mods > Gameplay > "Pro drums", and a switch per cymbal (off by default) | [pro-drums.md](docs/pro-drums.md) |
| **Polish letters** in song titles, artists and albums | `rb2_polish_letters` (on) | [polish-letters.md](docs/polish-letters.md) |
| **Song search** in the song list, by title, artist and album: the blue fret, the guide button or a key | Settings > Game > "Song search" (on; F2) | [song-search.md](docs/song-search.md) |
| **Rock Band 3's song packages**, official and custom, played as they are, with Polish titles and lyrics in UTF-8 | `rb2_rb3_songs` (on); turn the packages on on the DLC page | [rb3-packages.md](docs/rb3-packages.md) |
| **Clone Hero and YARG songs**: the launcher converts a whole library, with its folders as packs in the song list; the band plays along on stage, and the singer's lips follow the lyrics | DLC > "Import songs" | [song-import.md](docs/song-import.md) |
| **Songs with missing difficulty levels** ("Expert only") are marked in the song list, and the empty levels cannot be chosen | `rb2_missing_levels` (on) | [song-levels.md](docs/song-levels.md) |
| **Open notes** for guitar and bass (strummed with no fret held), as in Clone Hero and YARG charts | `rb2_open_notes` (on) | [open-notes.md](docs/open-notes.md) |
| **Tap notes** for guitar and bass, with purple ends: no strum needed, also after a miss | `rb2_tap_notes` (on) | [tap-notes.md](docs/tap-notes.md) |
| **Notes held under others**, and chords whose notes end one after the other | `rb2_note_lengths` (on) | [held-chords.md](docs/held-chords.md) |
| **Song times**: each song's length in the song list, and the time in the song under the score | `rb2_song_times` (on) | [song-times.md](docs/song-times.md) |
| **All clothes and instruments** of the shop and the tour free to wear | Settings > Game > "All clothes and instruments" (off by default) | [unlocked-items.md](docs/unlocked-items.md) |
| **Effects switch** of Rock Band guitars for the PlayStation 3, Wii and Xbox One; can be assigned on other guitars | Controls > "Effects switch" (found by itself) | [guitar-effects.md](docs/guitar-effects.md) |
| **Song cache**: a button that clears it, and an automatic refresh when a package changed | DLC > "Clear song cache", "Refresh changed packages" (on) | [song-cache.md](docs/song-cache.md) |
| **Portable folder**: song packages and profiles can be inside the game's folder, by relative paths | | |

## Smoother and quicker

- Songs read from a slow or external drive no longer drop frames: what comes next is read ahead (`read_ahead_mb`,
  [song-streaming.md](docs/song-streaming.md)).
- The notes no longer jump when a song's audio starts (`rb2_smooth_song_start`).
- "Low latency audio" takes about 8 ms where it took about 20 ([audio-latency.md](docs/audio-latency.md)).
- The graphics thread wakes as soon as the display's next refresh is due.
- Optional, off: frames shown in an even cadence on variable refresh rate displays (`native_x_renderer_even_pacing`).

## Fixed

- A start from the launcher could miss the profile and begin an empty save ([profile-at-start.md](docs/profile-at-start.md)).
- The sound of the last menu choice before a song was cut short (`rb2_finish_menu_sounds`).
- Wii and PlayStation 3 Rock Band drum kits: pad and cymbal signals reach the game as an Xbox 360 kit's.

## Not tried

Pro drums with a real drum kit, the song search in the tour and with several players, open notes, tap notes and held notes
with a real guitar or two players, the tour's rewards with all clothes unlocked, the effects switch with a real Wii or
PlayStation 3 guitar (a simulated Wii guitar was used), and a person singing into the microphone (a steady tone was used).

## Where the code is

Three of the project's parts are changed too, each on a branch `rb2-deluxe` of its own fork. The links show every change
against the version it started from.

| Part | Changes |
|---|---|
| The game | [RB2Recomp](https://github.com/Maryushi3/RB2Recomp/compare/4c4464048048bbb1d0765d8cc7351ca6d869259e...rb2-deluxe) |
| The launcher | [GXNovaLauncher](https://github.com/Maryushi3/GXNovaLauncher/compare/5ee8f7a747f207d469e9c77d9527b0bb43185947...rb2-deluxe) |
| The renderer | [NativeXRenderer](https://github.com/Maryushi3/NativeXRenderer/compare/0c7709296da281228d54b5c4962953625e85c5e0...rb2-deluxe) |
| The SDK | [rexglue-sdk](https://github.com/Maryushi3/rexglue-sdk/compare/78169ba39b257d131f0a229a5fe2c2001cb7cff9...rb2-deluxe) |

The changes were written with Claude Code.
