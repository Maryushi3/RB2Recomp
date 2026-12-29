# A search in the song list

**Status: built and tested (2026-12-29) with a simulated guitar, a simulated drum kit and the keyboard, in Quickplay's
list and while making a setlist. Not tried: the tour's and the leaderboards' lists, several players, a real guide
button. Addresses are those of Rock Band 2 Deluxe's executable.**

## What it does

A window over the song list finds songs by title, artist and album at once, while the player types. Picking one closes
the window and the game's list goes to that song. Nothing is filtered: the list stays whole, and after a cancel it is
where it was.

| Opens it | |
|---|---|
| The blue fret, X on a controller | The list has no use for it. "Search" is at the bottom of the screen, beside the game's own prompts |
| The guide button (Xbox, PS, Home, the instrument's) | `rb2_search_guide`, on. Turns the SDK's `guide_button` on. Windows may open its Game Bar with it too |
| A key | `bind_song_search`, F2. A key the player plays with stays the game's |

A drummer has only the last two: every pad has a meaning in the list (blue is down), so there is no prompt either.

In the window, the text is typed on a keyboard or with the controller on the keys shown. LB, RB (the orange fret) or going
right past the last key move to the songs found; A picks, B cancels. On a keyboard the up and down arrows move in the
songs while typing, Enter picks and Escape cancels. A click works too.

`rb2_song_search = false` leaves the game's scripts as they are. The launcher has the three settings under Settings >
Game.

## What matches

Capitals, accents and punctuation do not count: "slodycze" finds "Słodycze", "acdc" finds "AC/DC". In this order: the
whole title; its start; a word of it; the same for the artist, then the album; words from different texts ("float modest");
parts of words.

## How

- **The game's scripts** (`src/scripts.cpp`, shared with [pro drums](pro-drums.md)): when the game has read a script, a few
  of its commands are put inside others, or something is added to it. `src/song_search.cpp` does this to the song list's
  panel (`button_down`, and one more prompt in `update_helpbar`: `option2` is a place the list leaves free, with the blue
  fret's sign) and to the four screens with the list, which get a `poll` that the game calls in every frame.
- **The songs**: `poll` asks what to do by "reading" a script named `rb2_search/poll`. To open the window, the script tells
  each song of the list in the same way (its place, title, artist and album), then the window opens.
- **The window** is the SDK's on-screen keyboard (`rex/ui/overlay/keyboard_prompt.h`), which can now be a search: a list
  beside the keys, and a third set of keys with Polish and other letters. The game gets no input while it is open.
- **The jump** is what the game's own "next category" does: `set_highlighted_ix`, `sync_song`, `refresh_selected_song`.
