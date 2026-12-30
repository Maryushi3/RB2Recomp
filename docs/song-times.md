# The songs' lengths and the time in the song

With `rb2_song_times` (on; read as the game starts):

- **In the song list**, at the right of the year: how long the song is, from `song_length` of the song's entry
  (`songs.dta`). The disc's own songs have none, theirs are in a table (from their notes' files). Any other without one
  shows nothing.
- **In a song**, under the score and its stars: the time in the song and its end, `1:01 / 3:40`. The end is where the notes'
  file has `[end]`.

Both are labels that the game's own scripts make as they are first needed (`src/song_times.cpp`); no file of the game is
changed.
