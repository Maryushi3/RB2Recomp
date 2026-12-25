// rb2 - pro drums: what the user data's folder pro_drums adds (docs/pro-drums.md): the tom markers of songs charted
// without them, and a model for the cymbals' notes.
//
// The Rock Band Network's first songs were charted before Rock Band 3, most without telling cymbals from toms. The
// community has added the markers since, as song updates of Rock Band 3 Deluxe: <song>_update.mid, whose tracks replace
// the song's. Of those in the folder pro_drums of the user data only PART DRUMS' notes 110 to 112 are used: the notes,
// and so the scores, stay the song's own.

#include "pro_drums.h"

#include <rex/filesystem/devices/host_path_device.h>
#include <rex/filesystem/vfs.h>
#include <rex/logging.h>
#include <rex/string.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <system_error>

namespace {

constexpr uintmax_t kLargest = 16u << 20;
constexpr int32_t kEarly = 5;  // ticks of 480: where the update's notes were moved a little, its markers start late

constexpr char kLink[] = "rb2prodrums:", kDevice[] = "\\Device\\Rb2ProDrumsFiles";
constexpr struct {
  std::string_view game;
  const char* own;
} kTextures[] = {{"game:\\gen\\rb2_cymbal.png_xbox", "rb2prodrums:\\rb2_cymbal.png_xbox"},
                 {"game:\\gen\\rb2_cymbal_ems.png_xbox", "rb2prodrums:\\rb2_cymbal_ems.png_xbox"},
                 {"game:\\gen\\rb2_cymbal_norm.png_xbox", "rb2prodrums:\\rb2_cymbal_norm.png_xbox"}};
constexpr uint32_t kMostVertices = 1000, kMostFaces = 508;  // up to 43 notes are one draw of at most 65535 indices

std::filesystem::path g_folder;
std::vector<rb2::CymbalModel> g_models;

// "RB2CYM1\0", then each model: the counts of its vertices and faces, the vertices (8 floats), the faces (3 indices).
std::vector<rb2::CymbalModel> ReadModels(const std::filesystem::path& path) {
  std::ifstream file(path, std::ios::binary);
  char magic[8] = {};
  if (!file.read(magic, sizeof(magic)) || std::memcmp(magic, "RB2CYM1", 8) != 0) return {};
  std::vector<rb2::CymbalModel> models(rb2::kCymbalModels);
  for (rb2::CymbalModel& model : models) {
    uint32_t counts[2];
    if (!file.read(reinterpret_cast<char*>(counts), sizeof(counts)) || counts[0] == 0 || counts[0] > kMostVertices ||
        counts[1] == 0 || counts[1] > kMostFaces) {
      return {};
    }
    model.vertices.resize(counts[0]);
    model.indices.resize(counts[1] * 3);
    file.read(reinterpret_cast<char*>(model.vertices.data()), std::streamsize(counts[0] * sizeof(rb2::CymbalVertex)));
    file.read(reinterpret_cast<char*>(model.indices.data()), std::streamsize(model.indices.size() * sizeof(uint16_t)));
    if (!file || std::any_of(model.indices.begin(), model.indices.end(),
                             [&](uint16_t index) { return index >= counts[0]; })) {
      return {};
    }
  }
  return models;
}
}  // namespace

namespace rb2 {

void SetUpProDrumsFiles(rex::filesystem::VirtualFileSystem* file_system, const std::filesystem::path& user_data_root) {
  if (!file_system || user_data_root.empty()) return;
  const auto folder = user_data_root / "pro_drums";
  std::error_code error;
  if (!std::filesystem::is_directory(folder, error)) return;
  g_folder = folder;
  for (const char* name : {"rb2_cymbal.png_xbox", "rb2_cymbal_ems.png_xbox", "rb2_cymbal_norm.png_xbox"}) {
    if (!std::filesystem::exists(folder / name, error)) return;
  }
  std::vector<CymbalModel> models = ReadModels(folder / "cymbals.mesh");
  auto device = std::make_unique<rex::filesystem::HostPathDevice>(kDevice, folder, true);
  if (models.empty() || !device->Initialize() || !file_system->RegisterDevice(std::move(device))) {
    REXLOG_WARN("[pro drums] the cymbals' model in {} cannot be used", folder.string());
    return;
  }
  file_system->RegisterSymbolicLink(kLink, kDevice);
  g_models = std::move(models);
}

const std::vector<CymbalModel>& CymbalModels() { return g_models; }

const char* ProDrumsFile(std::string_view name) {
  if (g_models.empty()) return nullptr;
  for (const auto& texture : kTextures) {
    if (rex::string::utf8_equal_case(name, texture.game)) return texture.own;
  }
  return nullptr;
}

std::vector<TomMarker> TomMarkers(std::span<const uint8_t> mid) {
  std::vector<TomMarker> markers;
  auto big = [&](size_t at) {
    return uint32_t(mid[at]) << 24 | uint32_t(mid[at + 1]) << 16 | uint32_t(mid[at + 2]) << 8 | uint32_t(mid[at + 3]);
  };
  if (mid.size() < 14 || std::memcmp(mid.data(), "MThd", 4) != 0) return markers;
  for (size_t at = 14; at + 8 <= mid.size();) {
    const size_t begin = at + 8, end = std::min<size_t>(mid.size(), begin + big(at + 4));
    at = end;
    size_t p = begin;
    auto number = [&] {
      uint32_t value = 0;
      while (p < end) {
        const uint8_t byte = mid[p++];
        value = value << 7 | (byte & 0x7F);
        if (byte < 0x80) break;
      }
      return value;
    };
    bool drums = false;
    uint8_t status = 0;
    int32_t tick = 0;
    while (p < end) {
      tick += int32_t(number());
      if (p >= end) break;
      if (mid[p] == 0xFF) {
        if (p + 1 >= end) break;
        const uint8_t kind = mid[p + 1];
        p += 2;
        const size_t length = std::min<size_t>(number(), end - p);
        if (kind == 3) {
          drums = std::string_view(reinterpret_cast<const char*>(mid.data() + p), length) == "PART DRUMS";
        }
        p += length;
      } else if (mid[p] == 0xF0 || mid[p] == 0xF7) {
        ++p;
        const size_t length = std::min<size_t>(number(), end - p);
        p += length;
      } else {
        if (mid[p] & 0x80) status = mid[p++];
        const uint8_t kind = status >> 4;
        if (kind < 8) break;  // not an event: a damaged track
        const size_t length = kind == 12 || kind == 13 ? 1 : 2;
        if (p + length > end) break;
        if (drums && (kind == 8 || kind == 9) && mid[p] >= 110 && mid[p] <= 112) {
          markers.push_back({tick, mid[p] - 108, kind == 9 && mid[p + 1] != 0});
        }
        p += length;
      }
    }
  }
  // In order, and at one tick what ends before what starts.
  std::stable_sort(markers.begin(), markers.end(), [](const TomMarker& a, const TomMarker& b) {
    return a.tick != b.tick ? a.tick < b.tick : a.on < b.on;
  });
  if (std::none_of(markers.begin(), markers.end(), [](const TomMarker& m) { return m.on; })) markers.clear();
  return markers;
}

std::vector<TomMarker> AddedTomMarkers(std::string_view song) {
  // The song's name comes from a package: a plain file name only.
  if (g_folder.empty() || song.empty() || !std::all_of(song.begin(), song.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
      })) {
    return {};
  }
  const auto path = g_folder / (std::string(song) + "_update.mid");
  std::error_code error;
  const uintmax_t size = std::filesystem::file_size(path, error);
  if (error || size > kLargest) return {};
  std::ifstream file(path, std::ios::binary);
  const std::vector<char> data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  std::vector<TomMarker> markers = TomMarkers({reinterpret_cast<const uint8_t*>(data.data()), data.size()});
  for (TomMarker& marker : markers) marker.tick = std::max(0, marker.tick - kEarly);
  return markers;
}

}  // namespace rb2