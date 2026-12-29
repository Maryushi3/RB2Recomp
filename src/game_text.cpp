// rb2 - texts in the game's one-byte letters (docs/polish-letters.md).

#include "game_text.h"

#include <algorithm>

namespace rb2 {
namespace {

// U+0100 to U+017F without their marks, for the letters no font gets.
constexpr std::string_view kPlainExtendedA =
    "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUu"
    "UuWwYyYZzZzZzs";
static_assert(kPlainExtendedA.size() == 0x80);

}  // namespace

bool GameTextFromUtf8(std::string_view text, std::string& out) {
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

}  // namespace rb2
