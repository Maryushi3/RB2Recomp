// rb2 - Rock Band 2 Deluxe (src/deluxe.cpp, docs/deluxe.md).
#pragma once

#include <filesystem>

namespace rex::filesystem {
class VirtualFileSystem;
}

namespace rb2 {

// Deluxe's settings file kept in the user data folder instead of the game's, which is read-only (once, before the game
// starts; from Rb2App::OnPostSetup).
void SetUpDeluxeSettings(rex::filesystem::VirtualFileSystem* file_system, const std::filesystem::path& user_data_root);

}  // namespace rb2