# Audio latency

**Status: measured and set (2026-11-27).**

## Symptom

The sound comes about a tenth of a second after the game makes it: strums, the menus' sounds and the song itself
late against the picture and the hands, which the game's own audio calibration has to make up.

## Measured

A temporary probe (a 24 kHz burst each second in the game's sound, found again in Windows' mix by a WASAPI loopback
capture), a song played by the autoplay, a Focusrite Scarlett on 48 kHz:

| Output | Game frames queued | From the game's frame to the driver |
|---|---|---|
| Shared (Windows' mix) | 8 (the SDK's default) | 90.9 ms |
| Shared | 4 | 70.0 ms |
| Exclusive ("Low latency audio") | 8 | about 53 ms |
| Exclusive | 2 | about 21 ms |

On 2026-12-29 measured inside the exclusive output, each of the game's frames from its arrival until its first sample
leaves the device's buffer, in a song at 120 FPS (a USB to S/PDIF interface):

| Kept in the device | Game frames queued | Mean | Most | Gaps in the song |
|---|---|---|---|---|
| 10 ms | 2 | 19.5 ms | 21.2 ms | none |
| 4 ms | 2 | 13.4 ms | 15.1 ms | none |
| 4 ms | 1 | 8.1 ms | 10.0 ms | none |

The controllers add nothing to win: a button's change reaches the game's next read, half a frame later on average (4.7 ms
at 120 FPS; reading them on a thread of their own every millisecond measured the same).

The USB transfer and the converter come after these, the same in every mode.

## The settings

`src/startup.cpp`: `audio_maxqframes = 4` (the least the SDK allows for the shared output), and for Rock Band 2
Launcher's Settings > Game > "Low latency audio" (`audio_wasapi_exclusive`, off by default) 4 ms kept in the device
(`audio_wasapi_exclusive_buffer_ms = 4`) and `audio_wasapi_exclusive_queue = 1`. Each time the device's buffer runs empty
a millisecond more is kept, up to `audio_wasapi_exclusive_buffer_max_ms = 10`. Crackling on a slower PC: the values before
2026-12-29, 10 and a queue of 2. With the exclusive output other programs are not heard while the game holds the
device. After a change, redo the game's audio calibration (its Options).

## Turning it off

`audio_maxqframes = 8` in rb2.toml (the SDK's default); "Low latency audio" off in the launcher.
