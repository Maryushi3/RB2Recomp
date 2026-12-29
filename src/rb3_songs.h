// rb2 - Rock Band 3's packages read as they are (rb3_songs.cpp, docs/rb3-packages.md).

#pragma once

namespace rex::system {
class KernelState;
}

namespace rb2 {

// Before the game starts: its packages of Rock Band 3 show Rock Band 2's files from then on (rb2_rb3_songs).
void SetUpRb3Songs(rex::system::KernelState* kernel_state);

}  // namespace rb2
