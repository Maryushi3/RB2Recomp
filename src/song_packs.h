// rb2 - the packs of imported songs in the song list (docs/song-import.md).

#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace rex::filesystem {
class VirtualFileSystem;
}

namespace rb2 {

// Before the guest starts: finds the packs of the installed packages.
void SetUpSongPacks(rex::filesystem::VirtualFileSystem* file_system, const std::filesystem::path& user_data_root);

// The file to open instead of `name`, for the packs' pictures; empty for any other.
std::string SongPackFile(std::string_view name);

}  // namespace rb2
