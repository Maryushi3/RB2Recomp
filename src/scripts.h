// rb2 - the game's own scripts (.dta), changed as they are read (docs/song-search.md, docs/pro-drums.md).
//
// The disc's and Deluxe's scripts stay as they are. When the game has read one (DataReadFile), the functions registered
// here may put a few of its commands inside others, or add to it, with text the game itself parses. A script asks this
// code something by "reading" a file whose name starts with a registered prefix: {elem {read_file "rb2_pro/song"} 0}.

#pragma once

#include <rex/ppc/context.h>

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace rb2::scripts {

// The types of a DataNode ({value, type}, 8 bytes).
inline constexpr uint32_t kInteger = 0, kVariable = 2, kSymbol = 5, kArray = 0x10, kCommand = 0x11, kProperty = 0x13;

uint32_t Load32(const uint8_t* base, uint32_t address);
void Store32(uint8_t* base, uint32_t address, uint32_t value);
std::string_view Text(const uint8_t* base, uint32_t text, size_t limit = 256);

bool HoldsArray(uint32_t type);
uint32_t Count(const uint8_t* base, uint32_t array);
uint32_t NodeAt(const uint8_t* base, uint32_t array, uint32_t index);
// The symbol an array starts with; empty for none.
std::string_view Name(const uint8_t* base, uint32_t array);
// The array in `array` that starts with a symbol, as DataArray::FindArray; 0 = none.
uint32_t Child(const uint8_t* base, uint32_t array, std::string_view name);
// The first node of a symbol, at any depth; 0 = none.
uint32_t FindNode(const uint8_t* base, uint32_t array, std::string_view symbol);

// A script's text as the game parses it, kept for good.
uint32_t Parse(PPCContext& ctx, uint8_t* base, const std::string& text);
// The command `index` of a handler goes inside a new one, where that says RB2_ORIGINAL.
bool Wrap(PPCContext& ctx, uint8_t* base, uint32_t handler, uint32_t index, const std::string& text);
// Parses `text`, one (array) or {command}, and adds it at the end of `array`, which is then kept for good.
bool Append(PPCContext& ctx, uint8_t* base, uint32_t array, const std::string& text);

// A script was read: its name as the game asked for it, and its array.
using Reader = std::function<void(PPCContext& ctx, uint8_t* base, std::string_view name, uint32_t script)>;
void OnRead(Reader reader);
// Whether `name` is the file `file`, in whatever folder.
bool IsFile(std::string_view name, std::string_view file);

// A question: what comes after the prefix. The answer is the integer the script gets.
using Answerer = std::function<int32_t(PPCContext& ctx, uint8_t* base, std::string_view question)>;
void OnQuestion(std::string prefix, Answerer answerer);

}  // namespace rb2::scripts
