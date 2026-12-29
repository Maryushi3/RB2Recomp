# The guitar's sound effects

**Status: built (2026-11-27); the switches of Rock Band guitars for other consoles (2026-12-29), checked in a song with a
simulated Wii guitar.**

## Symptom

A Rock Band guitar has a five-way effects switch: wah, flanger, echo, chorus or none for the guitar's track during a
song, its icon on the note highway. With any other guitar (a Guitar Hero one, an adapter) or a controller the effect
never changes from "none".

## Cause

The game reads the switch in `sub_825BD500`, called in every frame by the guitar player's part (`sub_825DBFA0`, unless
the mode turns the effects off: `disable_guitar_fx`, `practice_mode_fx`). It answers -1 (no change) unless the
controller is one of `joypad.dta`'s `five_way_controllers` (Harmonix's own guitars: `strat_xbox`, `strat_xbox_rb2`,
`hx_guitar_ps3`). For those it reads the left trigger, where they give the switch, at five notches: 0 wah, 1 flanger,
2 delay (echo), 3 chorus, 4 none. A value other than the player's effect (4 at a song's start) goes to `sub_825D9B00`,
which sets the effect and its icon.

## Fix

`src/guitar_fx.cpp`, `REX_HOOK_RAW(sub_825BD500)`: the game's answer first, then

- `rb2_guitar_fx` (Rock Band 2 Launcher's Mods > Sound > "Guitar effect"): `switch` (the default: the guitar's switch,
  as on the console), or `wah`, `flanger`, `echo`, `chorus`, `none` for every guitar;
- `rb2_guitar_fx_dpad` (on; Mods > Sound > "Change effects with the D-pad"): during a song a new press of the D-pad's
  left or right steps through the five effects from the one in use (on the keyboard: Shift + Left / Right). The
  buttons are the game's own (`JoypadData+0`: left bit 15, right bit 13, from `sub_82484080`'s table at `0x8207F598`)
  of the pad whose user is the player's (`sub_8247A030`).

The choice is kept per pad from song to song; a Rock Band guitar's switch, moved to another notch, takes over again.
The log says once per pad whether the game reads a switch on it (`[guitar_fx] pad N: ...`) and each change made with
the D-pad.

## The switch of a Rock Band guitar for the PlayStation 3, the Wii or the Xbox One

The game knows an Xbox 360 guitar's switch only, on the left trigger (0x17, 0x4B, 0x79, 0xAB, 0xE0 at the five notches).
A PlayStation 3 or Wii guitar (USB 12BA:0200, 1BAD:0004, 1BAD:3010) has it where SDL gives the right stick's Y: 0x19, 0x4C,
0x96, 0xB2, 0xE5, and 0x7F again a second or two after it was moved (PlasticBand's documentation). That reached the game as
the guitar's tilt, and its lower frets' flag as the left trigger. The SDK's SDL driver now gives the switch as the left
trigger, keeping the last notch, R1 as the tilt and the lower frets' flag as the left stick's click. An Xbox One guitar's
switch, left out before, goes the same way.

`gamepad_effects_switch` (the launcher's Controls page, "Effects switch") says where it is on a guitar not known here:
`controller=ry` (or another axis), `controller=rb` (a button: each press goes on to the next effect) or `controller=none`.

A left trigger at 0 is no switch: every guitar comes to the game as Harmonix's own type, so a Guitar Hero guitar read as
the first notch, wah, for the whole song.

## Turning it off

`rb2_guitar_fx = "switch"` and `rb2_guitar_fx_dpad = false` (the launcher's two rows, or `--rb2_guitar_fx_dpad=false`):
the hook then returns the game's own answer.
