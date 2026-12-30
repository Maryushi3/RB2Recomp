// rb2 - pro drums: cymbals and pads told apart, as in Rock Band 3 (docs/pro-drums.md).
//
// The game knows which yellow, blue and green drum notes are toms: PART DRUMS' notes 110-112 (SongParser) fill a map per
// track (SongData +92, {tick, mask of lanes}), which picks the smashers' hit_drum or hit_cymbal effect and a gem type,
// "tom", whose widget is the same as "normal"'s in config/track_graphics.dta. With rb2_pro_drums:
// - the look: a gem's widget is asked for as "%s_hopo" first when the gem is a HOPO, then as "%s" (sub_82A21318, GemRep;
//   the sets of the drums have no HOPOs). A cymbal asks as a HOPO, and the answer (sub_82A0AF10) is the drum highway's
//   own, unused HOPO widgets of the same color (star_hopo.wid with Overdrive, gem_miss_hopo.wid once missed). Their
//   meshes are given the shape of a cymbal, round with a bell, when the drums' highway is set up (sub_82A0D0B8). The
//   drums have a GemTrackDir of their own ("drum" in track/trackpanel.milo), whose cymbals join its group of drum gems, so the guitar's HOPOs stay as they are;
// - disco flip: a chart marks with the mix event drums<n>d the sections where the snare is on yellow and the hi-hat on
//   red. There the two change places, for the notes and the audio (the event loses its d), as Rock Band 3's pro mode
//   does; drums<n>dnoflip keeps the notes. Without a yellow cymbal (rb2_pro_cymbal_yellow) they stay as charted. Done once a song's notes are loaded (sub_8267A430 -> sub_82694648);
// - the hit: a Rock Band kit with cymbals reports with each hit whether it was a pad (XInput's right stick click) or a
//   cymbal (right shoulder; the D-pad's up is yellow's, down blue's). A note hit on the wrong one is a miss, and a
//   hit without the cymbal's signal is a pad's: a kit without cymbals cannot play their notes, whose switches are
//   there for that.
// - the hit's effect: a cymbal rocks and throws no pieces of a gem, as in Rock Band 3 (sub_82A208A8). Rock Band 2 has
//   an effect for the cymbals, hardly to be told from the pads', and Deluxe plays the plain one instead.
// Whether a song is played on drums or pro drums is asked in the game's menus (pro_drums_menu.cpp).
// Songs of the Rock Band Network without a single tom note were charted without them, not with cymbals only: they keep
// the pads.

#include "pro_drums.h"

#include "open_notes.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

REXCVAR_DEFINE_BOOL(rb2_pro_drums, false, "RB2",
                    "Pro drums, as in Rock Band 3: the yellow, blue and green cymbals told apart from the pads (their "
                    "notes round), and disco flip sections played as on a real kit; false = as on the console");
REXCVAR_DEFINE_BOOL(rb2_pro_cymbal_yellow, true, "RB2", "Pro drums: the kit has a yellow cymbal");
REXCVAR_DEFINE_BOOL(rb2_pro_cymbal_blue, true, "RB2", "Pro drums: the kit has a blue cymbal");
REXCVAR_DEFINE_BOOL(rb2_pro_cymbal_green, true, "RB2", "Pro drums: the kit has a green cymbal");
REXCVAR_DEFINE_BOOL(rb2_pro_drums_strict, true, "RB2",
                    "Pro drums: a cymbal's note needs a hit the kit reports as a cymbal's, and a pad's note one that is "
                    "not; false = both count");

namespace {

// Deluxe's executable.
constexpr uint32_t kSongDb = 0x82B5B41C;  // TheSongDB: +4 the SongData

constexpr uint32_t kSongDataTracks = 4;
constexpr uint32_t kSongDataTrackInfos = 56;  // per track: +0 its name, a Symbol
constexpr uint32_t kSongDataTomMaps = 92;    // per track: +4 / +8 a vector of {tick, mask}, {0, 0} the first
constexpr uint32_t kSongDataGemDbs = 104;    // per difficulty: +0 the tracks' gem lists, their vector at +8
constexpr uint32_t kSongDataMixDbs = 140;    // per difficulty: +0 the tracks' vectors of {tick, String}
constexpr uint32_t kGemSize = 16;            // GameGem: +4 the tick, +12 the mask of lanes
constexpr uint32_t kMixSize = 24;            // +0 the tick, +4 a String (+16 its text)
constexpr uint32_t kMixText = 20;

constexpr int kRed = 1, kYellow = 2, kBlue = 3, kGreen = 4;

uint32_t Load32(const uint8_t* base, uint32_t address) {
  uint32_t value;
  std::memcpy(&value, base + address, sizeof(value));
  return __builtin_bswap32(value);
}

void Store32(uint8_t* base, uint32_t address, uint32_t value) {
  value = __builtin_bswap32(value);
  std::memcpy(base + address, &value, sizeof(value));
}

void StoreFloat(uint8_t* base, uint32_t address, float value) {
  uint32_t bits;
  std::memcpy(&bits, &value, sizeof(bits));
  Store32(base, address, bits);
}

std::string_view Text(const uint8_t* base, uint32_t text) {
  if (text == 0) return {};
  const char* chars = reinterpret_cast<const char*>(base + text);
  return std::string_view(chars, strnlen(chars, 64));
}

struct Settings {
  bool on;  // the launcher's switch: pro drums are offered
  bool strict;
  std::array<bool, 5> cymbal;  // by lane
};

const Settings& Get() {
  static const Settings settings = [] {
    Settings s{REXCVAR_GET(rb2_pro_drums),
               REXCVAR_GET(rb2_pro_drums_strict),
               {false, false, REXCVAR_GET(rb2_pro_cymbal_yellow), REXCVAR_GET(rb2_pro_cymbal_blue),
                REXCVAR_GET(rb2_pro_cymbal_green)}};
    if (s.on) {
      REXLOG_INFO("[pro drums] on: cymbals{}{}{}{}", s.cymbal[kYellow] ? " yellow" : "", s.cymbal[kBlue] ? " blue" : "",
                  s.cymbal[kGreen] ? " green" : "",
                  s.cymbal[kYellow] || s.cymbal[kBlue] || s.cymbal[kGreen] ? "" : " none");
    }
    return s;
  }();
  return settings;
}

// The song that plays (or loads) is played on pro drums: the player's choice, taken when its notes are loaded.
std::atomic<bool> g_pro{false};

// The song that plays (or loads) came from the Rock Band Network.
std::atomic<bool> g_network_song{false};

// The last .mid opened, without its ending, until its song is loaded: a song on the disc opens none.
std::mutex g_song_mutex;
std::string g_song_file;

int LaneOf(uint8_t mask) {
  for (int lane = 0; lane < 8; ++lane) {
    if (mask & (1 << lane)) return lane;
  }
  return -1;
}

// The lanes that are toms at a tick, and whether the track marks any.
uint32_t TomMask(const uint8_t* base, uint32_t song, uint32_t track, int32_t tick, bool& marked) {
  marked = false;
  const uint32_t maps = Load32(base, song + kSongDataTomMaps);
  const uint32_t map = maps ? Load32(base, maps + 4 * track) : 0;
  if (map == 0) return 0;
  const uint32_t begin = Load32(base, map + 4), end = Load32(base, map + 8);
  if (begin == 0 || end <= begin + 8) return 0;  // the first entry alone: no markers
  marked = true;
  uint32_t low = 0, high = (end - begin) / 8;  // the last entry at or before the tick
  while (low < high) {
    const uint32_t middle = (low + high) / 2;
    if (int32_t(Load32(base, begin + 8 * middle)) <= tick) {
      low = middle + 1;
    } else {
      high = middle;
    }
  }
  return low == 0 ? 0 : Load32(base, begin + 8 * (low - 1) + 4);
}

bool IsCymbal(const uint8_t* base, uint32_t song, uint32_t track, int32_t tick, int lane) {
  if (lane < kYellow || lane > kGreen || !Get().cymbal[lane] || song == 0) return false;
  if (track >= Load32(base, song + kSongDataTracks)) return false;
  bool marked;
  const uint32_t toms = TomMask(base, song, track, tick, marked);
  if (!marked && g_network_song.load(std::memory_order_relaxed)) return false;
  return (toms & (1u << lane)) == 0;
}

uint32_t CurrentSong(const uint8_t* base) {
  const uint32_t db = Load32(base, kSongDb);
  return db ? Load32(base, db + 4) : 0;
}

// A track's info in the track's templates (GemRepTemplate +4): +4 the instrument's Symbol, +12 the track.
bool IsDrums(const uint8_t* base, uint32_t track_info) {
  return track_info != 0 && Text(base, Load32(base, track_info + 4)) == "drum";
}

// --- Disco flip ---

thread_local uint32_t t_loading_song = 0;

void FlipDisco(uint8_t* base, uint32_t song, uint32_t difficulty) {
  // Without a yellow cymbal the hi-hat stays where the chart has it, on red, and the snare on the yellow pad.
  if (!Get().cymbal[kYellow]) return;
  const uint32_t gem_db = Load32(base, Load32(base, song + kSongDataGemDbs) + 4 * difficulty);
  const uint32_t mix_db = Load32(base, Load32(base, song + kSongDataMixDbs) + 4 * difficulty);
  if (gem_db == 0 || mix_db == 0) return;
  const uint32_t tracks = Load32(base, song + kSongDataTracks);
  for (uint32_t track = 0; track < tracks && track < 64; ++track) {
    if (4 * track >= Load32(base, mix_db + 4) - Load32(base, mix_db)) break;
    const uint32_t mixes = Load32(base, Load32(base, mix_db) + 4 * track);
    const uint32_t list = Load32(base, Load32(base, gem_db) + 4 * track);
    if (mixes == 0 || list == 0) continue;
    const uint32_t mix_begin = Load32(base, mixes), mix_end = Load32(base, mixes + 4);
    struct Section {
      int32_t from, to;
    };
    std::vector<Section> sections;
    bool flipped = false;
    for (uint32_t at = mix_begin; at < mix_end; at += kMixSize) {
      const int32_t tick = int32_t(Load32(base, at));
      const uint32_t text = Load32(base, at + kMixText);
      const std::string_view name = Text(base, text);
      bool flip = false;
      if (name.starts_with("drums")) {
        if (name.ends_with("dnoflip")) {
          // The game has no such mix: its audio is the d one's.
          base[text + name.size() - 6] = 0;
        } else if (name.ends_with("d")) {
          flip = true;
          base[text + name.size() - 1] = 0;  // the notes on their own lanes: the plain mix
        }
      }
      if (flip != flipped) {
        if (flip) {
          sections.push_back({tick, INT32_MAX});
        } else {
          sections.back().to = tick;
        }
        flipped = flip;
      }
    }
    if (sections.empty()) continue;
    const uint32_t begin = Load32(base, list + 8), end = Load32(base, list + 12);
    int count = 0;
    size_t section = 0;
    for (uint32_t gem = begin; gem < end;) {
      const int32_t tick = int32_t(Load32(base, gem + 4));
      uint32_t next = gem;
      uint8_t lanes = 0;
      while (next < end && int32_t(Load32(base, next + 4)) == tick) {
        lanes |= base[next + 12];
        next += kGemSize;
      }
      while (section < sections.size() && tick >= sections[section].to) ++section;
      if (section == sections.size()) break;
      const bool red = lanes & (1 << kRed), yellow = lanes & (1 << kYellow);
      bool marked;
      if (tick >= sections[section].from && red != yellow &&
          !(TomMask(base, song, track, tick, marked) & (1u << kYellow))) {
        for (uint32_t at = gem; at < next; at += kGemSize) {
          uint8_t& mask = base[at + 12];
          const uint8_t swapped = uint8_t((mask & ~0x06) | ((mask & 0x02) << 1) | ((mask & 0x04) >> 1));
          if (swapped != mask) {
            mask = swapped;
            ++count;
          }
        }
      }
      gem = next;
    }
    REXLOG_INFO("[pro drums] disco flip: track {}, difficulty {}: {} sections, {} notes put on their own lanes", track,
                difficulty, sections.size(), count);
  }
}

// --- The cymbals' shape ---

constexpr uint32_t kWidgetMeshes = 52;  // TrackWidget: a list of {mesh, next}
constexpr uint32_t kMeshVerts = 216;    // RndMesh: the vertices (80 bytes each), their count
constexpr uint32_t kMeshFaces = 224;    // a vector of faces, three 16-bit indices each
constexpr uint32_t kMeshMaterial = 236;  // a reference to its material
constexpr uint32_t kMeshOwner = 268;    // the mesh whose geometry it draws
constexpr uint32_t kMeshDrawnVerts = 316;  // DxMesh: the vertices in its buffer
constexpr uint32_t kMeshRepeatIndices = 332;  // the indices a draw of many copies reads, made from the faces at its first
constexpr uint32_t kRenderer = 0x82B5BF58;  // DxRnd: +576 the resources to release once no frame uses them
constexpr uint32_t kVertexSize = 80;
constexpr uint32_t kVectorName = 0x82036A98;  // the name operator new gives its blocks
constexpr uint32_t kGroupObject = 320;  // RndGroup: its Object, which the directory finds
constexpr int kSegments = 28;  // up to 43 notes are one draw of at most 65535 indices: under 508 faces

struct Ring {
  float radius, z;
  float slope;  // the normal's lean outward, 0 up to 1 level
  bool metal;
};
// From the bell to the edge; the note's color with bright rings at the bell's foot and the edge.
constexpr Ring kRings[] = {
    {0.14f, 1.36f, 0.35f, false}, {0.30f, 1.00f, 0.75f, false}, {0.30f, 1.00f, 0.45f, true},
    {0.35f, 0.95f, 0.30f, true},  {0.35f, 0.95f, 0.22f, false}, {0.93f, 0.60f, 0.30f, false},
    {0.93f, 0.60f, 0.35f, true},  {1.00f, 0.52f, 0.60f, true},  {1.00f, 0.30f, 0.98f, true},
};
constexpr uint32_t kRingCount = uint32_t(std::size(kRings));
constexpr float kRadiusX = 2.20f, kRadiusY = 1.62f;  // a pad's gem is 2.45 by 1.18

}  // namespace

REX_EXTERN(__imp__sub_82A21318);
REX_EXTERN(__imp__sub_82A0AF10);
REX_EXTERN(__imp__sub_82A0D0B8);
REX_EXTERN(__imp__sub_82684500);
REX_EXTERN(__imp__sub_8268B110);
REX_EXTERN(__imp__sub_82A208A8);
REX_EXTERN(__imp__sub_82A203D8);
REX_EXTERN(__imp__sub_82A23338);
REX_EXTERN(sub_825FAF10);  // SongDB: a track's GameGem (r3 the SongDB, r4 the track, r5 which)
REX_EXTERN(__imp__sub_826971F0);
REX_EXTERN(__imp__sub_8267A430);
REX_EXTERN(__imp__sub_82694648);
REX_EXTERN(sub_8268B278);  // TrackWatcherImpl: a swing that hits nothing (r3 this, f1 the time, r5 the lane, r6 the gem)
REX_EXTERN(sub_822F2930);  // Symbol::Symbol(const char*): r3 the symbol, r4 the text
REX_EXTERN(sub_82384768);  // the track directory's widget by its name (r3 the directory, r4 the name, r5 fail loudly)
REX_EXTERN(sub_82659340);  // ObjectDir::FindObject (r3 the directory, r4 the name, r5 the parents too)
REX_EXTERN(sub_82254930);  // RndGroup::AddObject (r3 the group, r4 the object, r5 before which one)
REX_EXTERN(sub_821FEA58);  // the vertices' resize (r3 their array, r4 the count)
REX_EXTERN(sub_822F1B68);  // operator new
REX_EXTERN(sub_822F1B88);  // the vectors' allocator (r3 the size, r4 a name): 128 bytes or less come from a pool
REX_EXTERN(sub_82647300);  // DxMesh::Sync (r3 the mesh, r4 what changed)
REX_EXTERN(sub_8263EE30);  // vector<D3DResource*>::push_back (r3 the vector, r4 the value's address)
REX_EXTERN(sub_82490318);  // the JoypadData of a pad
REX_EXTERN(sub_821FD920);  // a reference (r3) is set to an object (r4)
REX_EXTERN(sub_8264FFF0);  // DataArray::Execute (r3 the result's node, r4 the command)
REX_EXTERN(sub_8266D420);  // DataReadString: r3 a script's text -> its DataArray
REX_EXTERN(sub_82686780);  // a track's tom map: a lane's toms start (r3 the map, r4 the tick, r5 the lane), in order
REX_EXTERN(sub_826867F8);  // the same: they end

namespace {

// A call of the game's own function from a hook, on the stack below the caller's frame; the caller's registers kept.
template <typename Function>
uint32_t Call(PPCContext& ctx, uint8_t* base, Function function, uint32_t r3, uint32_t r4 = 0, uint32_t r5 = 0) {
  PPCContext saved = ctx;
  ctx.r1.u64 = ctx.r1.u32 - 0x200;
  Store32(base, ctx.r1.u32, saved.r1.u32);
  ctx.r3.u64 = r3;
  ctx.r4.u64 = r4;
  ctx.r5.u64 = r5;
  function(ctx, base);
  const uint32_t result = ctx.r3.u32;
  ctx = saved;
  return result;
}

uint32_t MakeSymbol(PPCContext& ctx, uint8_t* base, std::string_view name) {
  const uint32_t at = ctx.r1.u32 - 0x100;
  Store32(base, at, 0);
  std::memcpy(base + at + 8, name.data(), name.size());
  base[at + 8 + name.size()] = 0;
  Call(ctx, base, sub_822F2930, at, at + 8);
  return Load32(base, at);
}

// The markers from the user data's folder pro_drums for a song that has none of its own.
void AddTomMarkers(PPCContext& ctx, uint8_t* base, uint32_t song, const std::string& name) {
  const uint32_t tracks = Load32(base, song + kSongDataTracks);
  const uint32_t infos = Load32(base, song + kSongDataTrackInfos), maps = Load32(base, song + kSongDataTomMaps);
  if (infos == 0 || maps == 0) return;
  for (uint32_t track = 0; track < tracks && track < 64; ++track) {
    const uint32_t info = Load32(base, infos + 4 * track), map = Load32(base, maps + 4 * track);
    if (info == 0 || map == 0 || Text(base, Load32(base, info)) != "PART DRUMS") continue;
    bool marked;
    TomMask(base, song, track, 0, marked);
    if (marked) return;
    const std::vector<rb2::TomMarker> markers = rb2::AddedTomMarkers(name);
    for (const rb2::TomMarker& marker : markers) {
      Call(ctx, base, marker.on ? sub_82686780 : sub_826867F8, map, uint32_t(marker.tick), uint32_t(marker.lane));
    }
    REXLOG_INFO("[pro drums] {} has no tom markers of its own: {} added", name, markers.size());
    return;
  }
}

// The cymbals' widget for a pad's: drum_yellow.wid -> gem_yellow_hopo.wid, drum_star.wid -> star_hopo.wid,
// drum_miss.wid -> gem_miss_hopo.wid. By its name, so the lefty set and changed colors follow.
std::string CymbalWidget(std::string_view pad) {
  if (pad == "drum_star.wid") return "star_hopo.wid";
  if (!pad.starts_with("drum_") || !pad.ends_with(".wid")) return {};
  const std::string_view name = pad.substr(5, pad.size() - 9);
  if (name != "yellow" && name != "blue" && name != "green" && name != "miss" && name != "red") return {};
  return "gem_" + std::string(name) + "_hopo.wid";
}

void WriteVertex(uint8_t* base, uint32_t at, float x, float y, float z, float nx, float ny, float nz, float u, float v) {
  std::memset(base + at, 0, kVertexSize);
  const std::pair<uint32_t, float> values[] = {{0, x},     {4, y},     {8, z},     {16, nx},   {20, ny},  {24, nz},
                                               {32, 1.0f}, {36, 1.0f}, {40, 1.0f}, {44, 1.0f}, {48, u},   {52, v},
                                               {64, 1.0f}, {76, -1.0f}};
  for (const auto& [offset, value] : values) StoreFloat(base, at + offset, value);
  base[at + 59] = 1;  // the bones' indices, 0 to 3, as the vertices' constructor sets them
  base[at + 61] = 2;
  base[at + 63] = 3;
}

// One of prism_gems.tex's colors, 4 by 4 of them: its body around (0.125, 0.11), a bright line at 0.229.
struct Tile {
  float u, v;
};

// The cymbals' shape without a model of their own.
rb2::CymbalModel RoundShape(Tile tile) {
  rb2::CymbalModel model;
  model.vertices.push_back({{0.0f, 0.0f, 1.45f}, {0.0f, 0.0f, 1.0f}, {tile.u + 0.125f, tile.v + 0.11f}});
  for (const Ring& r : kRings) {
    for (int s = 0; s < kSegments; ++s) {
      const float angle = 6.2831853f * float(s) / kSegments, c = std::cos(angle), n = std::sin(angle);
      const float up = std::sqrt(std::max(0.0f, 1.0f - r.slope * r.slope));
      const float u = r.metal ? 0.125f : 0.125f + 0.045f * r.radius * c;
      const float v = r.metal ? 0.229f : 0.11f - 0.07f * r.radius * n;
      model.vertices.push_back({{kRadiusX * r.radius * c, kRadiusY * r.radius * n, r.z},
                                {r.slope * c, r.slope * n, up},
                                {tile.u + u, tile.v + v}});
    }
  }
  auto face = [&](uint32_t a, uint32_t b, uint32_t c) {
    for (const uint32_t index : {a, b, c}) model.indices.push_back(uint16_t(index));
  };
  for (uint32_t s = 0; s < kSegments; ++s) {
    const uint32_t t = (s + 1) % kSegments;
    face(0, 1 + s, 1 + t);
    for (uint32_t ring = 0; ring + 1 < kRingCount; ++ring) {
      const uint32_t inner = 1 + ring * kSegments, outer = inner + kSegments;
      face(inner + s, outer + s, outer + t);
      face(inner + s, outer + t, inner + t);
    }
  }
  return model;
}

void ShapeMesh(PPCContext& ctx, uint8_t* base, uint32_t mesh, const rb2::CymbalModel& model) {
  const uint32_t count = uint32_t(model.vertices.size()), size = uint32_t(model.indices.size() * 2);
  Call(ctx, base, sub_821FEA58, mesh + kMeshVerts, count);
  // The faces are the game's vector, which it frees by their size: a hidden glow's 6 bytes go to the pool of 16, so they
  // have to come from there. From operator new, their next owner wrote past them, over the heap's list of free blocks.
  const uint32_t verts = Load32(base, mesh + kMeshVerts);
  const uint32_t faces = Call(ctx, base, sub_822F1B88, size, kVectorName);
  if (verts == 0 || faces == 0 || Load32(base, mesh + kMeshVerts + 4) != count) {
    REXLOG_WARN("[pro drums] no memory for a cymbal's shape");
    return;
  }
  for (uint32_t i = 0; i < count; ++i) {
    const rb2::CymbalVertex& v = model.vertices[i];
    WriteVertex(base, verts + kVertexSize * i, v.position[0], v.position[1], v.position[2], v.normal[0], v.normal[1],
                v.normal[2], v.uv[0], v.uv[1]);
  }
  uint32_t at = faces;
  for (const uint16_t index : model.indices) {
    base[at++] = uint8_t(index >> 8);
    base[at++] = uint8_t(index);
  }
  Store32(base, mesh + kMeshFaces, faces);
  Store32(base, mesh + kMeshFaces + 4, faces + size);
  Store32(base, mesh + kMeshFaces + 8, faces + size);
  if (const uint32_t indices = Load32(base, mesh + kMeshRepeatIndices)) {
    const uint32_t value = ctx.r1.u32 - 0x100;
    Store32(base, value, indices);
    Call(ctx, base, sub_8263EE30, kRenderer + 576, value);
    Store32(base, mesh + kMeshRepeatIndices, 0);
  }
  Call(ctx, base, sub_82647300, mesh, 0xBF);  // the vertices and the faces, as after loading
}

uint32_t Parse(PPCContext& ctx, uint8_t* base, std::string_view text) {
  const uint32_t at = Call(ctx, base, sub_822F1B68, uint32_t(text.size() + 1));
  if (at == 0) return 0;
  std::memcpy(base + at, text.data(), text.size());
  base[at + text.size()] = 0;
  return Call(ctx, base, sub_8266D420, at);  // kept for good
}

// The model's own material. The highway owns it and its textures: the game deletes them with the highway, after a song.
uint32_t CymbalMaterial(PPCContext& ctx, uint8_t* base, uint32_t directory) {
  static const uint32_t variable = Parse(ctx, base, "$rb2_cymbal_dir");
  static const uint32_t script = Parse(ctx, base,
      "{with $rb2_cymbal_dir"
      " {set $rb2_cymbal_tex {new Tex rb2_cymbal.tex}} {$rb2_cymbal_tex set_bitmap \"GAME:/rb2_cymbal.png\"}"
      " {set $rb2_cymbal_ems {new Tex rb2_cymbal_ems.tex}} {$rb2_cymbal_ems set_bitmap \"GAME:/rb2_cymbal_ems.png\"}"
      " {set $rb2_cymbal_norm {new Tex rb2_cymbal_norm.tex}}"
      " {$rb2_cymbal_norm set_bitmap \"GAME:/rb2_cymbal_norm.png\"}"
      " {set $rb2_cymbal_mat {new Mat rb2_cymbal.mat}}"
      " {$rb2_cymbal_mat set diffuse_tex $rb2_cymbal_tex}"
      " {$rb2_cymbal_mat set emissive_map $rb2_cymbal_ems}"
      " {$rb2_cymbal_mat set normal_map $rb2_cymbal_norm}"  // the shaders without one do not fit the notes
      " {$rb2_cymbal_mat set specular_rgb {pack_color 1 1 1}} {$rb2_cymbal_mat set specular_power 50}"
      " {$rb2_cymbal_mat set blend 3} {$rb2_cymbal_mat set z_mode 1}"
      " {$rb2_cymbal_mat set use_environ 1} {$rb2_cymbal_mat set prelit 0}}");
  if (variable == 0 || script == 0) return 0;
  const uint32_t name = MakeSymbol(ctx, base, "rb2_cymbal.mat");
  if (const uint32_t material = Call(ctx, base, sub_82659340, directory, name)) return material;
  // The variable: the highway as an object, its virtual base (found as sub_82384768 does).
  const uint32_t node = Load32(base, Load32(base, variable));
  Store32(base, node, directory + Load32(base, Load32(base, directory + 4) + 4) + 4);
  Store32(base, node + 4, 4);
  Call(ctx, base, sub_8264FFF0, ctx.r1.u32 - 0x100, Load32(base, Load32(base, script)));
  const uint32_t material = Call(ctx, base, sub_82659340, directory, name);
  if (material == 0) REXLOG_WARN("[pro drums] no material for the cymbals");
  return material;
}
void ShapeCymbals(PPCContext& ctx, uint8_t* base, uint32_t directory) {
  constexpr struct {
    const char* widget;
    Tile tile;
    int model;  // of the files' ones
  } kWidgets[] = {{"gem_red_hopo.wid", {0.0f, 0.0f}, 0},   {"gem_yellow_hopo.wid", {0.0f, 0.25f}, 1},
                  {"gem_blue_hopo.wid", {0.5f, 0.25f}, 2}, {"gem_green_hopo.wid", {0.0f, 0.5f}, 3},
                  {"star_hopo.wid", {0.5f, 0.5f}, 4},      {"gem_miss_hopo.wid", {0.0f, 0.0f}, 0}};
  static const rb2::CymbalModel nothing{{{{}, {0.0f, 0.0f, 1.0f}, {}}}, {0, 0, 0}};
  const std::vector<rb2::CymbalModel>& models = rb2::CymbalModels();
  // The highway draws one of two groups, the drums' gems or the guitar's, HOPOs among them: the cymbals join the drums'.
  const uint32_t group = Call(ctx, base, sub_82659340, directory, MakeSymbol(ctx, base, "drum_gems.grp"));
  for (const auto& [name, tile, own] : kWidgets) {
    const uint32_t widget = Call(ctx, base, sub_82384768, directory, MakeSymbol(ctx, base, name), 1);
    if (widget == 0) continue;
    const uint32_t object = Call(ctx, base, sub_82659340, directory, MakeSymbol(ctx, base, name));
    if (group != 0 && object != 0) Call(ctx, base, sub_82254930, group - kGroupObject, object);  // once each
    // The first mesh is the gem. The next is its glow, bars and a strip made for a rectangle (gold with Overdrive): none
    // on a cymbal.
    bool gem = true;
    for (uint32_t node = Load32(base, widget + kWidgetMeshes); node != 0; node = Load32(base, node + 4), gem = false) {
      const uint32_t mesh = Load32(base, node);
      if (mesh == 0) continue;
      const uint32_t owner = Load32(base, mesh + kMeshOwner);
      const uint32_t geometry = owner ? owner : mesh;
      const rb2::CymbalModel model = !gem ? nothing : models.empty() ? RoundShape(tile) : models[size_t(own)];
      // A mesh that draws another's geometry (a missed gem's) has a material of its own.
      if (const uint32_t material = gem && !models.empty() ? CymbalMaterial(ctx, base, directory) : 0) {
        Call(ctx, base, sub_821FD920, mesh + kMeshMaterial, material);
      }
      if (Load32(base, geometry + kMeshDrawnVerts) == model.vertices.size()) continue;  // shaped before
      ShapeMesh(ctx, base, geometry, model);
      REXLOG_INFO("[pro drums] {}: {} (mesh {:08X}, geometry {:08X})", name, gem ? "a cymbal" : "no glow", mesh, geometry);
    }
  }
}
// --- The hits ---

enum class Hit { kEither, kPad, kCymbal };

// What the pad that is being read reported with this hit, by its own color.
struct Report {
  uint32_t buttons = 0;
  bool lefty = false;
};
thread_local const Report* t_report = nullptr;
thread_local bool t_swing = false;

// JoypadData's buttons: a bit each, in the order of the game's JoypadButton.
constexpr uint32_t kButtonCymbal = 1u << 3, kButtonPad = 1u << 10, kButtonUp = 1u << 12, kButtonDown = 1u << 14;

Hit KindOf(const Report& report, int lane) {
  const int color = report.lefty ? 5 - lane : lane;
  const bool pad = report.buttons & kButtonPad, cymbal = report.buttons & kButtonCymbal;
  if (!cymbal) return Hit::kPad;  // no signal: a kit without cymbals, a controller, the keyboard
  if (!pad) return Hit::kCymbal;
  const bool up = report.buttons & kButtonUp, down = report.buttons & kButtonDown;
  if (color == kYellow) return up ? Hit::kCymbal : Hit::kPad;
  if (color == kBlue) return down ? Hit::kCymbal : Hit::kPad;
  return up || down ? Hit::kEither : Hit::kCymbal;
}

thread_local bool t_cymbal_look = false;

// --- The hit's effect ---

// The gem whose hit is being shown, on the drums, and the lane whose smasher is told next.
struct ShownHit {
  uint32_t track, tick;
  int lane;
};
thread_local ShownHit* t_shown = nullptr;

// The cymbals' effect on a smasher (gem_smasher_drum.milo): the pads' flares and glass, without the gem's caps and
// debris, and the smasher rocks by 3 degrees and jumps. The game has an animation of that name, a shiver of 1 degree on
// a part that the hit moves already; it gets Rock Band 3's course, once.
bool ShowCymbalHit(PPCContext& ctx, uint8_t* base, uint32_t smasher, bool bonus) {
  static const uint32_t smasher_variable = Parse(ctx, base, "$rb2_smasher");
  static const uint32_t bonus_variable = Parse(ctx, base, "$rb2_smasher_bonus");
  static const uint32_t script = Parse(ctx, base,
      "{do ($react {$rb2_smasher find smasher_cymbals_react.tnm})"
      " {if {!= {$react num_rot_keys} 6}"
      "  {$react set_trans {$rb2_smasher find smasher_drum_react.trans}}"
      "  {$react remove_rot_keys 0 100} {$react remove_trans_keys 0 100}"
      "  {$react add_rot_key 0 0 0 0} {$react add_rot_key 0 -3 0 1} {$react add_rot_key 0 3 0 2}"
      "  {$react add_rot_key 0 -2 0 4} {$react add_rot_key 0 2 0 5} {$react add_rot_key 0 0 0 6}"
      "  {$react add_trans_key 0 0 0.7 0} {$react add_trans_key 0 0 -0.2 2} {$react add_trans_key 0 0 0.3 4}"
      "  {$react add_trans_key 0 0 -0.1 5} {$react add_trans_key 0 0 0.2 6} {$react add_trans_key 0 0 -0.05 7}"
      "  {$react add_trans_key 0 0 0 8}}"
      " {if_else $rb2_smasher_bonus"
      "  {do {{$rb2_smasher find radial_flare_slow_bonus.ml} launch_particles}"
      "   {{$rb2_smasher find radial_flare_bonus.ml} launch_particles}"
      "   {{$rb2_smasher find broken_glass_squares_bonus.ml} launch_particles}}"
      "  {do {{$rb2_smasher find radial_flare_slow.ml} launch_particles}"
      "   {{$rb2_smasher find radial_flare.ml} launch_particles}"
      "   {{$rb2_smasher find broken_glass_squares.ml} launch_particles}}}"
      " {{$rb2_smasher find radial_shockwave_subtract.ml} launch_particles}"
      " {{$rb2_smasher find radial_shockwave.ml} launch_particles}"
      " {{$rb2_smasher find hit_anims.grp} animate (range 0 10)}"
      " {$react animate (range 0 8)}}");
  // Deluxe's modifiers have effects of their own.
  static const uint32_t modified = Parse(ctx, base,
      "{&& {exists modifier_mgr} {|| {modifier_mgr is_modifier_active mod_noflames}"
      " {modifier_mgr is_modifier_active mod_flashbang}}}");
  const uint32_t directory = Load32(base, smasher + 8);
  if (smasher_variable == 0 || bonus_variable == 0 || script == 0 || modified == 0 || directory == 0) return false;
  if (Call(ctx, base, sub_82659340, directory, MakeSymbol(ctx, base, "smasher_cymbals_react.tnm")) == 0) return false;
  const uint32_t result = ctx.r1.u32 - 0x100;
  Call(ctx, base, sub_8264FFF0, result, Load32(base, Load32(base, modified)));
  if (Load32(base, result) != 0) return false;
  uint32_t node = Load32(base, Load32(base, smasher_variable));
  Store32(base, node, directory + Load32(base, Load32(base, directory + 4) + 4) + 4);  // as sub_82A23338 does
  Store32(base, node + 4, 4);
  node = Load32(base, Load32(base, bonus_variable));
  Store32(base, node, bonus);
  Store32(base, node + 4, 0);
  Call(ctx, base, sub_8264FFF0, result, Load32(base, Load32(base, script)));
  return true;
}

}  // namespace

namespace rb2 {

void NoteSongFileOpened(std::string_view name) {
  if (!name.ends_with(".mid") && !name.ends_with(".MID")) return;
  name.remove_suffix(4);
  if (const size_t slash = name.find_last_of("\\/:"); slash != std::string_view::npos) name.remove_prefix(slash + 1);
  std::lock_guard lock(g_song_mutex);
  g_song_file = name;
}

}  // namespace rb2

// SongData: a song's file has been read; its lists are completed here, then handed out.
REX_HOOK_RAW(sub_8267A430) {
  const bool pro = Get().on && rb2::ProDrumsChosen(base);
  if (Get().on) REXLOG_INFO("[pro drums] this song: {}", pro ? "pro drums" : "drums");
  g_pro = pro;
  std::string name;
  {
    std::lock_guard lock(g_song_mutex);
    name.swap(g_song_file);
  }
  g_network_song = name.starts_with("UGC_") || name.starts_with("ugc_");
  if (pro && !name.empty()) AddTomMarkers(ctx, base, ctx.r3.u32, name);
  t_loading_song = pro ? ctx.r3.u32 : 0;
  __imp__sub_8267A430(ctx, base);
  t_loading_song = 0;
}

// GameGemDB, one per difficulty: its tracks' lists completed.
REX_HOOK_RAW(sub_82694648) {
  const uint32_t gem_db = ctx.r3.u32, song = t_loading_song;
  __imp__sub_82694648(ctx, base);
  if (song == 0) return;
  const uint32_t begin = Load32(base, song + kSongDataGemDbs), end = Load32(base, song + kSongDataGemDbs + 4);
  for (uint32_t at = begin; at < end; at += 4) {
    if (Load32(base, at) == gem_db) FlipDisco(base, song, (at - begin) / 4);
  }
}

// The gems' templates for a track: r3 (+0 the track's directory, +4 its info).
REX_HOOK_RAW(sub_82A0D0B8) {
  if (Get().on && IsDrums(base, Load32(base, ctx.r3.u32 + 4))) ShapeCymbals(ctx, base, Load32(base, ctx.r3.u32));
  rb2::PrepareOpenNotes(ctx, base, ctx.r3.u32);
  __imp__sub_82A0D0B8(ctx, base);
}

// GemRep: a gem's widget placed: r3 the gem (+0 its templates, +4 the GameGem, +47 a HOPO), r4 the look, r5 the lane.
REX_HOOK_RAW(sub_82A21318) {
  rb2::PlaceTapEnds(ctx, base);
  if (rb2::PlaceOpenGem(ctx, base)) return;
  const uint32_t rep = ctx.r3.u32, templates = Load32(base, rep), gem = Load32(base, rep + 4);
  bool cymbal = false;
  if (g_pro && templates != 0 && gem != 0) {
    const uint32_t info = Load32(base, templates + 4);
    if (IsDrums(base, info)) {
      cymbal = IsCymbal(base, CurrentSong(base), Load32(base, info + 12), int32_t(Load32(base, gem + 4)),
                        LaneOf(base[gem + 12]));
    }
  }
  if (!cymbal) {
    __imp__sub_82A21318(ctx, base);
    return;
  }
  const uint8_t hopo = base[rep + 47];
  base[rep + 47] = 1;
  t_cymbal_look = true;
  __imp__sub_82A21318(ctx, base);
  t_cymbal_look = false;
  base[rep + 47] = hopo;
}

// A look's widget: r3 the templates, r4 out, r5 the lane, r6 the look ("normal", ...); returns whether there is one.
REX_HOOK_RAW(sub_82A0AF10) {
  if (rb2::OpenGemWidget(ctx, base)) return;
  if (!t_cymbal_look) {
    __imp__sub_82A0AF10(ctx, base);
    return;
  }
  const uint32_t templates = ctx.r3.u32, out = ctx.r4.u32, lane = ctx.r5.u32;
  const std::string look(Text(base, ctx.r6.u32));
  if (!look.ends_with("_hopo")) {  // no cymbal for it: the pad's
    __imp__sub_82A0AF10(ctx, base);
    return;
  }
  const uint32_t pad_look = MakeSymbol(ctx, base, look.substr(0, look.size() - 5));
  ctx.r3.u64 = templates;
  ctx.r4.u64 = out;
  ctx.r5.u64 = lane;
  ctx.r6.u64 = pad_look;
  __imp__sub_82A0AF10(ctx, base);
  if (ctx.r3.u8 == 0) return;
  const std::string widget = CymbalWidget(Text(base, Load32(base, out)));
  if (widget.empty()) return;  // the pad's widget stays in out
  const uint32_t symbol = MakeSymbol(ctx, base, widget);
  if (symbol != 0) Store32(base, out, symbol);
}

// JoypadController: a button of a pad went down (r3 the controller: +40 its pad, +48 lefty, +52 how).
REX_HOOK_RAW(sub_826971F0) {
  if (!g_pro || !Get().strict) {
    __imp__sub_826971F0(ctx, base);
    return;
  }
  const uint32_t controller = ctx.r3.u32;
  const uint32_t data = Call(ctx, base, sub_82490318, Load32(base, controller + 40));
  Report report;
  if (data != 0) report.buttons = Load32(base, data);
  report.lefty = base[controller + 48] != 0 && Load32(base, controller + 52) != 1;
  t_report = &report;
  __imp__sub_826971F0(ctx, base);
  t_report = nullptr;
}

// DrumTrackWatcherImpl: a swing (r4 the lane).
REX_HOOK_RAW(sub_82684500) {
  t_swing = true;
  __imp__sub_82684500(ctx, base);
  t_swing = false;
}

// TrackWatcherImpl: a gem is hit (r3 the watcher: +12 the gems, +68 the SongData, +76 the track; f1 the time, r5 the
// lane, r6 the gem).
REX_HOOK_RAW(sub_8268B110) {
  if (t_swing && t_report) {
    const uint32_t watcher = ctx.r3.u32;
    const int lane = ctx.r5.s32;
    if (lane >= kYellow && lane <= kGreen && Get().cymbal[lane]) {
      const Hit kind = KindOf(*t_report, lane);
      const uint32_t list = Load32(base, watcher + 12);
      const uint32_t gem = Load32(base, list + 8) + kGemSize * ctx.r6.u32;
      const bool cymbal = IsCymbal(base, Load32(base, watcher + 68), Load32(base, watcher + 76),
                                   int32_t(Load32(base, gem + 4)), lane);
      bool wrong = kind == (cymbal ? Hit::kPad : Hit::kCymbal);
      if (wrong) {
        // The Rock Band Network's songs without tom notes tell nothing apart.
        bool marked;
        TomMask(base, Load32(base, watcher + 68), Load32(base, watcher + 76), 0, marked);
        wrong = marked || !g_network_song.load(std::memory_order_relaxed);
      }
      REXLOG_DEBUG("[pro drums] lane {}: a {}'s note, a {}'s hit: {}", lane, cymbal ? "cymbal" : "pad",
                   kind == Hit::kCymbal ? "cymbal" : kind == Hit::kPad ? "pad" : "pad's or cymbal",
                   wrong ? "miss" : "hit");
      if (wrong) {
        sub_8268B278(ctx, base);
        return;
      }
    }
  }
  __imp__sub_8268B110(ctx, base);
}

// A hit is shown: r3 the smashers (+20 the track's info), r5 which gem.
REX_HOOK_RAW(sub_82A208A8) {
  if (rb2::ShowOpenHit(ctx, base)) return;
  const uint32_t info = Load32(base, ctx.r3.u32 + 20), db = Load32(base, kSongDb);
  if (!g_pro || db == 0 || !IsDrums(base, info)) {
    __imp__sub_82A208A8(ctx, base);
    return;
  }
  ShownHit hit{Load32(base, info + 12), 0, -1};
  hit.tick = Load32(base, Call(ctx, base, sub_825FAF10, db, hit.track, ctx.r5.u32) + 4);
  t_shown = &hit;
  __imp__sub_82A208A8(ctx, base);
  t_shown = nullptr;
}

// The smasher of a lane (r4).
REX_HOOK_RAW(sub_82A203D8) {
  if (t_shown) t_shown->lane = ctx.r4.s32;
  rb2::NoteSmasher(ctx.r4.s32);
  __imp__sub_82A203D8(ctx, base);
}

// A smasher (r3) is told what happened to it (r4, a Symbol).
REX_HOOK_RAW(sub_82A23338) {
  if (rb2::SkipSmasher(base, ctx.r4.u32)) return;
  if (t_shown && IsCymbal(base, CurrentSong(base), t_shown->track, int32_t(t_shown->tick), t_shown->lane)) {
    const std::string_view what = Text(base, ctx.r4.u32);
    const bool bonus = what == "hit_bonus";
    if ((bonus || what == "hit" || what == "hit_drum" || what == "hit_cymbal") &&
        ShowCymbalHit(ctx, base, ctx.r3.u32, bonus)) {
      REXLOG_DEBUG("[pro drums] lane {}: {} shown as a cymbal's", t_shown->lane, what);
      return;
    }
  }
  __imp__sub_82A23338(ctx, base);
}
