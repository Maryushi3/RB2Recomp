# Game files

Put the files of your own copy of **Rock Band 2 (Xbox 360)** here, so that this file exists:

```
assets/default.xex
```

The whole disc content goes in this folder. Extract it from your disc or ISO with
[extract-xiso](https://github.com/XboxDev/extract-xiso/releases).

The build needs `default.xex` (the code is recompiled from it); the game needs everything else.
The expected executable has CRC32 `5EE01758` (11,546,624 bytes, title ID `45410869`); `RB2Recomp.exe`
warns at startup if yours is different.

**This branch** needs Rock Band 2 Deluxe's files over the disc's: its `default.xex` has CRC32 `0197CA5E` (12,136,448
bytes), and the build and the game expect that one ([docs/deluxe.md](../docs/deluxe.md)).

Nothing in this folder is tracked by git.
