// rb2 - the game's own scripts, changed as they are read (scripts.h). A DataArray: +0 its nodes ({value, type}), +8
// their count and +10 its references (both 16 bits).

#include "scripts.h"

#include <rex/hook.h>
#include <rex/ppc/context.h>

#include <algorithm>
#include <cstring>
#include <utility>
#include <vector>

REX_EXTERN(__imp__sub_8266D4C8);
REX_EXTERN(sub_8266D420);  // DataReadString: r3 a script's text -> its DataArray
REX_EXTERN(sub_822F1B68);  // operator new

namespace rb2::scripts {
namespace {

std::vector<Reader>& Readers() {
  static std::vector<Reader> readers;
  return readers;
}

std::vector<std::pair<std::string, Answerer>>& Answerers() {
  static std::vector<std::pair<std::string, Answerer>> answerers;
  return answerers;
}

template <typename Function>
uint32_t Call(PPCContext& ctx, uint8_t* base, Function function, uint32_t r3) {
  PPCContext saved = ctx;
  ctx.r1.u64 = ctx.r1.u32 - 0x200;
  Store32(base, ctx.r1.u32, saved.r1.u32);
  ctx.r3.u64 = r3;
  function(ctx, base);
  const uint32_t result = ctx.r3.u32;
  ctx = saved;
  return result;
}

// The game frees an array at its last reference: this one never gets there.
void Keep(uint8_t* base, uint32_t array) {
  base[array + 10] = 0x40;
  base[array + 11] = 0;
}

}  // namespace

uint32_t Load32(const uint8_t* base, uint32_t address) {
  uint32_t value;
  std::memcpy(&value, base + address, sizeof(value));
  return __builtin_bswap32(value);
}

void Store32(uint8_t* base, uint32_t address, uint32_t value) {
  value = __builtin_bswap32(value);
  std::memcpy(base + address, &value, sizeof(value));
}

std::string_view Text(const uint8_t* base, uint32_t text, size_t limit) {
  if (text == 0) return {};
  const char* chars = reinterpret_cast<const char*>(base + text);
  return std::string_view(chars, strnlen(chars, limit));
}

bool HoldsArray(uint32_t type) { return type == kArray || type == kCommand || type == kProperty; }

uint32_t Count(const uint8_t* base, uint32_t array) {
  const int16_t count = int16_t(Load32(base, array + 8) >> 16);
  return count > 0 ? uint32_t(count) : 0;
}

uint32_t NodeAt(const uint8_t* base, uint32_t array, uint32_t index) { return Load32(base, array) + 8 * index; }

std::string_view Name(const uint8_t* base, uint32_t array) {
  if (Count(base, array) == 0) return {};
  const uint32_t node = NodeAt(base, array, 0);
  return Load32(base, node + 4) == kSymbol ? Text(base, Load32(base, node)) : std::string_view();
}

uint32_t Child(const uint8_t* base, uint32_t array, std::string_view name) {
  for (uint32_t i = 0; i < Count(base, array); ++i) {
    const uint32_t node = NodeAt(base, array, i);
    if (Load32(base, node + 4) == kArray && Name(base, Load32(base, node)) == name) return Load32(base, node);
  }
  return 0;
}

uint32_t FindNode(const uint8_t* base, uint32_t array, std::string_view symbol) {
  for (uint32_t i = 0; i < Count(base, array); ++i) {
    const uint32_t node = NodeAt(base, array, i), type = Load32(base, node + 4), value = Load32(base, node);
    if (type == kSymbol && Text(base, value) == symbol) return node;
    if (HoldsArray(type)) {
      if (const uint32_t found = FindNode(base, value, symbol)) return found;
    }
  }
  return 0;
}

uint32_t Parse(PPCContext& ctx, uint8_t* base, const std::string& text) {
  const uint32_t at = Call(ctx, base, sub_822F1B68, uint32_t(text.size() + 1));
  if (at == 0) return 0;
  std::memcpy(base + at, text.c_str(), text.size() + 1);
  return Call(ctx, base, sub_8266D420, at);  // both are kept for good: the game's script points into them
}

bool Wrap(PPCContext& ctx, uint8_t* base, uint32_t handler, uint32_t index, const std::string& text) {
  if (handler == 0 || index >= Count(base, handler)) return false;
  const uint32_t node = NodeAt(base, handler, index);
  if (Load32(base, node + 4) != kCommand) return false;
  const uint32_t parsed = Parse(ctx, base, text);
  const uint32_t place = parsed ? FindNode(base, parsed, "RB2_ORIGINAL") : 0;
  if (place == 0) return false;
  const uint32_t wrapper = NodeAt(base, parsed, 0);
  Store32(base, place, Load32(base, node));
  Store32(base, place + 4, kCommand);
  Store32(base, node, Load32(base, wrapper));
  Store32(base, node + 4, Load32(base, wrapper + 4));
  return true;
}

bool Append(PPCContext& ctx, uint8_t* base, uint32_t array, const std::string& text) {
  const uint32_t parsed = array != 0 ? Parse(ctx, base, text) : 0;
  if (parsed == 0 || Count(base, parsed) != 1) return false;
  const uint32_t child = NodeAt(base, parsed, 0);
  const uint32_t count = Count(base, array);
  if (count + 1 > 0x7FFF) return false;
  const uint32_t nodes = Call(ctx, base, sub_822F1B68, 8 * (count + 1));
  if (nodes == 0) return false;
  if (count != 0) std::memcpy(base + nodes, base + Load32(base, array), 8 * count);
  std::memcpy(base + nodes + 8 * count, base + child, 8);  // the parsed array stays, and holds the child
  Store32(base, array, nodes);
  base[array + 8] = uint8_t((count + 1) >> 8);
  base[array + 9] = uint8_t(count + 1);
  // The game never gives the new nodes back.
  Keep(base, array);
  return true;
}

void OnRead(Reader reader) { Readers().push_back(std::move(reader)); }

bool IsFile(std::string_view name, std::string_view file) {
  if (!name.ends_with(file)) return false;
  return name.size() == file.size() || name[name.size() - file.size() - 1] == '/';
}

void OnQuestion(std::string prefix, Answerer answerer) {
  Answerers().emplace_back(std::move(prefix), std::move(answerer));
}

bool Answer(PPCContext& ctx, uint8_t* base, std::string_view name) {
  for (const auto& [prefix, answerer] : Answerers()) {
    const size_t at = name.find(prefix);
    if (at == std::string_view::npos) continue;
    const int32_t value = answerer(ctx, base, name.substr(at + prefix.size()));
    // One array for all answers: the questions come from the game's main thread, and a script takes the number out of
    // it at once.
    static const uint32_t answer = Parse(ctx, base, "0");
    if (answer == 0) return false;
    Keep(base, answer);
    Store32(base, NodeAt(base, answer, 0), uint32_t(value));
    ctx.r3.u64 = answer;
    return true;
  }
  return false;
}

void Read(PPCContext& ctx, uint8_t* base, std::string_view name, uint32_t script) {
  for (const auto& reader : Readers()) reader(ctx, base, name, script);
}

}  // namespace rb2::scripts

// DataReadFile: r3 the script's name, r4 warn -> its DataArray.
REX_HOOK_RAW(sub_8266D4C8) {
  const std::string name(rb2::scripts::Text(base, ctx.r3.u32, 4096));
  if (rb2::scripts::Answer(ctx, base, name)) return;
  __imp__sub_8266D4C8(ctx, base);
  if (ctx.r3.u32 != 0) rb2::scripts::Read(ctx, base, name, ctx.r3.u32);
}
