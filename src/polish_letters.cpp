// rb2 - Polish letters in the songs' titles, artists and albums (docs/polish-letters.md).
//
// The game's text is one byte per letter, ISO 8859-1, and its fonts are pictures with a table of 256 letters. The
// Polish letters but o with an acute are in neither. With rb2_polish_letters:
// - the text: the strings of the scripts (.dta) read as text, as a package's songs.dta is, that are UTF-8 become the
//   game's bytes (sub_8266EEA0, the scanner), the 16 Polish letters as kLetters' codes, which ISO 8859-1 leaves unused;
// - the fonts: once one is loaded (sub_8220A230, RndFont::Load), its letters are made out of its own ones (the acute of
//   e, the dot of e with a diaeresis; the ogonek and the stroke of l are drawn) and put below the others in its picture, made twice as high where there is no room. A font whose picture cannot be changed shows
//   the plain letters;
// - capitals: a text shown in capitals (or in small letters) has its Polish letters changed too (sub_82281B08);
// - the order: the song list sorts by the plain letters of the game's own table (filled by sub_824F75A8), which gets the
//   Polish ones: a song that starts with an L with a stroke is among the L's, not with those that start with a number.

#include "polish_letters.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

REXCVAR_DEFINE_BOOL(rb2_polish_letters, true, "RB2",
                    "Polish letters in the songs' texts: the songs.dta of packages may be UTF-8, and the game's fonts get "
                    "the letters they lack; false = as on the console");

REX_EXTERN(__imp__sub_8266EEA0);
REX_EXTERN(__imp__sub_8220A230);
REX_EXTERN(__imp__sub_82281B08);
REX_EXTERN(__imp__sub_824F75A8);
REX_EXTERN(sub_82644AA8);  // DxTex::LockBitmap: r4 a bitmap, r5 1 = a copy of the picture
REX_EXTERN(sub_82644D10);  // DxTex::UnlockBitmap
REX_EXTERN(sub_826454C0);  // DxTex::SyncBitmap: the texture made again from its bitmap, which is freed
REX_EXTERN(sub_82283058);  // RndBitmap::Create: width, height, row bytes, bits, order, palette, pixels (0 = its own)
REX_EXTERN(sub_822841C8);  // RndBitmap::Reset
REX_EXTERN(sub_822F1390);  // MemAlloc: size, name, alignment

namespace {

// Deluxe's executable.
constexpr uint32_t kTokenText = 0x82B7CAF0, kTokenLength = 0x82B7CAF4;  // yytext, yyleng
constexpr uint32_t kTokenString = 4;
constexpr uint32_t kDxTexVtable = 0x820D9BF4;
// 256 bytes: the letter each one is sorted as; the same with the case changed is right before it, and that is where the
// game's look-up finds the letters from 0x80 (it takes them as negative numbers).
constexpr uint32_t kPlainForSort = 0x82B57770;
constexpr uint32_t kPlainOtherCase = kPlainForSort - 256;

constexpr uint32_t kFontMat = 48, kFontOwner = 60, kFontLetters = 64, kFontCell = 4204;  // the cell, as the picture's part
constexpr uint32_t kLetterSize = 16;  // +0, +4 the place in the picture, +8 the width, +12 the advance, in cells
constexpr uint32_t kMatTexture = 156, kMatSize = 400;
constexpr uint32_t kTexBitmap = 40, kTexType = 72, kTexWidth = 76, kTexHeight = 80, kTexPath = 104, kTexObject = 124;
constexpr uint32_t kBitmapSize = 28, kBitmapNext = 24;  // u16 width, height, row bytes; u8 bits; +8 order, +12 pixels
constexpr uint32_t kOrderDxt5 = 24;
constexpr uint32_t kTextCaps = 252;  // RndText: 1 small letters, 2 capitals

enum class Mark { kAcute, kDot, kOgonek, kStroke };
struct Letter {
  uint16_t unicode;
  uint8_t code;
  char plain;
  Mark mark;
};
// The small letters, then their capitals in the same order. The codes keep clear of the quotes and dashes of
// Windows-1252, which some fonts have.
constexpr std::array<Letter, 16> kLetters = {{{0x105, 0x81, 'a', Mark::kOgonek},
                                              {0x107, 0x82, 'c', Mark::kAcute},
                                              {0x119, 0x83, 'e', Mark::kOgonek},
                                              {0x142, 0x84, 'l', Mark::kStroke},
                                              {0x144, 0x86, 'n', Mark::kAcute},
                                              {0x15B, 0x87, 's', Mark::kAcute},
                                              {0x17A, 0x88, 'z', Mark::kAcute},
                                              {0x17C, 0x89, 'z', Mark::kDot},
                                              {0x104, 0x8A, 'A', Mark::kOgonek},
                                              {0x106, 0x8B, 'C', Mark::kAcute},
                                              {0x118, 0x8C, 'E', Mark::kOgonek},
                                              {0x141, 0x8D, 'L', Mark::kStroke},
                                              {0x143, 0x8E, 'N', Mark::kAcute},
                                              {0x15A, 0x8F, 'S', Mark::kAcute},
                                              {0x179, 0x90, 'Z', Mark::kAcute},
                                              {0x17B, 0x9D, 'Z', Mark::kDot}}};
constexpr size_t kPairs = 8;

uint32_t Load32(const uint8_t* base, uint32_t address) {
  uint32_t value;
  std::memcpy(&value, base + address, sizeof(value));
  return __builtin_bswap32(value);
}
void Store32(uint8_t* base, uint32_t address, uint32_t value) {
  value = __builtin_bswap32(value);
  std::memcpy(base + address, &value, sizeof(value));
}
uint32_t Load16(const uint8_t* base, uint32_t address) { return uint32_t(base[address]) << 8 | base[address + 1]; }
float LoadFloat(const uint8_t* base, uint32_t address) {
  const uint32_t bits = Load32(base, address);
  float value;
  std::memcpy(&value, &bits, sizeof(value));
  return value;
}
void StoreFloat(uint8_t* base, uint32_t address, float value) {
  uint32_t bits;
  std::memcpy(&bits, &value, sizeof(bits));
  Store32(base, address, bits);
}

// Calls a function of the game's on a frame of its own, whose words from +84 are `stack` (its ninth argument on).
template <typename Function>
uint32_t Call(PPCContext& ctx, uint8_t* base, Function function, std::array<uint32_t, 8> r3_to_r10, uint32_t stack = 0) {
  PPCContext saved = ctx;
  ctx.r1.u64 = ctx.r1.u32 - 0x200;
  Store32(base, ctx.r1.u32, saved.r1.u32);
  Store32(base, ctx.r1.u32 + 84, stack);
  ctx.r3.u64 = r3_to_r10[0];
  ctx.r4.u64 = r3_to_r10[1];
  ctx.r5.u64 = r3_to_r10[2];
  ctx.r6.u64 = r3_to_r10[3];
  ctx.r7.u64 = r3_to_r10[4];
  ctx.r8.u64 = r3_to_r10[5];
  ctx.r9.u64 = r3_to_r10[6];
  ctx.r10.u64 = r3_to_r10[7];
  function(ctx, base);
  const uint32_t result = ctx.r3.u32;
  ctx = saved;
  return result;
}

// --- The text ---

// U+0100 to U+017F without their marks, for the letters no font gets.
constexpr std::string_view kPlainExtendedA =
    "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUu"
    "UuWwYyYZzZzZzs";
static_assert(kPlainExtendedA.size() == 0x80);

// A string of UTF-8 as the game's text, never longer; false (and nothing else) if it is not UTF-8 or only ASCII.
bool FromUtf8(std::string_view text, std::string& out) {
  out.clear();
  bool any = false;
  for (size_t i = 0; i < text.size();) {
    const uint8_t lead = uint8_t(text[i]);
    if (lead < 0x80) {
      out += char(lead);
      ++i;
      continue;
    }
    const size_t length = lead >= 0xF0 && lead < 0xF5 ? 4 : lead >= 0xE0 ? 3 : 2;
    if (lead < 0xC2 || lead > 0xF4 || i + length > text.size()) return false;
    uint32_t c = lead & (0xFF >> (length + 1));
    for (size_t k = 1; k < length; ++k) {
      const uint8_t next = uint8_t(text[i + k]);
      if ((next & 0xC0) != 0x80) return false;
      c = c << 6 | (next & 0x3F);
    }
    i += length;
    any = true;
    const auto letter = std::find_if(kLetters.begin(), kLetters.end(), [&](const Letter& l) { return l.unicode == c; });
    if (letter != kLetters.end()) {
      out += char(letter->code);
    } else if (c == 0xA0) {
      out += ' ';
    } else if (c > 0xA0 && c < 0x100) {
      out += char(c);
    } else if (c >= 0x100 && c < 0x180) {
      out += kPlainExtendedA[c - 0x100];
    } else if (c >= 0x2010 && c <= 0x2015) {
      out += '-';
    } else if (c >= 0x2018 && c <= 0x201B) {
      out += '\'';
    } else if (c >= 0x201C && c <= 0x201F) {
      out += "\\q";  // the scripts' quote within a string
    } else if (c == 0x2026) {
      out += "...";
    } else if (c != 0xFEFF) {
      out += '?';
    }
  }
  return any;
}

// The bytes of Windows-1252 that are not ISO 8859-1's, as plain letters: some are the Polish letters' codes here.
constexpr std::string_view kPlainWindows = "E?,f,.||^%S<O?Z??''''*--~ts>o?zY";
static_assert(kPlainWindows.size() == 0x20);

// --- The fonts' pictures ---

struct Pixel {
  uint8_t r, g, b, a;
};
struct Picture {
  int width = 0, height = 0;
  std::vector<Pixel> pixels;
  Picture() = default;
  Picture(int w, int h) : width(w), height(h), pixels(size_t(w) * size_t(h), Pixel{255, 255, 255, 0}) {}
  Pixel& At(int x, int y) { return pixels[size_t(y) * size_t(width) + size_t(x)]; }
  const Pixel& At(int x, int y) const { return pixels[size_t(y) * size_t(width) + size_t(x)]; }
  int Alpha(int x, int y) const { return x < 0 || y < 0 || x >= width || y >= height ? 0 : At(x, y).a; }
};

// A block of DXT5 as the console stores it: every 16 bits big-endian.
void DecodeBlock(const uint8_t* block, Pixel (&out)[16]) {
  uint8_t b[16];
  for (int i = 0; i < 16; ++i) b[i] = block[i ^ 1];
  int alpha[8] = {b[0], b[1]};
  for (int i = 1; i < 7; ++i) {
    if (alpha[0] > alpha[1]) {
      alpha[i + 1] = ((7 - i) * alpha[0] + i * alpha[1]) / 7;
    } else {
      alpha[i + 1] = i < 5 ? ((5 - i) * alpha[0] + i * alpha[1]) / 5 : i == 5 ? 0 : 255;
    }
  }
  uint64_t alphas = 0;
  for (int i = 0; i < 6; ++i) alphas |= uint64_t(b[2 + i]) << (8 * i);
  const uint32_t c[2] = {uint32_t(b[8] | b[9] << 8), uint32_t(b[10] | b[11] << 8)};
  int color[4][3];
  for (int i = 0; i < 2; ++i) {
    color[i][0] = int(c[i] >> 11) * 255 / 31;
    color[i][1] = int(c[i] >> 5 & 63) * 255 / 63;
    color[i][2] = int(c[i] & 31) * 255 / 31;
  }
  for (int k = 0; k < 3; ++k) {
    color[2][k] = (2 * color[0][k] + color[1][k]) / 3;
    color[3][k] = (color[0][k] + 2 * color[1][k]) / 3;
  }
  const uint32_t indexes = uint32_t(b[12]) | uint32_t(b[13]) << 8 | uint32_t(b[14]) << 16 | uint32_t(b[15]) << 24;
  for (int i = 0; i < 16; ++i) {
    const int* p = color[indexes >> (2 * i) & 3];
    out[i] = {uint8_t(p[0]), uint8_t(p[1]), uint8_t(p[2]), uint8_t(alpha[alphas >> (3 * i) & 7])};
  }
}

void EncodeBlock(const Pixel (&in)[16], uint8_t* block) {
  uint8_t b[16] = {};
  int low = 255, high = 0, dark = 0, bright = 0;
  auto light = [&](int i) { return in[i].r + 2 * in[i].g + in[i].b; };
  for (int i = 0; i < 16; ++i) {
    low = std::min<int>(low, in[i].a);
    high = std::max<int>(high, in[i].a);
    if (light(i) < light(dark)) dark = i;
    if (light(i) > light(bright)) bright = i;
  }
  b[0] = uint8_t(high);
  b[1] = uint8_t(low);
  if (high > low) {
    uint64_t alphas = 0;
    for (int i = 0; i < 16; ++i) {
      const int step = ((high - in[i].a) * 14 + (high - low)) / (2 * (high - low));  // 0 the highest to 7 the lowest
      alphas |= uint64_t(step == 0 ? 0 : step == 7 ? 1 : step + 1) << (3 * i);
    }
    for (int i = 0; i < 6; ++i) b[2 + i] = uint8_t(alphas >> (8 * i));
  }
  auto pack = [](const Pixel& p) {
    return uint32_t((p.r * 31 + 127) / 255) << 11 | uint32_t((p.g * 63 + 127) / 255) << 5 | uint32_t((p.b * 31 + 127) / 255);
  };
  uint32_t c0 = pack(in[bright]), c1 = pack(in[dark]), indexes = 0;
  if (c0 != c1) {
    const int top = light(bright), range = std::max(1, light(bright) - light(dark));
    constexpr uint32_t kStep[4] = {0, 2, 3, 1};
    for (int i = 0; i < 16; ++i) indexes |= kStep[std::clamp(((top - light(i)) * 6 + range) / (2 * range), 0, 3)] << (2 * i);
    if (c0 < c1) {
      std::swap(c0, c1);
      indexes ^= 0x55555555;
    }
  }
  b[8] = uint8_t(c0);
  b[9] = uint8_t(c0 >> 8);
  b[10] = uint8_t(c1);
  b[11] = uint8_t(c1 >> 8);
  for (int i = 0; i < 4; ++i) b[12 + i] = uint8_t(indexes >> (8 * i));
  for (int i = 0; i < 16; ++i) block[i] = b[i ^ 1];
}

Picture Decode(const uint8_t* data, int width, int height) {
  Picture picture(width, height);
  for (int y = 0; y < height; y += 4) {
    for (int x = 0; x < width; x += 4) {
      Pixel block[16];
      DecodeBlock(data + (y / 4 * (width / 4) + x / 4) * 16, block);
      for (int i = 0; i < 16; ++i) picture.At(x + i % 4, y + i / 4) = block[i];
    }
  }
  return picture;
}

// The rows of blocks from `from_y` on.
void Encode(const Picture& picture, int from_y, uint8_t* data) {
  for (int y = from_y; y < picture.height; y += 4) {
    for (int x = 0; x < picture.width; x += 4) {
      Pixel block[16];
      for (int i = 0; i < 16; ++i) block[i] = picture.At(x + i % 4, y + i / 4);
      EncodeBlock(block, data + (y / 4 * (picture.width / 4) + x / 4) * 16);
    }
  }
}

Picture Half(const Picture& from) {
  Picture to(from.width / 2, from.height / 2);
  for (int y = 0; y < to.height; ++y) {
    for (int x = 0; x < to.width; ++x) {
      const Pixel p[4] = {from.At(2 * x, 2 * y), from.At(2 * x + 1, 2 * y), from.At(2 * x, 2 * y + 1),
                          from.At(2 * x + 1, 2 * y + 1)};
      int sum[4] = {};
      for (const Pixel& q : p) {
        sum[0] += q.r;
        sum[1] += q.g;
        sum[2] += q.b;
        sum[3] += q.a;
      }
      to.At(x, y) = {uint8_t(sum[0] / 4), uint8_t(sum[1] / 4), uint8_t(sum[2] / 4), uint8_t(sum[3] / 4)};
    }
  }
  return to;
}

// --- The letters ---

constexpr int kInk = 64;  // the alpha from which a pixel is part of a letter
constexpr int kApart = 3;  // pixels between two letters in the picture

struct Box {
  int left, top, right, bottom;  // right and bottom one past
  bool empty() const { return right <= left || bottom <= top; }
  float middle() const { return 0.5f * float(left + right); }
  int width() const { return right - left; }
};

Box InkIn(const Picture& p, int from_y, int to_y) {
  Box box{p.width, to_y, 0, from_y};
  for (int y = std::max(0, from_y); y < std::min(p.height, to_y); ++y) {
    for (int x = 0; x < p.width; ++x) {
      if (p.At(x, y).a < kInk) continue;
      box.left = std::min(box.left, x);
      box.right = std::max(box.right, x + 1);
      box.top = std::min(box.top, y);
      box.bottom = std::max(box.bottom, y + 1);
    }
  }
  return box;
}

struct Glyph {
  Picture picture;
  int wider = 0;  // what the advance gains, in pixels
};

// The part of `from` in `box`, over `to` with its left top at x, y.
void Put(Picture& to, const Picture& from, const Box& box, int x, int y) {
  for (int j = 0; j < box.bottom - box.top; ++j) {
    for (int i = 0; i < box.width(); ++i) {
      const int tx = x + i, ty = y + j;
      if (tx < 0 || ty < 0 || tx >= to.width || ty >= to.height) continue;
      const Pixel& p = from.At(box.left + i, box.top + j);
      if (p.a > to.At(tx, ty).a) to.At(tx, ty) = p;
    }
  }
}

// `letter` with room on its sides.
Picture Padded(const Picture& letter, int left, int right) {
  Picture wide(letter.width + left + right, letter.height);
  for (int y = 0; y < letter.height; ++y) {
    for (int x = 0; x < letter.width; ++x) wide.At(x + left, y) = letter.At(x, y);
  }
  return wide;
}

// One letter made: `plain` its letter, `marked` the font's letter with the mark and `bare` that one without it.
// `thick` is the font's stem.
bool Make(Mark mark, const Picture& plain, const Picture& marked, const Picture& bare, float thick, Glyph& out) {
  const Box ink = InkIn(plain, 0, plain.height);
  if (ink.empty()) return false;
  if (mark == Mark::kStroke) {
    // The stem is what the letter is halfway up.
    const int half = (ink.top + ink.bottom) / 2;
    const Box stem = InkIn(plain, half, half + 1);
    if (stem.empty()) return false;
    const float reach = std::max(2.0f, thick * 1.15f), high = std::max(1.5f, thick * 0.8f);
    const int pad = std::max(0, int(std::ceil(reach - stem.middle())) + 1);
    const int pad_right = std::max(0, int(std::ceil(stem.middle() + reach - float(plain.width))) + 1);
    out.picture = Padded(plain, pad, pad_right);
    out.wider = pad + pad_right;
    Pixel color = plain.At(stem.left + stem.width() / 2, half);
    const float cx = stem.middle() + float(pad), cy = float(ink.top) + 0.5f * float(ink.bottom - ink.top);
    for (int y = 0; y < out.picture.height; ++y) {
      for (int x = 0; x < out.picture.width; ++x) {
        const float dx = float(x) + 0.5f - cx, dy = float(y) + 0.5f - (cy - 0.6f * dx);
        const float across = std::clamp(reach - std::fabs(dx) + 0.5f, 0.0f, 1.0f);
        const float along = std::clamp(0.5f * high - std::fabs(dy) + 0.5f, 0.0f, 1.0f);
        color.a = uint8_t(255.0f * across * along);
        if (color.a > out.picture.At(x, y).a) out.picture.At(x, y) = color;
      }
    }
    return true;
  }
  const Box bare_ink = InkIn(bare, 0, bare.height);
  if (bare_ink.empty()) return false;
  if (mark == Mark::kOgonek) {
    // A tail from the letter's foot on the right, down to the left and back, as deep as the cedilla.
    const int foot = std::max(1, (ink.bottom - ink.top) / 14);
    const Box last = InkIn(plain, ink.bottom - foot, ink.bottom);
    const float deep = float(InkIn(marked, 0, marked.height).bottom - bare_ink.bottom);
    if (last.empty() || deep < 2.0f) return false;
    const float half = std::clamp(0.3f * thick, 0.75f, 0.25f * deep + 0.5f);
    const float x0 = float(last.right) - half - 0.5f, y0 = float(ink.bottom) - half - 0.5f;
    const float low = float(ink.bottom) + deep - half;
    const float px[4] = {x0, x0 - 0.75f * deep, x0 - 0.8f * deep, x0 + 0.2f * deep};
    const float py[4] = {y0, y0 + 0.45f * (low - y0), low + 0.12f * deep, low - 0.05f * deep};
    const int pad_right = std::max(0, int(std::ceil(px[3] + half)) + 1 - plain.width);
    out.picture = Padded(plain, 0, pad_right);
    out.wider = 0;
    Pixel color = plain.At(ink.left, ink.top);
    for (const Pixel& p : plain.pixels) {
      if (p.a > color.a) color = p;
    }
    for (int y = std::max(0, int(y0) - 1); y < plain.height; ++y) {
      for (int x = 0; x < out.picture.width; ++x) {
        float cover = 0.0f;
        for (int step = 0; step <= 24; ++step) {
          const float t = float(step) / 24.0f, s = 1.0f - t;
          const float w[4] = {s * s * s, 3 * s * s * t, 3 * s * t * t, t * t * t};
          const float cx = w[0] * px[0] + w[1] * px[1] + w[2] * px[2] + w[3] * px[3];
          const float cy = w[0] * py[0] + w[1] * py[1] + w[2] * py[2] + w[3] * py[3];
          cover = std::max(cover, half + 0.5f - std::hypot(float(x) + 0.5f - cx, float(y) + 0.5f - cy));
        }
        color.a = uint8_t(255.0f * std::clamp(cover, 0.0f, 1.0f));
        if (color.a > out.picture.At(x, y).a) out.picture.At(x, y) = color;
      }
    }
    return true;
  }
  Box from;
  float at;  // where the mark's middle goes
  {
    const Box whole = InkIn(marked, 0, marked.height);
    if (whole.empty()) return false;
    int end = whole.top;  // the first row without ink below the mark, or where the letter begins
    while (end < whole.bottom && !InkIn(marked, end, end + 1).empty()) ++end;
    if (end >= whole.bottom) end = bare_ink.top;
    if (end <= whole.top) return false;
    from = InkIn(marked, whole.top, end);
    if (mark == Mark::kDot) {
      int x = from.left;
      while (x < from.right) {
        bool ink_here = false;
        for (int y = from.top; y < from.bottom; ++y) ink_here |= marked.At(x, y).a >= kInk;
        if (!ink_here) break;
        ++x;
      }
      from.right = x;  // the left one of the two dots
      at = ink.middle();
    } else {
      at = ink.middle() + from.middle() - bare_ink.middle();
    }
    // The soft edges too.
    from.top = std::max(0, from.top - 1);
    if (from.bottom < end) ++from.bottom;
  }
  from.left = std::max(0, from.left - 1);
  from.right = std::min(marked.width, from.right + 1);
  const int x = int(std::lround(at - 0.5f * float(from.width())));
  const int pad = std::max(0, -x), pad_right = std::max(0, x + from.width() - plain.width);
  out.picture = Padded(plain, pad, pad_right);
  out.wider = 0;
  Put(out.picture, marked, from, x + pad, from.top);
  return true;
}

// What a font's picture got, for the other fonts with the same one: in pixels.
struct Placed {
  int x = 0, y = 0, width = 0, wider = 0;
};
struct Sheet {
  uint32_t object = 0;  // the texture's, to know that the address is still the same picture
  int old_height = 0, height = 0;
  std::array<Placed, kLetters.size()> letters;
};
std::map<uint32_t, Sheet> g_sheets;

struct Cell {
  float width, height;  // in pixels
};

bool HasLetter(const uint8_t* base, uint32_t font, uint8_t code) {
  return LoadFloat(base, font + kFontLetters + kLetterSize * code + 8) > 0.0f;
}

Picture LetterOf(const uint8_t* base, uint32_t font, const Picture& sheet, const Cell& cell, uint8_t code) {
  const uint32_t entry = font + kFontLetters + kLetterSize * code;
  const int x = int(std::lround(LoadFloat(base, entry) * float(sheet.width)));
  const int y = int(std::lround(LoadFloat(base, entry + 4) * float(sheet.height)));
  const int width = int(std::lround(LoadFloat(base, entry + 8) * cell.width));
  Picture letter(std::max(0, width), int(std::ceil(cell.height)));
  for (int j = 0; j < letter.height; ++j) {
    for (int i = 0; i < letter.width; ++i) {
      if (x + i >= 0 && x + i < sheet.width && y + j >= 0 && y + j < sheet.height) letter.At(i, j) = sheet.At(x + i, y + j);
    }
  }
  return letter;
}

// The plain letter a Polish one is made of; the capital in a font without small letters; 0 = none.
uint8_t PlainOf(const uint8_t* base, uint32_t font, size_t index) {
  if (HasLetter(base, font, uint8_t(kLetters[index].plain))) return uint8_t(kLetters[index].plain);
  if (index < kPairs && HasLetter(base, font, uint8_t(kLetters[index + kPairs].plain))) {
    return uint8_t(kLetters[index + kPairs].plain);
  }
  return 0;
}

// The picture of `font` with the letters added, and the game's texture made again from it.
bool AddToPicture(PPCContext& ctx, uint8_t* base, uint32_t font, uint32_t texture, Sheet& sheet) {
  const uint32_t bitmap = ctx.r1.u32 - 0x100;  // below the caller's frame, and above Call's
  std::memset(base + bitmap, 0, kBitmapSize);
  Call(ctx, base, sub_82644AA8, {texture, bitmap, 1});
  const int width = int(Load16(base, bitmap)), height = int(Load16(base, bitmap + 2));
  const uint32_t order = Load32(base, bitmap + 8), pixels = Load32(base, bitmap + 12);
  const bool usable = pixels != 0 && order == kOrderDxt5 && base[bitmap + 6] == 8 && width >= 64 && height >= 64 &&
                      width % 64 == 0 && height % 64 == 0 && width <= 2048 && height <= 1024 &&
                      int(Load16(base, bitmap + 4)) == width;
  std::vector<uint8_t> data;
  if (usable) data.assign(base + pixels, base + pixels + size_t(width) * size_t(height));
  Call(ctx, base, sub_82644D10, {texture});
  Call(ctx, base, sub_822841C8, {bitmap});
  if (!usable) return false;

  Picture picture = Decode(data.data(), width, height);
  const Cell cell{LoadFloat(base, font + kFontCell) * float(width), LoadFloat(base, font + kFontCell + 4) * float(height)};
  if (cell.width < 4 || cell.height < 8 || cell.height > float(height) / 2) return false;
  const Picture upright = LetterOf(base, font, picture, cell, HasLetter(base, font, 'l') ? 'l' : 'L');
  const float thick = float(InkIn(upright, upright.height / 2, upright.height / 2 + 1).width());
  if (thick < 1.0f || !HasLetter(base, font, 'L')) return false;
  std::array<Glyph, kLetters.size()> glyphs;
  for (size_t i = 0; i < kLetters.size(); ++i) {
    const uint8_t plain = PlainOf(base, font, i);
    if (plain == 0) return false;
    const bool capital = plain < 'a';
    uint8_t marked = 0, bare = 0;
    switch (kLetters[i].mark) {
      case Mark::kAcute: marked = capital ? 0xC9 : 0xE9; bare = capital ? 'E' : 'e'; break;
      case Mark::kDot: marked = capital ? 0xCB : 0xEB; bare = capital ? 'E' : 'e'; break;
      case Mark::kOgonek: marked = capital ? 0xC7 : 0xE7; bare = capital ? 'C' : 'c'; break;
      case Mark::kStroke: marked = bare = plain; break;
    }
    if (!HasLetter(base, font, marked) || !HasLetter(base, font, bare)) return false;
    if (!Make(kLetters[i].mark, LetterOf(base, font, picture, cell, plain), LetterOf(base, font, picture, cell, marked),
              LetterOf(base, font, picture, cell, bare), thick, glyphs[i])) {
      return false;
    }
  }

  // Their places, in rows below what the picture has.
  int used = height;
  while (used > 0) {
    int row = 0;
    for (int x = 0; x < width; ++x) row = std::max<int>(row, picture.At(x, used - 1).a);
    if (row > 8) break;
    --used;
  }
  const int first = (used + kApart + 3) & ~3, row_height = int(std::ceil(cell.height)) + kApart;
  auto place = [&](int y) {
    int x = 1;
    for (size_t i = 0; i < glyphs.size(); ++i) {
      if (x + glyphs[i].picture.width + 1 > width) {
        x = 1;
        y += row_height;
      }
      sheet.letters[i] = {x, y, glyphs[i].picture.width, glyphs[i].wider};
      x += glyphs[i].picture.width + kApart;
    }
    return y + row_height;
  };
  // A letter's cell starts above its ink, over the row before it: there it may be empty already.
  int new_height = height, changed_from = first;
  if (place(first) > height) {
    new_height = 2 * height;
    changed_from = height;
    if (place(height + 4) > new_height) return false;
  }
  if (new_height != height) {
    picture.pixels.resize(size_t(width) * size_t(new_height), Pixel{255, 255, 255, 0});
    picture.height = new_height;
    data.resize(size_t(width) * size_t(new_height));
  }
  for (size_t i = 0; i < glyphs.size(); ++i) {
    const Picture& glyph = glyphs[i].picture;
    Put(picture, glyph, {0, 0, glyph.width, glyph.height}, sheet.letters[i].x, sheet.letters[i].y);
  }
  Encode(picture, changed_from, data.data());

  // The texture's bitmap, with its smaller ones unless the font has none, as its file's name says.
  const uint32_t path = Load32(base, texture + kTexPath);
  const std::string_view name(path ? reinterpret_cast<const char*>(base + path) : "",
                              path ? strnlen(reinterpret_cast<const char*>(base + path), 128) : 0);
  const int smaller = name.find("nomip") != std::string_view::npos ? 0 : 4;
  uint32_t at = texture + kTexBitmap;
  for (int level = 0;; ++level) {
    Call(ctx, base, sub_82283058, {at, uint32_t(picture.width), uint32_t(picture.height), 0, 8, kOrderDxt5, 0, 0});
    const uint32_t to = Load32(base, at + 12);
    if (to == 0) return false;
    if (level == 0) {
      std::memcpy(base + to, data.data(), data.size());
    } else {
      Encode(picture, 0, base + to);
    }
    if (level == smaller || picture.width < 32 || picture.height < 32) break;
    const uint32_t next = Call(ctx, base, sub_822F1390, {kBitmapSize, path, 0});
    if (next == 0) break;
    std::memset(base + next, 0, kBitmapSize);
    Call(ctx, base, sub_822841C8, {next});
    Store32(base, at + kBitmapNext, next);
    at = next;
    picture = Half(picture);
  }
  Store32(base, texture + kTexHeight, uint32_t(new_height));
  Call(ctx, base, sub_826454C0, {texture});
  sheet.object = Load32(base, texture + kTexObject);
  sheet.old_height = height;
  sheet.height = new_height;
  REXLOG_INFO("[polish letters] added to {} ({}x{}{})", name, width, height,
              new_height != height ? ", now twice as high" : "");
  return true;
}

// The material has other pictures of the letters (their relief): the picture cannot grow without them.
bool HasOtherPictures(const uint8_t* base, uint32_t material, uint32_t texture) {
  for (uint32_t at = kFontMat - 8; at < kMatSize; at += 4) {
    const uint32_t value = Load32(base, material + at);
    if (value == texture || value < 0x40000000 || value >= 0x82000000 || value % 4 != 0) continue;
    if (at >= kMatTexture && at < kMatTexture + 100 && Load32(base, value) == kDxTexVtable) return true;
  }
  return false;
}

void AddLetters(PPCContext& ctx, uint8_t* base, uint32_t font) {
  if (Load32(base, font + kFontOwner) != font || PlainOf(base, font, 0) == 0 || PlainOf(base, font, kPairs) == 0) return;
  const uint32_t material = Load32(base, font + kFontMat);
  const uint32_t texture = material ? Load32(base, material + kMatTexture) : 0;
  Sheet* sheet = nullptr;
  if (texture != 0 && Load32(base, texture) == kDxTexVtable && Load32(base, texture + kTexObject) != 0) {
    const auto known = g_sheets.find(texture);
    if (known != g_sheets.end() && known->second.object == Load32(base, texture + kTexObject) &&
        known->second.height == int(Load32(base, texture + kTexHeight))) {
      sheet = &known->second;
    } else if (Load32(base, texture + kTexType) == 1 && !HasOtherPictures(base, material, texture)) {
      Sheet added;
      if (AddToPicture(ctx, base, font, texture, added)) sheet = &(g_sheets[texture] = added);
    }
  }
  const float cell_width = sheet ? LoadFloat(base, font + kFontCell) * float(Load32(base, texture + kTexWidth)) : 0.0f;
  if (sheet && sheet->height != sheet->old_height) {
    const float part = float(sheet->old_height) / float(sheet->height);
    for (uint32_t code = 0; code < 256; ++code) {
      const uint32_t y = font + kFontLetters + kLetterSize * code + 4;
      StoreFloat(base, y, LoadFloat(base, y) * part);
    }
    StoreFloat(base, font + kFontCell + 4, LoadFloat(base, font + kFontCell + 4) * part);
  }
  for (size_t i = 0; i < kLetters.size(); ++i) {
    const uint8_t plain = PlainOf(base, font, i);
    if (plain == 0) continue;
    const uint32_t from = font + kFontLetters + kLetterSize * plain;
    const uint32_t to = font + kFontLetters + kLetterSize * kLetters[i].code;
    std::memcpy(base + to, base + from, kLetterSize);
    if (!sheet || cell_width <= 0.0f) continue;
    const Placed& placed = sheet->letters[i];
    StoreFloat(base, to, float(placed.x) / float(Load32(base, texture + kTexWidth)));
    StoreFloat(base, to + 4, float(placed.y) / float(sheet->height));
    StoreFloat(base, to + 8, float(placed.width) / cell_width);
    StoreFloat(base, to + 12, LoadFloat(base, from + 12) + float(placed.wider) / cell_width);
  }
}

}  // namespace

// The scripts' scanner: a string's text, with its quotes, is in its buffer.
REX_HOOK_RAW(sub_8266EEA0) {
  __imp__sub_8266EEA0(ctx, base);
  if (ctx.r3.u32 != kTokenString || !REXCVAR_GET(rb2_polish_letters)) return;
  const uint32_t token = Load32(base, kTokenText), length = Load32(base, kTokenLength);
  if (token == 0 || length < 3 || length > 0x10000) return;
  char* text = reinterpret_cast<char*>(base + token + 1);
  const size_t size = length - 2;
  if (std::none_of(text, text + size, [](char c) { return uint8_t(c) >= 0x80; })) return;
  std::string own;
  if (!FromUtf8({text, size}, own)) {
    for (size_t i = 0; i < size; ++i) {
      const uint8_t c = uint8_t(text[i]);
      if (c >= 0x80 && c < 0xA0) text[i] = kPlainWindows[c - 0x80];
    }
    return;
  }
  if (own.size() > size) return;
  std::memcpy(text, own.data(), own.size());
  text[own.size()] = '"';
  Store32(base, kTokenLength, uint32_t(own.size() + 2));
}

REX_HOOK_RAW(sub_8220A230) {
  const uint32_t font = ctx.r3.u32;
  __imp__sub_8220A230(ctx, base);
  if (REXCVAR_GET(rb2_polish_letters)) AddLetters(ctx, base, font);
}

REX_HOOK_RAW(sub_824F75A8) {
  __imp__sub_824F75A8(ctx, base);
  if (!REXCVAR_GET(rb2_polish_letters)) return;
  for (const Letter& letter : kLetters) {
    base[kPlainForSort + letter.code] = uint8_t(letter.plain);
    base[kPlainOtherCase + letter.code] = base[kPlainOtherCase + uint8_t(letter.plain)];
  }
}

// RndText's text set: r3 the text object, r4 the text, which it copies and then changes to capitals or small letters.
REX_HOOK_RAW(sub_82281B08) {
  const uint32_t caps = Load32(base, ctx.r3.u32 + kTextCaps), text = ctx.r4.u32;
  if ((caps == 1 || caps == 2) && text != 0 && REXCVAR_GET(rb2_polish_letters)) {
    constexpr size_t kLongest = 0x400;
    const uint8_t* from = base + text;
    const size_t size = strnlen(reinterpret_cast<const char*>(from), kLongest);
    if (size < kLongest && std::any_of(from, from + size, [](uint8_t c) { return c >= 0x80 && c < 0xA0; })) {
      const PPCContext saved = ctx;
      ctx.r1.u64 = saved.r1.u32 - 0x500;
      Store32(base, ctx.r1.u32, saved.r1.u32);
      uint8_t* to = base + ctx.r1.u32 + 0x80;
      std::memcpy(to, from, size);
      to[size] = 0;
      const size_t is = caps == 2 ? 0 : kPairs, becomes = caps == 2 ? kPairs : 0;
      for (size_t i = 0; i < size; ++i) {
        for (size_t k = 0; k < kPairs; ++k) {
          if (to[i] == kLetters[is + k].code) {
            to[i] = kLetters[becomes + k].code;
            break;
          }
        }
      }
      ctx.r4.u64 = ctx.r1.u32 + 0x80;
      __imp__sub_82281B08(ctx, base);
      ctx.r1 = saved.r1;
      return;
    }
  }
  __imp__sub_82281B08(ctx, base);
}

namespace rb2 {

std::string Utf8ToGameText(std::string_view utf8, bool script) {
  std::string out;
  if (!FromUtf8(utf8, out)) return std::string(utf8);
  if (!REXCVAR_GET(rb2_polish_letters)) {
    for (char& c : out) {
      const auto letter = std::find_if(kLetters.begin(), kLetters.end(), [&](const Letter& l) { return char(l.code) == c; });
      if (letter != kLetters.end()) c = letter->plain;
    }
  }
  for (size_t at = 0; !script && (at = out.find("\\q", at)) != std::string::npos;) out.replace(at, 2, "\"");
  return out;
}

std::string GameTextToUtf8(std::string_view text) {
  std::string out;
  for (const char c : text) {
    uint32_t code = uint8_t(c);
    const auto letter = std::find_if(kLetters.begin(), kLetters.end(), [&](const Letter& l) { return l.code == code; });
    if (letter != kLetters.end()) {
      code = letter->unicode;
    } else if (code >= 0x80 && code < 0xA0) {
      code = uint8_t(kPlainWindows[code - 0x80]);
    }
    if (code < 0x80) {
      out += char(code);
    } else {
      out += char(0xC0 | code >> 6);
      out += char(0x80 | (code & 0x3F));
    }
  }
  return out;
}

}  // namespace rb2
