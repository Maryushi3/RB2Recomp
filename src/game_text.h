// rb2 - texts in the game's one-byte letters (docs/polish-letters.md). Nothing here needs the game or the SDK.

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace rb2 {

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

// A string of UTF-8 as the game's text, never longer; false (and nothing else) if it is not UTF-8 or only ASCII.
bool GameTextFromUtf8(std::string_view text, std::string& out);

}  // namespace rb2
