// rb2 - open notes for guitar and bass (src/open_notes.cpp, docs/open-notes.md): what the other hooks share.
#pragma once

#include <rex/ppc/context.h>

#include <cstdint>

namespace rb2 {

// Whether a GameGem is an open note.
bool OpenGem(const uint8_t* base, uint32_t gem);
// The frets that keep a GameGem's sustain.
uint32_t SustainFrets(const uint8_t* base, uint32_t gem);

// Whether a GameGem's notes end one by one (docs/held-chords.md), which PollHeldNotes sees to at the watcher's poll.
bool OwnSustain(const uint8_t* base, uint32_t gem);
void PollHeldNotes(PPCContext& ctx, uint8_t* base, uint32_t watcher);
// An overstrum: the notes held now end.
void DropHeldNotes(const uint8_t* base, uint32_t watcher);
// The frets held that a GameGem is judged by: without those of the notes held under it.
uint32_t JudgedFrets(const uint8_t* base, uint32_t watcher, uint32_t gem);
// How long a fret of a sustain may be let go, in milliseconds (src/gameplay.cpp).
double SustainLeniency();

// The song's time at the guitar watchers' poll.
void NoteOpenNotesPoll(double now);

// The highway's smashers (sub_82A203D8, a lane's; sub_82A23338, its effect): true leaves the effect out.
void NoteSmasher(int lane);
bool SkipSmasher(const uint8_t* base, uint32_t trigger);

// The calls of the highway's code that src/pro_drums.cpp hooks too; the last three return whether they did it all.
void PrepareOpenNotes(PPCContext& ctx, uint8_t* base, uint32_t templates);  // sub_82A0D0B8
void PlaceTapEnds(PPCContext& ctx, uint8_t* base);                          // sub_82A21318, before the gem
bool PlaceOpenGem(PPCContext& ctx, uint8_t* base);                          // sub_82A21318
bool OpenGemWidget(PPCContext& ctx, uint8_t* base);                         // sub_82A0AF10
bool ShowOpenHit(PPCContext& ctx, uint8_t* base);                           // sub_82A208A8

}  // namespace rb2
