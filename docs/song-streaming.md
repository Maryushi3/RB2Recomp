# Songs on a slow drive

The game reads a song's audio while it plays, about 128 KB every 1 to 9 seconds, and asks for it on its main thread.
On the console such a read goes on in the background; the SDK carries it out on the thread that asks. An external
drive that had a moment's rest takes 8 to 40 ms to answer, and the game drops a frame or more each time.

The SDK's `read_ahead_mb` (64, 0 turns it off) reads what follows in the background once a file is read in order, so
the game finds it in memory. Nothing about the game's own reads changes. The memory is the system's file cache, which
Windows takes back when something needs it.

Measured from a USB drive at 120 FPS, "Imagine" (a package), about 95 seconds, the files dropped from the cache first:

| | Frames over 13 ms | Reads over 5 ms |
|---|---|---|
| `read_ahead_mb = 0` | 16, each with a slow read on the same thread | 16, the longest 19.7 ms |
| `read_ahead_mb = 64` | 0 | 0 |

To look for such stalls: `--log_slow_reads_ms=2 --log_long_frames_ms=13` writes both to the log, with their thread.
