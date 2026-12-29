# Rock Band 2 Deluxe

This branch builds from Rock Band 2 Deluxe's `default.xex` (title update included) instead of the disc's: put Deluxe's
files over the disc's in `assets/`. Rock Band Network songs unlock without changes to their packages. Its code is at
other addresses than the disc's: every hook on this branch is for Deluxe's executable only.

Left out: the strum limit (Deluxe replaces that code) and the song key (Deluxe's executable has the right one).

`deluxe/build-without-atl`: for a build without Visual Studio's ATL (`atlbase.h` on the include path, the patch in
`native_x_renderer/thirdparty/diligent-core`).

## Deluxe's options were lost on exit

**Cause.** Deluxe saves them in `game:\gen\dx_settings.milo_xbox`, in the game's folder, which is read-only here.

**Fix.** `src/deluxe.cpp`: that one file is kept in `<user data>/deluxe/`. While there is none, the game's folder is
read, so a `dx_settings.milo_xbox` brought from a console is taken over. Checked: No Fail Mode turned on, still on after
a restart.

## Microphone

See [microphone.md](microphone.md). The title update has a newer microphone library than the disc, which reads through
APCs of its own and crashed the game a moment after the microphone opened. The SDK's branch `fix/usb-mic-apcs` has the
two fixes it needs (found in The Beatles: Rock Band): this branch uses it, with one more on top.

That one: `KeInsertQueueApc`, which queues each read's end, did not wake the thread that waits for it. Deluxe keeps two
reads of 2 ms and slept up to 10 ms between them, so it got 82 % of the recording, and its playback of the singer's
voice (which mutes itself when it runs away from the recording) was heard 11 % of the time. Now 100 % and 98 %, as the
disc's game (20 s of a song each).

`src/usb_mic_events.cpp` and the monitor in `src/vocals.cpp` are moved to the new library and class.

Checked with a steady tone in place of the microphone: the pitch arrow steady, notes scored. In the game's sound the
tone is 40-50 dB above what is around it with `rb2_mic_monitor` on, and not there with it off. Not checked: a person
singing.

## The launcher

Its first run asks for the disc's ISO, then for Deluxe's `RB2DX-Xbox.zip`, checks that the zip has the executable this
build comes from (CRC32 `0197CA5E`) and extracts it over the disc's files. A folder that has the disc's files already is
asked for the zip only (`game::kAddOn`, `recomp_launcher/install.cpp`).

It looks for updates in this fork's releases (`kReleasesApi`): the original's are of the disc's game, and an update from
them would put that executable in place of this one.

`deluxe/package.py` makes the release's zip. With the folder `userdata/store` in it the profiles and saves stay inside the
game's folder, apart from the original's.

## Songs

Checked with 32 packages (3,377 songs) read in place: they load in about 15 seconds, and Rock Band Network songs are
unlocked and play (two tried). Deluxe's executable leaves the songs made for Rock Band 3 out of the list by itself.
