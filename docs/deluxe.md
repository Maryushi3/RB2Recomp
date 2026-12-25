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
APCs of its own. Two faults of the SDK, fixed on its `feat/deluxe` branch, crashed the game a moment after the
microphone opened:
- `ObReferenceObject` was a stub, while `ObDereferenceObject` gives a reference back: each read took one away from the
  reading thread, until it was freed.
- `XThread::DeliverAPCs` freed the guest's own APCs, which their kernel routine frees.

`src/usb_mic_events.cpp` and the monitor in `src/vocals.cpp` are moved to the new library and class.

Checked with a 196 Hz tone in place of the microphone: 500 reads of 2 ms a second for nine minutes, the pitch arrow
steady, notes scored. Not confirmed: `rb2_mic_monitor`. The tone was not in the game's sound with it on or off, so
Deluxe did not play the voice back at all in that test; why is not known.