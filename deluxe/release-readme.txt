RB2Recomp Deluxe v@VERSION@ - Rock Band 2 Deluxe (Xbox 360), for Windows
========================================================================

A fork of RB2Recomp by ElGuslml (https://github.com/ElGuslml/RB2Recomp), built from Rock Band 2 Deluxe instead of the
disc's game, with pro drums and other changes. The game runs natively on Windows: there is nothing to compile.

This package contains no game files. You need your own copy of the game.
Not affiliated with ElGuslml, the Rock Band 2 Deluxe team, Microsoft, Harmonix, MTV Games or Electronic Arts.


WHAT YOU NEED

- Windows 10 or 11, 64-bit, and a graphics card with up-to-date drivers that support Vulkan.
- Microsoft Visual C++ Redistributable 2015-2022 (x64). Most PCs have it already. If Windows says that MSVCP140.dll or
  VCRUNTIME140.dll is missing: https://aka.ms/vs/17/release/vc_redist.x64.exe
- Your Rock Band 2 disc (Xbox 360, sold in the USA) as an ISO file.
- Rock Band 2 Deluxe for Xbox 360: the file RB2DX-Xbox.zip from
  https://github.com/hmxmilohax/rock-band-2-deluxe/releases/tag/nightly
  Leave it zipped.
- About 5 GB of free space.


INSTALLATION

1. Extract this zip into a new folder you can write to (not Program Files).
2. Run "Rock Band 2 Launcher.exe". It asks for your ISO, then for RB2DX-Xbox.zip, checks both and installs the game
   next to itself. You do this once.
3. Create your profile, choose your settings and press PLAY.
4. Calibrate the audio and video lag in the game's options.

Do you have the original RB2Recomp? Keep it in its own folder, and extract this one into another. To save the
extraction, copy its "assets" folder here first: the launcher then asks for RB2DX-Xbox.zip only.

Windows may warn about an unknown publisher, because the programs are not signed: More info, Run anyway.


WHAT IS DIFFERENT FROM THE ORIGINAL

- Rock Band 2 Deluxe, with its own options in the game (press BACK twice in a menu).
- Pro drums: Mods > Gameplay > Pro drums. Off until you turn it on.
- The effects switch of Rock Band guitars for the PlayStation 3, the Wii and the Xbox One: Controls > Effects switch.
- Polish letters in song titles, artists and albums.
- A search in the song list: the blue fret (X), the guide button or F2.
- Rock Band 3 song packages, official and custom, played without converting them.
- Songs with notes for some difficulty levels only are marked, and the empty levels cannot be chosen.
- Clone Hero and YARG songs: the DLC page's Import songs converts a whole library. Folders become packs in the song list.
- Open notes, tap notes (purple ends) and notes held under others, for guitar and bass, in songs that have them.
- The songs' lengths in the song list, and the time in the song under the score.
- All clothes and instruments free to wear: Settings > Game. Off until you turn it on.
- A button that clears the song cache, and a refresh of changed song packages: the DLC page.
- Fewer dropped frames when the songs are on a slow or external drive, and less delay with Low latency audio.
- Your saves are inside this folder (userdata\store), apart from the original's.

The full list: https://github.com/Maryushi3/RB2Recomp/blob/rb2-deluxe/FORK.md

Not tried yet: pro drums with a real drum kit; open, tap and held notes with a real guitar; the effects switch with a real
PlayStation 3 or Wii guitar.


KNOWN PROBLEMS

- Opening Deluxe's options (BACK twice) on the difficulty screen can close the game. Open them in another menu.
- Deluxe changes from time to time. If the launcher refuses a newer RB2DX-Xbox.zip, look for a newer version of
  RB2Recomp Deluxe. This version was made with the zip of 25 December 2026.
- Above 60 FPS is experimental.


FILES

- userdata\          Your saves and profiles (userdata\store), Deluxe's options, the shader cache. Back this one up.
- rb2.toml, rb2_options.toml   The settings. Created when they are missing.
- logs\              What the game wrote at its last starts, for finding a problem.

An update keeps assets, userdata, logs and the settings.


PROBLEMS

This fork takes no reports for now. Please do not send them to the original project, which does not make this build.

The code is under the MIT license (LICENSE.txt). Other components have their own: THIRD_PARTY_NOTICES.md and the
"licenses" folder. The source of this build: https://github.com/Maryushi3/RB2Recomp/tree/rb2-deluxe
