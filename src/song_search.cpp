// rb2 - a search in the song list (docs/song-search.md).
//
// A window over the game (the SDK's on-screen keyboard as a search, rex/ui/overlay/keyboard_prompt.h) finds songs by
// title, artist and album while the player types, and the game's list jumps to the one chosen. Nothing is filtered: the
// list stays whole, and on the song it was on after a cancel. It opens with the blue fret (X on a controller), which the
// list does not use, with the guide button (rb2_search_guide) and with a key (bind_song_search).
//
// The game's part is in its scripts (scripts.h):
// - the panel's button_down (ui/song_select.dta) gets the blue fret, and its prompts at the bottom of the screen one more;
// - the screens that show the list get a `poll`, which the game calls in every frame. It asks what to do ("poll" below):
//   nothing, tell all the list's songs and then open the window, or go to a song, as the game's own "next category" does.
// Everything of the game's happens there, on its main thread; the window is drawn on the UI thread.

#include "song_search.h"

#include "polish_letters.h"
#include "scripts.h"

#include <rex/cvar.h>
#include <rex/input/input_system.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/imgui_drawer.h>
#include <rex/ui/keybinds.h>
#include <rex/ui/overlay/keyboard_prompt.h>
#include <rex/ui/overlay/overlay_language.h>
#include <rex/ui/windowed_app_context.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <charconv>
#include <cstdint>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

REXCVAR_DEFINE_BOOL(rb2_song_search, true, "RB2",
                    "A search in the song list: the blue fret (X), the guide button or a key (bind_song_search) opens it");
REXCVAR_DEFINE_BOOL(rb2_search_guide, true, "RB2",
                    "The guide button (Xbox, PS, Home or the instrument's) opens the song list's search");

namespace {

using namespace rb2::scripts;
using Clock = std::chrono::steady_clock;

// --- The songs, and what matches ---

struct Song {
  int32_t index;  // in the game's list
  std::string title, artist, album;                    // UTF-8
  std::string title_key, artist_key, album_key, tight;  // Folded; `tight` is all three without spaces.
};

// The base letters of U+00C0 to U+017F, two characters a letter.
constexpr std::string_view kBase =
    "a a a a a a aec e e e e i i i i d n o o o o o   o u u u u y thss"
    "a a a a a a aec e e e e i i i i d n o o o o o   o u u u u y thy "
    "a a a a a a c c c c c c c c d d d d e e e e e e e e e e g g g g g g g g h h h h i i i i i i i i i i ijijj j k k k "
    "l l l l l l l l l l n n n n n n n n n o o o o o o oeoer r r r r r s s s s s s s s t t t t t t u u u u u u u u u u u u "
    "w w y y y z z z z z z s ";
static_assert(kBase.size() == 2 * (0x180 - 0xC0));

// Small plain letters and digits, words apart by one space; an apostrophe joins (don't: dont).
std::string Fold(std::string_view text) {
  std::string out;
  bool space = false;
  auto add = [&](char c) {
    if (c == ' ') {
      space = !out.empty();
      return;
    }
    if (space) out += ' ';
    space = false;
    out += c;
  };
  for (size_t i = 0; i < text.size();) {
    const uint8_t lead = uint8_t(text[i]);
    if (lead < 0x80) {
      ++i;
      if (lead >= 'A' && lead <= 'Z') {
        add(char(lead + 32));
      } else if ((lead >= 'a' && lead <= 'z') || (lead >= '0' && lead <= '9')) {
        add(char(lead));
      } else if (lead != '\'') {
        add(' ');
      }
      continue;
    }
    const size_t length = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
    uint32_t c = lead & (0xFF >> (length + 1));
    for (size_t k = 1; k < length && i + k < text.size(); ++k) c = c << 6 | (uint8_t(text[i + k]) & 0x3F);
    i += length;
    if (c >= 0xC0 && c < 0x180) {
      const std::string_view base = kBase.substr(2 * (c - 0xC0), 2);
      add(base[0]);
      if (base[1] != ' ') add(base[1]);
    } else if (c == 0x218 || c == 0x219) {
      add('s');
    } else if (c == 0x21A || c == 0x21B) {
      add('t');
    } else if (c != 0x2019) {
      add(' ');
    }
  }
  return out;
}

std::string Tight(std::string text) {
  std::erase(text, ' ');
  return text;
}

// Where `query` is in `key`: 0 at its start, 1 at a word's, 2 within a word, 3 nowhere.
int Place(std::string_view key, std::string_view query) {
  int best = 3;
  for (size_t at = key.find(query); at != std::string_view::npos; at = key.find(query, at + 1)) {
    if (at == 0) return 0;
    if (key[at - 1] == ' ') return 1;
    best = 2;
  }
  return best;
}

// How well a song matches, less is better; -1 not at all.
int Rank(const Song& song, const std::string& query, const std::string& tight, const std::vector<std::string>& words) {
  if (song.title_key == query) return 0;
  const int title = Place(song.title_key, query), artist = Place(song.artist_key, query),
            album = Place(song.album_key, query);
  if (title < 2) return 1 + title;
  if (artist < 2) return 3 + artist;
  if (album < 2) return 5 + album;
  // Words from different texts ("metallica one").
  int worst = 0;
  for (const auto& word : words) {
    worst = std::max(worst, std::min({Place(song.title_key, word), Place(song.artist_key, word), Place(song.album_key, word)}));
  }
  if (worst < 2) return 7;
  if (title == 2) return 8;
  if (artist == 2) return 9;
  if (album == 2) return 10;
  if (worst == 2) return 11;
  return song.tight.find(tight) != std::string::npos ? 12 : -1;  // "acdc" for AC/DC
}

std::vector<const Song*> Find(const std::vector<Song>& songs, std::string_view text) {
  const std::string query = Fold(text);
  if (query.empty()) return {};
  std::vector<std::string> words;
  for (size_t at = 0; at <= query.size();) {
    const size_t end = std::min(query.find(' ', at), query.size());
    words.push_back(query.substr(at, end - at));
    at = end + 1;
  }
  std::vector<std::pair<int, const Song*>> found;
  for (const Song& song : songs) {
    if (const int rank = Rank(song, query, Tight(query), words); rank >= 0) found.emplace_back(rank, &song);
  }
  std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) {
    if (a.first != b.first) return a.first < b.first;
    if (a.second->title_key != b.second->title_key) return a.second->title_key < b.second->title_key;
    return a.second->artist_key < b.second->artist_key;
  });
  std::vector<const Song*> result;
  for (const auto& [rank, song] : found) result.push_back(song);
  return result;
}

// --- The window's texts, by XLanguage ---

struct Texts {
  const char* title;
  const char* hint;
  const char* nothing;
};

const Texts& TextsFor(uint32_t language) {
  static const Texts kEnglish = {"Search for a song", "Type a title, artist or album", "No songs found"};
  static const Texts kGerman = {"Song suchen", "Titel, Interpret oder Album eingeben", "Keine Songs gefunden"};
  static const Texts kFrench = {"Rechercher une chanson", "Saisissez un titre, un artiste ou un album",
                                "Aucune chanson trouvée"};
  static const Texts kSpanish = {"Buscar una canción", "Escribe un título, artista o álbum",
                                 "No se ha encontrado ninguna canción"};
  static const Texts kItalian = {"Cerca un brano", "Scrivi un titolo, un artista o un album",
                                 "Nessun brano trovato"};
  switch (language) {
    case 3:
      return kGerman;
    case 4:
      return kFrench;
    case 5:
      return kSpanish;
    case 6:
      return kItalian;
    default:
      return kEnglish;
  }
}

// --- What the window and the game's list tell each other ---

std::atomic<int64_t> g_asked{0};  // when the window was asked for (steady clock), 0 not
std::atomic<bool> g_open{false};
std::atomic<int32_t> g_chosen{-1};
// The game's thread fills it before the window opens; the window's own copy is used after.
std::vector<Song> g_songs;

rex::input::InputSystem* Input() {
  auto* kernel = REX_KERNEL_STATE();
  auto* runtime = kernel ? kernel->emulator() : nullptr;
  return runtime ? static_cast<rex::input::InputSystem*>(runtime->input_system()) : nullptr;
}

void Ask() {
  if (REXCVAR_GET(rb2_song_search) && !g_open) g_asked = Clock::now().time_since_epoch().count();
}

// The guest's input is blocked from before it opens until it is gone.
class SearchDialog : public rex::ui::ImGuiDialog {
 public:
  SearchDialog(rex::ui::ImGuiDrawer* drawer, std::vector<Song> songs) : ImGuiDialog(drawer), songs_(std::move(songs)) {
    const Texts& texts = TextsFor(rex::ui::OverlayLanguage());
    rex::ui::KeyboardPromptParams params;
    params.title = texts.title;
    params.search_hint = texts.hint;
    params.search_nothing = texts.nothing;
    params.more_letters = true;
    params.max_units = 0;
    params.read = [](uint32_t user, rex::input::X_INPUT_GAMEPAD& gamepad) {
      auto* input = Input();
      rex::input::X_INPUT_STATE state = {};
      if (!input || input->GetControllersForUI(user, &state) != 0) return false;
      gamepad = state.gamepad;
      return true;
    };
    params.search = [this](const std::string& text) {
      found_ = Find(songs_, text);
      std::vector<rex::ui::KeyboardPromptItem> items;
      items.reserve(found_.size());
      for (const Song* song : found_) {
        items.push_back({song->title, song->album.empty() ? song->artist : song->artist + " \xC2\xB7 " + song->album});
      }
      return items;
    };
    prompt_ = std::make_unique<rex::ui::KeyboardPrompt>(drawer, std::move(params));
  }

 protected:
  void OnDraw(ImGuiIO& io) override {
    using Result = rex::ui::KeyboardPrompt::Result;
    const Result result = prompt_->Draw(io);
    if (result == Result::kOpen) return;
    if (result == Result::kAccepted && prompt_->chosen() < found_.size()) {
      const Song& song = *found_[prompt_->chosen()];
      REXLOG_INFO("[song search] \"{}\": {} by {}, {} in the list", prompt_->text(), song.title, song.artist, song.index);
      g_chosen = song.index;
    }
    Close();
  }
  void OnClose() override {
    if (auto* input = Input()) input->RemoveUIInputBlocker();
    g_open = false;
  }

 private:
  std::vector<Song> songs_;
  std::vector<const Song*> found_;
  std::unique_ptr<rex::ui::KeyboardPrompt> prompt_;
};

void Open() {
  auto* runtime = REX_KERNEL_STATE()->emulator();
  auto* drawer = runtime ? runtime->imgui_drawer() : nullptr;
  auto* context = runtime ? runtime->app_context() : nullptr;
  auto* input = Input();
  if (!drawer || !context || !input || g_songs.empty() || g_open.exchange(true)) return;
  input->AddUIInputBlocker();
  REXLOG_INFO("[song search] open, {} songs", g_songs.size());
  // The dialog deletes itself when it closes.
  if (!context->CallInUIThread([drawer, songs = std::make_shared<std::vector<Song>>(std::move(g_songs))] {
        new SearchDialog(drawer, std::move(*songs));
      })) {
    input->RemoveUIInputBlocker();
    g_open = false;
  }
  g_songs.clear();
}

// --- The game's scripts ---

// No screen is on its way, and none is pushed over the list (UIManager's fields: src/quit_prompt.cpp).
bool ListInFront(const uint8_t* base) {
  constexpr uint32_t kTheUI = 0x82AB5958;
  return Load32(base, kTheUI + 40) == 0 && Load32(base, kTheUI + 48) == kTheUI + 48;
}

void CheckGuide() {
  static std::array<bool, 4> held = {true, true, true, true};
  auto* input = Input();
  if (!input || !REXCVAR_GET(rb2_search_guide)) return;
  for (uint32_t user = 0; user < held.size(); ++user) {
    rex::input::X_INPUT_STATE state = {};
    const bool now = input->GetStateForUI(user, &state) == 0 &&
                     (uint16_t(state.gamepad.buttons) & rex::input::X_INPUT_GAMEPAD_GUIDE) != 0;
    if (now && !held[user]) Ask();
    held[user] = now;
  }
}

enum Task { kNothing, kOpen, kGo };

int32_t Answer(const uint8_t* base, std::string_view question) {
  if (question == "poll") {
    CheckGuide();
    if (g_open) return kNothing;
    if (g_chosen >= 0) return ListInFront(base) ? kGo : kNothing;
    const int64_t asked = g_asked.exchange(0);
    // Asked for elsewhere, before the list was there: not any more.
    const bool fresh = asked != 0 && Clock::now().time_since_epoch().count() - asked <
                                         std::chrono::duration_cast<Clock::duration>(std::chrono::milliseconds(300)).count();
    if (!fresh || !ListInFront(base)) return kNothing;
    g_songs.clear();
    return kOpen;
  }
  if (question == "ask") {
    Ask();
  } else if (question == "chosen") {
    return g_chosen.exchange(-1);
  } else if (question == "open") {
    Open();
  } else if (question.starts_with("song\t")) {
    std::array<std::string_view, 5> parts;
    for (auto& part : parts) {
      const size_t end = std::min(question.find('\t'), question.size());
      part = question.substr(0, end);
      question.remove_prefix(std::min(end + 1, question.size()));
    }
    Song song = {};
    std::from_chars(parts[1].data(), parts[1].data() + parts[1].size(), song.index);
    song.title = rb2::GameTextToUtf8(parts[2]);
    song.artist = rb2::GameTextToUtf8(parts[3]);
    song.album = rb2::GameTextToUtf8(parts[4]);
    song.title_key = Fold(song.title);
    song.artist_key = Fold(song.artist);
    song.album_key = Fold(song.album);
    song.tight = Tight(song.title_key + song.artist_key + song.album_key);
    g_songs.push_back(std::move(song));
  }
  return 0;
}

#define RB2_MAY_SEARCH "{|| {song_select_panel is_user_local} {song_offer_provider get is_leaderboards}}"

constexpr char kPoll[] =
    "(poll {switch {elem {read_file \"rb2_search/poll\"} 0}"
    " (1 {if {&& {song_select_panel is_up} " RB2_MAY_SEARCH
    " {! {{song_select_panel find song.lst} is_scrolling}}"
    " {== none {song_select_details_panel get shortcut_mode}}}"
    " {foreach_int $rb2_ix 0 {song_offer_provider num_data} {if {song_offer_provider is_song $rb2_ix}"
    " {do ($offer {song_offer_provider get_song_offer $rb2_ix})"
    " {read_file {sprint \"rb2_search/song\t\" $rb2_ix \"\t\" {$offer get_data (name)} \"\t\" {$offer artist} \"\t\""
    " {if_else {$offer has_data album_name} {$offer get_data (album_name)} \"\"}}}}}}"
    " {read_file \"rb2_search/open\"}})"
    " (2 {do ($ix {elem {read_file \"rb2_search/chosen\"} 0})"
    " {if {&& {song_select_panel is_up} {< $ix {song_offer_provider num_data}}}"
    " {synth play button_select} {set $songlistpos $ix}"
    " {song_offer_provider set_highlighted_ix $ix} {song_select_panel sync_song}"
    " {song_select_panel refresh_selected_song}}})"
    " 0})";

// {new <class> <name> ...} in a script.
uint32_t FindNew(const uint8_t* base, uint32_t script, std::string_view name) {
  for (uint32_t i = 0; i < Count(base, script); ++i) {
    const uint32_t node = NodeAt(base, script, i);
    if (Load32(base, node + 4) != kCommand) continue;
    const uint32_t object = Load32(base, node);
    if (Name(base, object) != "new" || Count(base, object) < 3) continue;
    const uint32_t at = NodeAt(base, object, 2);
    if (Load32(base, at + 4) == kSymbol && Text(base, Load32(base, at)) == name) return object;
  }
  return 0;
}

// The prompts of each {helpbar set_config (...)} that has the list's "next category".
int AddPrompts(PPCContext& ctx, uint8_t* base, uint32_t array) {
  int done = 0;
  for (uint32_t i = 0; i < Count(base, array); ++i) {
    const uint32_t node = NodeAt(base, array, i);
    if (!HoldsArray(Load32(base, node + 4))) continue;
    const uint32_t inside = Load32(base, node);
    if (Name(base, inside) == "helpbar" && Count(base, inside) == 3 && FindNode(base, inside, "helpbar_next_heading")) {
      // option2 is the place on the left above "back", with the sign of the blue fret or X. A drummer's blue pad moves
      // down: no prompt, one of the others again.
      done += Append(ctx, base, Load32(base, NodeAt(base, inside, 2)),
                     "{do ($user {meta_performer song_select_user})"
                     " {if_else {== {{if_else $user $user {session_mgr get_leader_user}} get_controller_type}"
                     " kControllerDrum} (view_modify leader_hb_songfilter) (option2 rb2_search)}}");
    } else {
      done += AddPrompts(ctx, base, inside);
    }
  }
  return done;
}

void PatchPanel(PPCContext& ctx, uint8_t* base, uint32_t script) {
  const uint32_t panel = FindNew(base, script, "song_select_panel");
  if (panel == 0) return;  // config/ has a script of this name too
  // The blue fret has no meaning here, and a drummer's blue pad has one.
  const bool button = Wrap(ctx, base, Child(base, panel, "button_down"), 2,
                           "{if_else {&& {== $raw_button 7} {== $action 0} " RB2_MAY_SEARCH "}"
                           " {read_file \"rb2_search/ask\"} RB2_ORIGINAL}");
  const int prompts = AddPrompts(ctx, base, Child(base, panel, "update_helpbar"));
  if (button && prompts == 3) {
    REXLOG_INFO("[song search] the song list's blue fret opens it");
  } else {
    REXLOG_WARN("[song search] the song list's script is not the known one: button {}, {} of 3 prompts", button, prompts);
  }
}

// The screens with the list: the song list's own, the tour's and the leaderboards'.
void PatchScreens(PPCContext& ctx, uint8_t* base, uint32_t script) {
  for (const std::string_view name :
       {"song_select_screen", "song_select_tour_screen", "lb_song_select_screen", "tour_lb_song_select_screen"}) {
    const uint32_t screen = FindNew(base, script, name);
    if (screen == 0) continue;
    if (Child(base, screen, "poll") == 0 && Append(ctx, base, screen, kPoll)) {
      REXLOG_INFO("[song search] in {}", name);
    } else {
      REXLOG_WARN("[song search] not in {}", name);
    }
  }
}

[[maybe_unused]] const bool g_registered = [] {
  OnQuestion("rb2_search/", [](PPCContext&, uint8_t* base, std::string_view question) { return Answer(base, question); });
  OnRead([](PPCContext& ctx, uint8_t* base, std::string_view name, uint32_t script) {
    if (!REXCVAR_GET(rb2_song_search)) return;
    if (IsFile(name, "song_select.dta")) PatchPanel(ctx, base, script);
    if (IsFile(name, "song_select.dta") || IsFile(name, "tour_world.dta") || IsFile(name, "leaderboards.dta")) {
      PatchScreens(ctx, base, script);
    }
    if (IsFile(name, "locale.dta")) {
      Append(ctx, base, script, "(rb2_search \"Search\")");  // the prompts are English in every language
    }
  });
  return true;
}();

}  // namespace

namespace rb2 {

void SetUpSongSearch() {
  if (REXCVAR_GET(rb2_song_search) && REXCVAR_GET(rb2_search_guide)) rex::cvar::SetFlagByName("guide_button", "true");
  rex::ui::RegisterBind("bind_song_search", "F2", "Search in the song list", Ask);
}

}  // namespace rb2
