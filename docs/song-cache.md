# The song cache

**Status: built and tested (2026-12-29) from the launcher with Rock Band 2 Deluxe; the disc's cache has the same format but
was not tried.**

## Symptom

A song package that was edited or replaced under the same file name keeps its old titles, artists and albums.

## Cause

The game keeps the texts of each package it has read in a save of its own, by the package's file name: `rb2songcache`
(the disc) or `rb2rbdxcache` (Rock Band 2 Deluxe), in the profile's `B13EBABEBABEBABE\45410869\00000001`. It does not look
whether the package changed. The player's progress is another save (`band`).

## Fix

The launcher's DLC page (`recomp_launcher/dlc.cpp`, for the games that name their caches in `game::kSongCaches`):

- **Clear song cache**: the cache goes to `45410869\Old song cache` (the one there before is replaced) and an empty one
  takes its place, seven bytes as the game writes it at first. Without any cache the game stops at its start and asks
  whether to make one. The game fills the empty one when it next reads the packages.
- **Refresh changed packages** (`launcher_refresh_song_cache`, on): Play does the same by itself when a package of
  `content_packages.txt` has another size or date than the last time. Those are kept in
  `45410869\song_cache_packages.txt`. A new package is only noted: the game reads it anyway. A package changed before the
  first Play with this launcher is not noticed; the button is for that.

A game started without the launcher does not refresh its cache.
