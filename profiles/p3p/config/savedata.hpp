#pragma once
#include <cstddef>
#include <cstdint>

namespace p3p3ds::profile {

// [VERIFIED] ULUS-10512, PC runner: the sceUtilitySavedata request of the LOAD GAME list
// (size 0x600, secureVersion 0). The game passes this key before a slot is chosen, so it is
// the same for all slots.
inline constexpr std::uint8_t kSaveKey[16] = {0x93, 0x0F, 0x00, 0x20, 0xA7, 0x03, 0x00, 0x10,
                                              0xF5, 0x05, 0x00, 0x60, 0x34, 0x0C, 0x00, 0x30};
// [VERIFIED] The same request: file name, slot folders ULUS10512DATA00.. and buffer size.
inline constexpr char kSaveFile[] = "P3PSAVE.BIN";
inline constexpr char kSaveSlotPrefix[] = "ULUS10512DATA";
inline constexpr std::size_t kSaveSize = 0x159B4;

} // namespace p3p3ds::profile
