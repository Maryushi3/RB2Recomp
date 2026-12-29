# A new, empty save after a start from the launcher

**Status: fixed (2026-12-29).**

## Symptom

The game starts with no progress and builds the song cache again, as if the save had been deleted, and goes on doing so at
the next starts. The save is untouched in the profile's folder.

## Cause

The launcher wrote the profile's `profile.toml` (when it was last used) right after it started the game. The file is put in
place by a rename that waits for the disk, 0.3 s once on a USB drive, and the game reads it within that time. A profile whose
file cannot be read was left out, so the game found none and made a save in its user data folder instead; that save, once
there, was taken for one not yet copied into the profiles, and kept being used.

## Fix

- The launcher writes the file before it starts the game (`App::GameStarting`).
- `profiles::ForGame` (the game's side) waits up to 3 s for a current profile whose folder is there, and uses that folder even
  if its file stays unreadable.

## Repairing it by hand

With the game and the launcher closed, move the folder named after the default profile's ID (`B13EBABEBABEBABE`) out of the
user data folder. Its save, if it is wanted, is in there.
