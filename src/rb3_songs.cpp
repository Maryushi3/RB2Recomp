// rb2 - Rock Band 3's packages read as they are (docs/rb3-packages.md). A package of its title ID is mounted with a
// device around the package's own: the same folders and files, but songs.dta, the notes (.mid) and the .milo are those
// that rb3_translate.cpp makes of them, and the two files that only Rock Band 2 has (_weights.bin, .pan) are there too.
// The audio and the picture are read from the package. Nothing is written, neither to the package nor elsewhere.
//
// songs.dta is translated when the package is mounted, once in a session; a song when one of its files is opened, which
// takes some milliseconds. Until then the game sees the size of the package's own file.

#include "rb3_songs.h"

#include <rex/cvar.h>
#include <rex/filesystem/device.h>
#include <rex/filesystem/devices/stfs_container_device.h>
#include <rex/filesystem/entry.h>
#include <rex/filesystem/file.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xam/content_manager.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "polish_letters.h"
#include "rb3_translate.h"
#include "scripts.h"

REXCVAR_DEFINE_BOOL(rb2_rb3_songs, true, "RB2",
                    "Rock Band 3's song packages can be played as they are; false = the game leaves their songs out");
REXCVAR_DECLARE(bool, rb2_polish_letters);

namespace {

using namespace rex::filesystem;
using rex::X_STATUS;
using rb2::rb3::Bytes;
using rb2::rb3::Song;
using rb2::rb3::Translated;

constexpr uint32_t kRockBand3 = 0x45410914;
constexpr size_t kMostNotes = 32u << 20;

double Milliseconds(std::chrono::steady_clock::time_point since) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - since).count();
}

Bytes ReadAll(Entry& entry, size_t most) {
  File* file = nullptr;
  if (entry.size() == 0 || entry.Open(FileAccess::kGenericRead, &file) != X_STATUS_SUCCESS || !file) return {};
  Bytes data(std::min(entry.size(), most));
  size_t read = 0;
  const auto status = file->ReadSync(data, 0, &read);
  file->Destroy();
  data.resize(status == X_STATUS_SUCCESS ? std::min(read, data.size()) : 0);
  return data;
}

// The scripts' reader takes UTF-8 with rb2_polish_letters (polish_letters.cpp), the game's letters without.
std::string ListText(std::string_view text) {
  const std::string utf8 = rb2::rb3::ToUtf8(text);
  return REXCVAR_GET(rb2_polish_letters) ? utf8 : rb2::Utf8ToGameText(utf8, true);
}
std::string LyricText(std::string_view text) { return rb2::Utf8ToGameText(rb2::rb3::ToUtf8(text), false); }

// What a package's songs.dta became.
struct List {
  std::string dta;
  std::vector<Song> songs;
};

// The songs of one mounted package, the last one translated kept: its files are opened one after another.
class Songs {
 public:
  explicit Songs(std::shared_ptr<const List> list) : list_(std::move(list)) {}
  const List& list() const { return *list_; }
  std::shared_ptr<const Translated> Get(size_t index, Entry* mid, Entry* milo) {
    std::lock_guard lock(mutex_);
    if (last_ && last_index_ == index) return last_;
    const auto start = std::chrono::steady_clock::now();
    const Song& song = list_->songs[index];
    auto made = std::make_shared<Translated>();
    const Bytes notes = ReadAll(*mid, kMostNotes), sync = milo ? ReadAll(*milo, kMostNotes) : Bytes();
    if (!rb2::rb3::TranslateSong(song, notes, sync, LyricText, *made)) {
      REXLOG_ERROR("[rb3] {}: its notes cannot be read", song.path);
      return nullptr;
    }
    REXLOG_INFO("[rb3] {}: {}, {} in {:.0f} ms", song.path,
                made->cuts < 0 ? "Rock Band 2's own cameras"
                               : std::to_string(made->cuts) + (made->made_up ? " camera cuts made up" : " camera cuts"),
                song.keys ? "the keys on guitar," : "translated", Milliseconds(start));
    last_ = std::move(made);
    last_index_ = index;
    return last_;
  }

 private:
  std::shared_ptr<const List> list_;
  std::mutex mutex_;
  std::shared_ptr<const Translated> last_;
  size_t last_index_ = 0;
};

enum class Kind { kPackage, kFolder, kList, kNotes, kMilo, kWeights, kEmpty };

// A file in memory, held by what it is a part of.
class MemoryFile final : public File {
 public:
  MemoryFile(uint32_t access, Entry* entry, std::shared_ptr<const void> owner, std::span<const uint8_t> data)
      : File(access, entry), owner_(std::move(owner)), data_(data) {}
  void Destroy() override { delete this; }
  X_STATUS ReadSync(std::span<uint8_t> buffer, size_t offset, size_t* out_read) override {
    if (offset >= data_.size()) return X_STATUS_END_OF_FILE;
    const size_t length = std::min(buffer.size(), data_.size() - offset);
    std::copy_n(data_.begin() + ptrdiff_t(offset), length, buffer.begin());
    *out_read = length;
    return X_STATUS_SUCCESS;
  }
  X_STATUS WriteSync(std::span<const uint8_t>, size_t, size_t*) override { return X_STATUS_ACCESS_DENIED; }

 private:
  std::shared_ptr<const void> owner_;
  std::span<const uint8_t> data_;
};

class SongEntry final : public Entry {
 public:
  SongEntry(Device* device, Entry* parent, std::string_view path, Kind kind, Entry* from)
      : Entry(device, parent, path), kind_(kind), from_(from) {
    attributes_ = kind == Kind::kFolder ? uint32_t(kFileAttributeDirectory) : uint32_t(kFileAttributeReadOnly);
    if (!from) return;
    attributes_ = from->attributes();
    size_ = from->size();
    allocation_size_ = from->allocation_size();
    create_timestamp_ = from->create_timestamp();
    access_timestamp_ = from->access_timestamp();
    write_timestamp_ = from->write_timestamp();
  }

  // The package's folder, with everything in it.
  void Copy(Entry& folder) {
    for (const auto& child : folder.children()) {
      const bool is_folder = child->attributes() & kFileAttributeDirectory;
      auto entry = std::make_unique<SongEntry>(device_, this, child->path(), is_folder ? Kind::kFolder : Kind::kPackage,
                                               child.get());
      if (is_folder) entry->Copy(*child);
      children_.push_back(std::move(entry));
    }
  }
  SongEntry* Child(std::string_view name) { return static_cast<SongEntry*>(GetChild(name)); }
  SongEntry* Add(std::string_view name, Kind kind) {
    children_.push_back(
        std::make_unique<SongEntry>(device_, this, rex::string::utf8_join_guest_paths(path_, name), kind, nullptr));
    return static_cast<SongEntry*>(children_.back().get());
  }
  void Become(Kind kind, std::shared_ptr<Songs> songs, size_t song, Entry* mid, Entry* milo) {
    kind_ = kind;
    songs_ = std::move(songs);
    song_ = song;
    mid_ = mid;
    milo_ = milo;
    if (kind == Kind::kList) SetSize(songs_->list().dta.size());
    if (kind == Kind::kWeights) SetSize(1800);  // until it is made; the game reads it to its end
  }
  Entry* from() const { return from_; }

  X_STATUS Open(uint32_t access, File** out_file) override {
    switch (kind_) {
      case Kind::kPackage: return from_->Open(access, out_file);
      case Kind::kFolder: *out_file = new MemoryFile(access, this, nullptr, {}); return X_STATUS_SUCCESS;
      case Kind::kEmpty: *out_file = new MemoryFile(access, this, nullptr, {}); return X_STATUS_SUCCESS;
      case Kind::kList: {
        const std::string& dta = songs_->list().dta;
        *out_file = new MemoryFile(access, this, songs_, {reinterpret_cast<const uint8_t*>(dta.data()), dta.size()});
        return X_STATUS_SUCCESS;
      }
      default: break;
    }
    const auto song = songs_->Get(song_, mid_, milo_);
    if (!song) return X_STATUS_NO_SUCH_FILE;
    const Bytes& data = kind_ == Kind::kNotes ? song->mid : kind_ == Kind::kMilo ? song->milo : song->weights;
    SetSize(data.size());
    *out_file = new MemoryFile(access, this, song, data);
    return X_STATUS_SUCCESS;
  }

 private:
  void SetSize(size_t size) {
    size_ = size;
    allocation_size_ = (size + 0xFFF) & ~size_t(0xFFF);
  }

  Kind kind_;
  Entry* from_;  // the package's own
  std::shared_ptr<Songs> songs_;
  size_t song_ = 0;
  Entry *mid_ = nullptr, *milo_ = nullptr;
};

class SongDevice final : public Device {
 public:
  explicit SongDevice(std::unique_ptr<StfsContainerDevice> package)
      : Device(package->mount_path()), package_(std::move(package)) {}
  bool Initialize() override {
    Entry* from = package_->ResolvePath("");
    if (!from) return false;
    root_ = std::make_unique<SongEntry>(this, nullptr, "", Kind::kFolder, from);
    root_->Copy(*from);
    SongEntry* folder = root_->Child("songs");
    SongEntry* dta = folder ? folder->Child("songs.dta") : nullptr;
    if (!dta) return true;  // no songs: as it is
    auto songs = std::make_shared<Songs>(ListOf(*dta));
    dta->Become(Kind::kList, songs, 0, nullptr, nullptr);
    for (size_t i = 0; i < songs->list().songs.size(); ++i) {
      const Song& song = songs->list().songs[i];
      if (song.own) continue;
      const auto [folder_path, name] = Split(song.path);
      auto* place = static_cast<SongEntry*>(root_->ResolvePath(folder_path));
      SongEntry* notes = place ? place->Child(name + ".mid") : nullptr;
      if (!notes) continue;
      SongEntry* gen = place->Child("gen");
      if (!gen) gen = place->Add("gen", Kind::kFolder);
      SongEntry* milo = gen->Child(name + ".milo_xbox");
      Entry* own_milo = milo ? milo->from() : nullptr;
      if (!milo) milo = gen->Add(name + ".milo_xbox", Kind::kMilo);
      SongEntry* weights = gen->Child(name + "_weights.bin");
      if (!weights) weights = gen->Add(name + "_weights.bin", Kind::kWeights);
      if (!place->Child(name + ".pan")) place->Add(name + ".pan", Kind::kEmpty);
      Entry* own_notes = notes->from();
      for (const auto& [entry, kind] : {std::pair{notes, Kind::kNotes}, {milo, Kind::kMilo}, {weights, Kind::kWeights}}) {
        entry->Become(kind, songs, i, own_notes, own_milo);
      }
    }
    return true;
  }
  bool is_read_only() const override { return true; }
  void Dump(rex::string::StringBuffer* buffer) override { package_->Dump(buffer); }
  Entry* ResolvePath(const std::string_view path) override { return root_->ResolvePath(path); }
  const std::string& name() const override { return package_->name(); }
  uint32_t attributes() const override { return package_->attributes(); }
  uint32_t component_name_max_length() const override { return package_->component_name_max_length(); }
  uint32_t total_allocation_units() const override { return package_->total_allocation_units(); }
  uint32_t available_allocation_units() const override { return 0; }
  uint32_t sectors_per_allocation_unit() const override { return package_->sectors_per_allocation_unit(); }
  uint32_t bytes_per_sector() const override { return package_->bytes_per_sector(); }

 private:
  // "songs/a/b" as the package's folder and the name of the song's files.
  static std::pair<std::string, std::string> Split(std::string path) {
    std::replace(path.begin(), path.end(), '/', '\\');
    const size_t slash = path.rfind('\\');
    if (slash == std::string::npos) return {std::string(), path};
    return {path.substr(0, slash), path.substr(slash + 1)};
  }

  // The package's list, translated once in a session: the game mounts a package again and again.
  std::shared_ptr<const List> ListOf(SongEntry& dta) {
    static std::mutex mutex;
    static std::map<std::string, std::shared_ptr<const List>> lists;
    const std::string key =
        rex::path_to_utf8(package_->host_path()) + (REXCVAR_GET(rb2_polish_letters) ? "|1" : "|0");
    std::lock_guard lock(mutex);
    if (const auto known = lists.find(key); known != lists.end()) return known->second;
    const auto start = std::chrono::steady_clock::now();
    const Bytes data = ReadAll(*dta.from(), kMostNotes);
    auto list = std::make_shared<List>();
    int left_out = 0;
    list->dta = rb2::rb3::TranslateSongs(
        {reinterpret_cast<const char*>(data.data()), data.size()}, ListText,
        [&](const Song& song) {
          if (song.own) return true;
          const auto [folder, name] = Split(song.path);
          auto* place = static_cast<SongEntry*>(root_->ResolvePath(folder));
          SongEntry* audio = place ? place->Child(name + ".mogg") : nullptr;
          const char* reason = nullptr;
          if (!audio || !place->Child(name + ".mid")) {
            reason = "its files are not in the package";
          } else if (const Bytes first = ReadAll(*audio->from(), 1); first.empty() || first[0] > 0x0B) {
            reason = "its audio is encrypted for Rock Band 3";
          }
          if (!reason) return true;
          ++left_out;
          REXLOG_WARN("[rb3] {} left out: {}", song.path, reason);
          return false;
        },
        list->songs, package_->header().metadata.content_type == rex::system::XContentType::kMarketplaceContent
                         ? "rb3dlc"
                         : "ugc_plus");
    REXLOG_INFO("[rb3] {}: {} of its {} songs translated from Rock Band 3, in {:.0f} ms",
                rex::path_to_utf8(package_->host_path().filename()), list->songs.size(),
                list->songs.size() + size_t(left_out), Milliseconds(start));
    lists.emplace(key, list);
    return list;
  }

  std::unique_ptr<StfsContainerDevice> package_;
  std::unique_ptr<SongEntry> root_;
};

// Deluxe's own list of Rock Band 3's songs has a source that its texts do not name: rb_blitz, for blitz.
[[maybe_unused]] const bool g_registered = [] {
  using namespace rb2::scripts;
  OnRead([](PPCContext& ctx, uint8_t* base, std::string_view name, uint32_t script) {
    if (!IsFile(name, "rb3_metadata.dta") && !IsFile(name, "official_additional_metadata.dta")) return;
    const uint32_t blitz = Parse(ctx, base, "blitz");
    if (blitz == 0 || Count(base, blitz) != 1) return;
    int done = 0;
    for (uint32_t node; done < 1000 && (node = FindNode(base, script, "rb_blitz")) != 0; ++done) {
      Store32(base, node, Load32(base, NodeAt(base, blitz, 0)));
    }
    REXLOG_INFO("[rb3] {}: {} songs of Rock Band Blitz named", name, done);
  });
  return true;
}();

}  // namespace

namespace rb2 {

void SetUpRb3Songs(rex::system::KernelState* kernel_state) {
  if (!kernel_state || !kernel_state->content_manager() || !REXCVAR_GET(rb2_rb3_songs)) return;
  kernel_state->content_manager()->set_package_wrapper(
      [](std::unique_ptr<StfsContainerDevice> package) -> std::unique_ptr<Device> {
        if (package->header().metadata.execution_info.title_id != kRockBand3) return package;
        auto device = std::make_unique<SongDevice>(std::move(package));
        if (!device->Initialize()) return nullptr;
        return device;
      });
}

}  // namespace rb2
