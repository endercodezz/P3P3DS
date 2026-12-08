#pragma once
// Brings a Persona 3 Portable save (ULUS-10512) from a PSP or PPSSPP to P3P3DS,
// which keeps the same files without encryption (#111).
#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace p3p3ds::builder {

// Decrypts a PSP save file: a 16-byte header, then the data. `checksum` is the file's
// entry in PARAM.SFO (SAVEDATA_FILE_LIST). Empty if it does not match the file and key.
std::optional<std::vector<std::uint8_t>> decrypt_save(const std::vector<std::uint8_t> &file, const std::uint8_t key[16],
                                                      const std::uint8_t checksum[16]);

struct ImportedSave {
    std::string slot;   // folder name, e.g. ULUS10512DATA00
    std::string title;  // UTF-8, as the game's load list shows it
    std::string detail;
    bool replaced = false; // the slot's old save is now in <slot>.old
};

// The slot already has a save and `replace` was not set. Nothing was changed.
struct SlotOccupied : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// `source`: the save's folder (PARAM.SFO, P3PSAVE.BIN, pictures).
// `sd`: the SD card, or any folder that holds p3p3ds/.
// Throws std::runtime_error with a user-facing message.
ImportedSave import_save(const std::filesystem::path &source, const std::filesystem::path &sd, bool replace);

} // namespace p3p3ds::builder
