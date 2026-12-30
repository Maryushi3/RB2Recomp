// rb2 - tracks that only move the band on stage (docs/song-import.md): "MOVES DRUMS", "MOVES BASS", "MOVES GUITAR" and "MOVES
// VOCALS" of an imported song that lacks the part.
//
// The game's notes are read by a SongParser, which pairs each track "PART ..." with an instrument of the song's entry, and
// hands every track it reads on to others, the characters' MidiParsers among them, which know theirs by its name. A track of
// any other name is no part to the SongParser. So once it has taken the name in, the others are told "PART ...".

#include <rex/hook.h>
#include <rex/ppc/context.h>

#include <cstring>
#include <string_view>

REX_EXTERN(__imp__sub_82681F68);

// SongParser: a track's name (r5) -> whether the track is read. Its caller tells the others the name after that.
REX_HOOK_RAW(sub_82681F68) {
  char* name = reinterpret_cast<char*>(base + ctx.r5.u32);
  constexpr std::string_view kMoves = "MOVES ", kPart = "PART ";
  const bool moves = ctx.r5.u32 != 0 && std::strncmp(name, kMoves.data(), kMoves.size()) == 0;
  __imp__sub_82681F68(ctx, base);
  if (!moves || !(ctx.r3.u32 & 0xFF)) return;
  std::memmove(name + kPart.size(), name + kMoves.size(), std::strlen(name + kMoves.size()) + 1);
  std::memcpy(name, kPart.data(), kPart.size());
}
