// rb2 - open notes for guitar and bass (src/open_notes.cpp, docs/open-notes.md): what the other hooks share.
#pragma once

#include <rex/ppc/context.h>

#include <cstdint>

namespace rb2 {

// Whether a GameGem is an open note.
bool OpenGem(const uint8_t* base, uint32_t gem);
// The frets that keep a GameGem's sustain: its longest notes'.
uint32_t SustainFrets(const uint8_t* base, uint32_t gem);

// The song's time at the guitar watchers' poll.
void NoteOpenNotesPoll(double now);

// The calls of the highway's code that src/pro_drums.cpp hooks too; the last three return whether they did it all.
void PrepareOpenNotes(PPCContext& ctx, uint8_t* base, uint32_t templates);  // sub_82A0D0B8
void PlaceTapEnds(PPCContext& ctx, uint8_t* base);                          // sub_82A21318, before the gem
bool PlaceOpenGem(PPCContext& ctx, uint8_t* base);                          // sub_82A21318
bool OpenGemWidget(PPCContext& ctx, uint8_t* base);                         // sub_82A0AF10
bool ShowOpenHit(PPCContext& ctx, uint8_t* base);                           // sub_82A208A8

}  // namespace rb2
