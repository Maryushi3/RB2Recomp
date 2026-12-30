# Songs without notes for some difficulty levels

**Symptom:** the community's songs may have notes for Expert only. The game lists them like any other and offers all
four levels; one without notes is an empty track, 0 points and gold stars.

**Now**, with `rb2_missing_levels` (on):

- **The song list:** the heading "Difficulty" below the album's cover says "Expert only", "Hard, expert", "Easy, expert", "No easy" or,
  for other cases, "Some levels". It counts a level as missing if the guitar, the bass or the drums lack it.
- **The difficulty screen:** the levels the player's instrument lacks are grey and passed over. If the player's last
  level is one of them, the next above that has notes is chosen, and stays chosen for the next song.

Vocals have one set of notes for all levels and are left alone. So are the disc's songs.

## How

The game can switch its level buttons off itself: it does for a tour event's least difficulty. `src/song_levels.cpp`
puts commands of ours inside those of `ui/seldiff.dta` and `ui/song_select.dta` as they are read (`src/scripts.h`), which
ask for a song's levels. The answer comes from the song's `.mid` in its package, read once when the song is first
highlighted. Which package has which song is found when the song list first opens.

## Limits

- **Setlists:** the scripts cannot tell a setlist's songs, so all four levels stay open for one.
- Head to head modes have the same change, not tried with two players.
- Packages that are folders (extracted, or [imported](song-import.md)) are read as they are; one of Rock Band 3 is not
  translated.
