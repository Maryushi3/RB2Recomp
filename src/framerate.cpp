// rb2 - frame rates above 60: the emulated vertical blank at the chosen rate (docs/frame-rate.md).
//
// No patch for a higher frame rate exists for Rock Band 2 (it runs at 60 on the console). The game presents once per
// vertical blank, so with the SDK's emulated vertical blank at a higher rate (video_mode_refresh_rate, which
// src/options.cpp sets from rb2_frame_rate) it presents at that rate. Its clocks are real time: a song's time comes from
// its audio, and at 120 and 240 Hz a song progressed and failed at the same point as at 60 (12 % into Eye of the Tiger
// with nobody playing), the band and the crowd at their speed; at 120 Hz 120 FPS, 0.58 cores; at 240 Hz the 160 Hz
// display's V-Sync held it at ~158 FPS, 0.77 cores (2026-11-16).
//
// What counts frames instead of time is corrected here, where it is found (local_docs/10-frame-rate.md):
// - The looks' emulated film frame rate (the screen effects' "Film frame rate", src/screen_fx.cpp) draws the stage
//   once in a cycle of 120 / fps half frames of a 60 Hz console (sub_821F4098: for 24, 2 and 3 frames in turn), so it
//   is given fps * 60 / VblankRate(). The cycle's frames are told apart by the process command (sub_821F4180, kept at
//   [TheRnd+284]): the first draws the world (1), the second the characters and the post-processing (2), the others
//   nothing (0). The world's poll (sub_82302CD0: the characters, their hair, the camera's shots) runs in every frame
//   but the first of a cycle: on the console 36 times a second with a look of 24, here in most frames (135 a second
//   at 160). The hair and the camera shake take the look's emulate_fps as the rate they are polled at, so with the
//   film frame rate on they are given what makes them as fast as on the console (1.5 times a look of 24's rate).
// - CharHair (CharHair::Poll, sub_823F3C98): the characters' hair, and whatever else hangs and sways (the menus'
//   banners, the birds' wings). One simulation step a frame (Simulate, sub_823F2540, given the 60 frames a second it
//   assumes, or the look's emulate_fps), its stiffness, inertia and friction applied per step. Its points are kept in
//   world space and its bones are placed from them in every frame, by the step or, with the game's time stopped, by
//   sub_823F2E00: in a frame that does neither the bones are where their parents carry them, another pose. The hook
//   steps it 60 times a second of real time (0, 1 or 2 steps a frame) and places the bones in every frame, between the
//   points of the last two steps by the time since the last one: what sways moves in every frame, not 60 times a
//   second under a higher frame rate. With the film frame rate off it is given 60, not the look's 24, since the
//   characters are then updated in every frame (at 60 FPS too: the hair of the looks with an emulated rate moved 2.5
//   times too fast with that rate off); with it on, the look's 24 and the console's 36 steps a second.
// - The camera shake (sub_8233B198, a shot's): its spring steps by 60 / fps a call (0x8233B3C8, fps the look's
//   emulate_fps or 60) and kicks with a fixed chance a call (its f1, compared at 0x8233B204). Given the rate it is
//   really called at: the vertical blank's, or with the film frame rate on the world's polls here over the console's.
// - The menus' button legend (HelpBarPanel, sub_824FEA28 -> sub_824FD970 for each of its 9 slots): its icons switch
//   after switch_frames calls and fade by fade_anim_speed a call. RB2HelpBarSlot runs a slot once per 1/60 s of frames.

#include "framerate.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/ppc/context.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>

REXCVAR_DEFINE_INT32(rb2_frame_rate, 60, "RB2",
                     "Frame rate: 60 as on the console, or 120, 144, 160, 165 or 240: the emulated vertical blank runs "
                     "at that rate (video_mode_refresh_rate, set at startup) and the game presents on every one; its "
                     "clocks are real time, so it keeps its speed");

REXCVAR_DEFINE_BOOL(rb2_smooth_song_start, true, "RB2",
                    "The song's clock meets the music without a jump when the audio starts (false: as on the console)");

REXCVAR_DECLARE(bool, rb2_fx_low_fps);  // src/screen_fx.cpp: the looks' emulated film frame rate

namespace rb2 {

double VblankRate() {
  thread_local double rate = 60.0;
  thread_local std::chrono::steady_clock::time_point read;
  const auto now = std::chrono::steady_clock::now();
  if (read == std::chrono::steady_clock::time_point{} || now - read > std::chrono::seconds(1)) {
    read = now;
    rate = rex::cvar::Query<bool>("vsync") ? std::clamp(rex::cvar::Query<double>("video_mode_refresh_rate"), 24.0, 240.0)
                                           : 1000.0;
  }
  return rate;
}

}  // namespace rb2

namespace {

uint8_t* GuestBase() {
  auto* kernel = rex::system::kernel_state();
  return kernel && kernel->memory() ? kernel->memory()->virtual_membase() : nullptr;
}

constexpr uint32_t kCurrentLook = 0x82AB0394;  // RndPostProc's selected look (sub_821F3998)
constexpr uint32_t kLookEmulateFps = 336;
// TheTaskMgr: its timelines at +40, the first one's seconds at +16 and the frame before's at +20 (DeltaSeconds,
// sub_82650BF0).
constexpr uint32_t kTaskMgr = 0x82B5C6B8;
// CharHair, from Poll's this (its RndPollable part, 8 bytes into the object Simulate is given).
constexpr uint32_t kHairObject = 8;         // back to the object
constexpr uint32_t kHairStrands = 40;       // the strands' begin and end
constexpr uint32_t kHairPrewarm = 56;       // steps a reset owes (sub_823F3A88): the next Poll starts from the bones
constexpr uint32_t kHairUsesLookRate = 61;  // byte, the look's emulate_fps taken as its rate
constexpr uint32_t kStrandSize = 136, kStrandRoot = 8, kStrandPoints = 16;  // its root; its points' begin and end
constexpr uint32_t kPointSize = 112;        // a point: its position (x, y, z) first

uint32_t LoadWord(const uint8_t* base, uint32_t address) {
  uint32_t value;
  std::memcpy(&value, base + address, 4);
  return __builtin_bswap32(value);
}

float WordFloat(uint32_t bits) {
  float value;
  std::memcpy(&value, &bits, 4);
  return value;
}

uint32_t FloatWord(float value) {
  uint32_t bits;
  std::memcpy(&bits, &value, 4);
  return bits;
}

float LoadFloat(const uint8_t* base, uint32_t address) { return WordFloat(LoadWord(base, address)); }

void StoreWord(uint8_t* base, uint32_t address, uint32_t value) {
  value = __builtin_bswap32(value);
  std::memcpy(base + address, &value, 4);
}

// The selected look's emulated frame rate, 0 without one.
float LookFps(const uint8_t* base) {
  const uint32_t look = LoadWord(base, kCurrentLook);
  return look ? LoadFloat(base, look + kLookEmulateFps) : 0.0f;
}

// Whether the characters are updated at the look's emulated rate (the film frame rate on and the look has one), not in
// every frame.
bool CharactersAtLookRate(const uint8_t* base) { return REXCVAR_GET(rb2_fx_low_fps) && LookFps(base) > 0.0f; }

bool AboveSixty() { return rb2::VblankRate() > 60.5; }

// The world's polls a second with the film frame rate given `fps`, at `rate` frames a second: every frame but one of
// its cycle (sub_821F4098: round(120 / fps) half frames; under 2 frames it has none and every frame is polled).
double WorldPolls(double fps, double rate) {
  const double cycle = std::floor(120.0 / std::clamp(std::floor(fps + 0.5), 1.0, 60.0) + 0.5) / 2.0;
  return cycle < 2.0 ? rate : rate * (1.0 - 1.0 / cycle);
}

// With the film frame rate on and a look that has one (CharactersAtLookRate): the world's polls a second on the
// console, and the part of one of them a poll here is (RB2LowFpsHook gives the cycle fps * 60 / VblankRate()).
double ConsoleWorldPolls(const uint8_t* base) { return WorldPolls(LookFps(base), 60.0); }
double ConsoleWorldPollsPerPoll(const uint8_t* base) {
  const double rate = rb2::VblankRate();
  return ConsoleWorldPolls(base) / WorldPolls(LookFps(base) * 60.0 / rate, rate);
}

// The 60 Hz steps a once-a-frame update owes this frame, kept per object: 1 at 60 FPS, alternately 0 and 1 at 120.
uint32_t StepsAt60(uint32_t object) {
  thread_local std::unordered_map<uint32_t, double> owed;
  double& steps = owed[object];
  steps += 60.0 / rb2::VblankRate();
  const double whole = std::min(std::floor(steps), 4.0);
  steps = std::min(steps - whole, 1.0);
  return uint32_t(whole);
}

}  // namespace


REX_EXTERN(__imp__sub_825FE0C8);
REX_EXTERN(__imp__sub_823F3C98);
REX_EXTERN(__imp__sub_823F2E00);
REX_EXTERN(__imp__sub_824FD970);

namespace {

// A point of a CharHair and its position, as the guest's words.
struct HairPoint {
  uint32_t address;
  uint32_t position[3];
};

// What is kept of a CharHair polled in every frame.
struct HairState {
  std::chrono::steady_clock::time_point polled{};  // its last poll
  double owed = 0.0;                               // steps owed: after a step, the part of a step since it
  std::vector<HairPoint> before;                   // its points before the last step; empty: none to go from
};

// The longest time between two polls of a CharHair that is polled in every frame, or with the world in every frame but
// one of the film frame rate's cycle, in seconds. Longer: it was not polled for a while (a panel shown again, a frame
// that took that long), and the poll is one step, as on the console.
constexpr double kEveryFrame = 0.05;

void ReadHairPoints(const uint8_t* base, uint32_t hair, std::vector<HairPoint>& points) {
  points.clear();
  const uint32_t strands = LoadWord(base, hair + kHairStrands), strands_end = LoadWord(base, hair + kHairStrands + 4);
  if (strands_end < strands || strands_end - strands > kStrandSize * 1024) return;
  for (uint32_t strand = strands; strand + kStrandSize <= strands_end; strand += kStrandSize) {
    if (!LoadWord(base, strand + kStrandRoot)) continue;  // the game skips it too
    const uint32_t begin = LoadWord(base, strand + kStrandPoints), end = LoadWord(base, strand + kStrandPoints + 4);
    if (end < begin || end - begin > kPointSize * 1024) continue;
    for (uint32_t point = begin; point + kPointSize <= end; point += kPointSize) {
      points.push_back({point, {LoadWord(base, point), LoadWord(base, point + 4), LoadWord(base, point + 8)}});
    }
  }
}

// The bones placed from the points as they are (sub_823F2E00, what Poll does with the game's time stopped).
void PlaceHairBones(PPCContext& ctx, uint8_t* base, uint32_t hair) {
  ctx.r3.u32 = hair - kHairObject;
  __imp__sub_823F2E00(ctx, base);
}

// The bones placed between the points before the last step and the points now, `part` of the way.
void PlaceHairBonesBetween(PPCContext& ctx, uint8_t* base, uint32_t hair, HairState& state, double part) {
  thread_local std::vector<HairPoint> now;
  ReadHairPoints(base, hair, now);
  bool same = now.size() == state.before.size();
  for (size_t i = 0; same && i < now.size(); ++i) same = now[i].address == state.before[i].address;
  if (!same) {  // its strands changed: nothing to go from until the next step
    state.before.clear();
    PlaceHairBones(ctx, base, hair);
    return;
  }
  const float t = float(std::clamp(part, 0.0, 1.0));
  for (size_t i = 0; i < now.size(); ++i) {
    for (uint32_t axis = 0; axis < 3; ++axis) {
      const float from = WordFloat(state.before[i].position[axis]), to = WordFloat(now[i].position[axis]);
      StoreWord(base, now[i].address + 4 * axis, FloatWord(from + (to - from) * t));
    }
  }
  PlaceHairBones(ctx, base, hair);
  for (const HairPoint& point : now) {
    for (uint32_t axis = 0; axis < 3; ++axis) StoreWord(base, point.address + 4 * axis, point.position[axis]);
  }
}

// A CharHair's poll above 60 FPS: `rate` steps a second of real time.
void PollHair(PPCContext& ctx, uint8_t* base, uint32_t hair, double rate) {
  thread_local std::unordered_map<uint32_t, HairState> states;
  const auto now = std::chrono::steady_clock::now();
  if (states.size() > 256) {  // objects long gone
    std::erase_if(states, [&](const auto& entry) { return now - entry.second.polled > std::chrono::seconds(10); });
  }
  HairState& state = states[hair];
  const double gap = state.polled == std::chrono::steady_clock::time_point{}
                         ? 1.0
                         : std::chrono::duration<double>(now - state.polled).count();
  state.polled = now;
  const auto poll = [&] {
    ctx.r3.u32 = hair;
    __imp__sub_823F3C98(ctx, base);
  };
  // Not polled in every frame, or reset (its points taken from the bones again): a step, as the game does.
  if (gap > kEveryFrame || int32_t(LoadWord(base, hair + kHairPrewarm)) > 0) {
    state.owed = 0.0;
    state.before.clear();
    poll();
    return;
  }
  // The game's time stopped: Poll places the bones without a step, and the hair stays where it was shown.
  const uint32_t timelines = LoadWord(base, kTaskMgr + 40);
  if (LoadFloat(base, timelines + 16) - LoadFloat(base, timelines + 20) == 0.0f) {
    poll();
    if (!state.before.empty()) PlaceHairBonesBetween(ctx, base, hair, state, state.owed);
    return;
  }
  state.owed += gap * rate;
  const uint32_t steps = uint32_t(std::min(std::floor(state.owed), 2.0));
  state.owed = std::min(state.owed - steps, 1.0);
  for (uint32_t i = 0; i < steps; ++i) {
    if (i + 1 == steps) ReadHairPoints(base, hair, state.before);
    poll();
  }
  if (!state.before.empty()) {
    PlaceHairBonesBetween(ctx, base, hair, state, state.owed);
  } else if (steps == 0) {
    PlaceHairBones(ctx, base, hair);
  }
}

}  // namespace

// CharHair::Poll (sub_823F3C98): one simulation step.
REX_HOOK_RAW(sub_823F3C98) {
  const uint32_t hair = ctx.r3.u32;
  if (CharactersAtLookRate(base) && base[hair + kHairUsesLookRate]) {
    // Given the look's rate, and polled with the world: as many steps a second as on the console.
    if (AboveSixty()) {
      PollHair(ctx, base, hair, ConsoleWorldPolls(base));
    } else {
      __imp__sub_823F3C98(ctx, base);
    }
    return;
  }
  // Updated in every frame: given 60 (the look's rate hidden for the call), and stepped 60 times a second.
  const uint32_t look = LoadWord(base, kCurrentLook);
  const bool hide = look && base[hair + kHairUsesLookRate] && LoadFloat(base, look + kLookEmulateFps) > 0.0f;
  const uint32_t look_fps = hide ? LoadWord(base, look + kLookEmulateFps) : 0;
  if (hide) StoreWord(base, look + kLookEmulateFps, 0);
  if (AboveSixty()) {
    PollHair(ctx, base, hair, 60.0);
  } else {
    __imp__sub_823F3C98(ctx, base);
  }
  if (hide) StoreWord(base, look + kLookEmulateFps, look_fps);
}

// 0x8233B204 (sub_8233B198, fcmpu cr6,f1,f29): a shake's chance of a kick in this call, meant for the rate the game
// expects to call it at (the look's emulated rate, else 60), given for the rate it is called at.
void RB2ShakeKickHook(PPCRegister& f29) {
  const uint8_t* base = GuestBase();
  if (!base) return;
  const double chance = std::clamp(f29.f64, 0.0, 1.0);
  if (CharactersAtLookRate(base)) {  // called with the world's polls
    if (AboveSixty()) f29.f64 = 1.0 - std::pow(1.0 - chance, ConsoleWorldPollsPerPoll(base));
    return;
  }
  const double look = LookFps(base), expected = look > 0.0 ? look : 60.0, rate = rb2::VblankRate();
  if (std::abs(rate - expected) < 0.5) return;
  f29.f64 = 1.0 - std::pow(1.0 - chance, expected / rate);
}

// 0x8233B3CC (sub_8233B198, after fdivs f30,f31,f0): the shake's spring step in 60 Hz steps a call, 60 / the rate it
// is called at; with the film frame rate on, the game's 60 / the look's rate for one of the console's polls.
void RB2ShakeStepHook(PPCRegister& f30) {
  const uint8_t* base = GuestBase();
  if (!base) return;
  if (CharactersAtLookRate(base)) {
    if (AboveSixty()) f30.f64 *= ConsoleWorldPollsPerPoll(base);
    return;
  }
  f30.f64 = 60.0 / rb2::VblankRate();
}

// HelpBarPanel's slot (sub_824FD970): one 60 Hz step of its icon switch and fades.
REX_HOOK_RAW(sub_824FD970) {
  const uint32_t slot = ctx.r3.u32;
  if (!AboveSixty()) {
    __imp__sub_824FD970(ctx, base);
    return;
  }
  const uint32_t steps = StepsAt60(slot);
  for (uint32_t i = 0; i < steps; ++i) {
    ctx.r3.u32 = slot;
    __imp__sub_824FD970(ctx, base);
  }
}

namespace {

// The song's clock at the start of a song. Until the audio plays, the game's clock runs on a timer (sub_82540488); from
// then on on the audio's position (Game::Poll, sub_825E06F0). Both go through the game's own smoothing (sub_825FE0C8:
// the mean step of the last 30 calls, held near the position given). Where the two clocks meet they differ by some
// milliseconds: the output jumps after the position, and the jump, in the mean for 30 calls, makes the clock run fast
// for as long. The notes on the highway move by this clock. Here the difference is made up at 3 % of the clock's speed
// at most, from the calls before the start until it is gone; the rest of the song gets the game's own value.
struct SongStart {
  using Clock = std::chrono::steady_clock;
  static constexpr double kFrom = -300.0, kUntil = 3000.0;  // song time, ms
  static constexpr double kSlew = 0.03, kFar = 60.0;        // of a step; ms: a seek, not the start
  double game = 0.0, shown = 0.0, step = 0.0;
  bool known = false, active = false;
  Clock::time_point called{};

  double Next(double ms) {
    const Clock::time_point now = Clock::now();
    const double wall = std::chrono::duration<double, std::milli>(now - called).count();
    called = now;
    const double moved = ms - game;
    game = ms;
    if (!known || moved < 0.0 || wall > 100.0 || std::abs(ms - shown) > kFar) {
      known = true;
      active = false;
      step = 0.0;
      return shown = ms;
    }
    if (!active) {
      if (ms >= kFrom && ms < 0.0 && step > 0.0) {
        active = true;
      } else {
        if (ms < kFrom && moved > 0.0) step = step > 0.0 ? step + (moved - step) * 0.05 : moved;
        return shown = ms;
      }
    }
    // A frame that came late moves the clock by the frames it missed too.
    const double frames = std::clamp(std::round(std::min(wall, moved) / step), 1.0, 8.0);
    const double ahead = ms - (shown + step * frames);
    shown += step * frames + std::clamp(ahead, -kSlew * step, kSlew * step);
    if (ms > kUntil && std::abs(ms - shown) < 0.02) active = false;
    return shown;
  }
};

}  // namespace

// The game's smoothing of the song's position: f1 the position in ms, returned smoothed.
REX_HOOK_RAW(sub_825FE0C8) {
  const double position = ctx.f1.f64;
  __imp__sub_825FE0C8(ctx, base);
  if (!REXCVAR_GET(rb2_smooth_song_start)) return;
  static SongStart start;
  const double game = ctx.f1.f64;
  ctx.f1.f64 = double(float(start.Next(game)));
}
