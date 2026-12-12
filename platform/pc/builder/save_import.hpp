#pragma once
// Moves a Persona 3 Portable save (ULUS-10512) between a PSP or PPSSPP and P3P3DS,
// which keeps the same files without encryption: import (#111) and export (#20).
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

// A save file encrypted as P3P writes it on a PSP (mode 5), and its SAVEDATA_FILE_LIST checksum.
struct EncryptedSave {
    std::vector<std::uint8_t> file; // 16-byte header, then the data
    std::uint8_t checksum[16];
};
// `header`: 16 random bytes (any value decrypts; the PSP makes them at random).
EncryptedSave encrypt_save(const std::vector<std::uint8_t> &plain, const std::uint8_t key[16], const std::uint8_t header[16]);

// A PSP PARAM.SFO for an encrypted save: the entries of a P3P3DS PARAM.SFO, SAVEDATA_FILE_LIST
// with P3PSAVE.BIN's checksum, and SAVEDATA_PARAMS saying mode 5 with its hashes.
std::vector<std::uint8_t> psp_param_sfo(const std::vector<std::uint8_t> &sfo, const std::uint8_t checksum[16]);

struct CopiedSave {
    std::string slot;   // folder name, e.g. ULUS10512DATA00
    std::string title;  // UTF-8, as the game's load list shows it
    std::string detail;
    bool replaced = false;  // the slot's old save is now in <slot>.old
    std::filesystem::path folder; // export: the folder written
};
using ImportedSave = CopiedSave;
using ExportedSave = CopiedSave;

// The slot already has a save and `replace` was not set. Nothing was changed.
struct SlotOccupied : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// `source`: the save's folder (PARAM.SFO, P3PSAVE.BIN, pictures).
// `sd`: the SD card, or any folder that holds p3p3ds/.
// Throws std::runtime_error with a user-facing message.
ImportedSave import_save(const std::filesystem::path &source, const std::filesystem::path &sd, bool replace);

// `source`: a P3P3DS save folder (p3p3ds/ms0/PSP/SAVEDATA/ULUS10512DATAnn on the SD card).
// `destination`: a memory stick or PPSSPP memstick folder, or its PSP/SAVEDATA folder.
// Writes an encrypted copy that a PSP or PPSSPP loads; the old save of that slot goes to
// <slot>.old. Throws as import_save.
ExportedSave export_save(const std::filesystem::path &source, const std::filesystem::path &destination, bool replace);

} // namespace p3p3ds::builder
