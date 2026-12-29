// rb2 - the game's one-byte letters (polish_letters.cpp, docs/polish-letters.md).

#pragma once

#include <string>
#include <string_view>

namespace rb2 {

// A text of the game's (ISO 8859-1, and the Polish letters' own codes) as UTF-8.
std::string GameTextToUtf8(std::string_view text);

// And back: Polish letters without a code of their own (rb2_polish_letters off) are the plain ones. `script`: a quote
// becomes the scripts' \q.
std::string Utf8ToGameText(std::string_view utf8, bool script);

}  // namespace rb2
