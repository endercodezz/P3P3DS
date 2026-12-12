// See save_import.hpp. The cipher is the PSP's sceChnnlsv module; its steps and constants are
// documented by uOFW src/kd/chnnlsv, the file layout by PSPSDK samples/savedata. The export side
// follows the save path of PPSSPP Core/Dialog/SavedataParam.cpp (EncryptData, UpdateHash) and
// Core/HLE/sceChnnlsv.cpp (sceSdCipherInit, sceSdMacFinal) as behaviour reference.
#include "save_import.hpp"
#include "game_prep.hpp"
#include "p3p3ds/sfo.hpp"
#include "psp_eboot.hpp"
#include "savedata.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <random>

namespace fs = std::filesystem;

namespace p3p3ds::builder {
namespace {

using Block = std::array<std::uint8_t, 16>;
using Bytes = std::vector<std::uint8_t>;

// One generation of the save format. The first three are keys of the PSP's KIRK chip,
// the others are constants of sceChnnlsv.
struct Generation {
    Block checksum_key, header_key, data_key;
    Block checksum_mask, header_mask_in, header_mask_out;
    bool uses_game_key;
};
constexpr Generation kGenerations[] = {
    // Mode 5 (SDK 4 and later): what P3P writes on a PSP and in current PPSSPP versions.
    {{0x32, 0x29, 0x5B, 0xD5, 0xEA, 0xF7, 0xA3, 0x42, 0x16, 0xC8, 0x8E, 0x48, 0xFF, 0x50, 0xD3, 0x71},
     {0x5D, 0xC7, 0x11, 0x39, 0xD0, 0x19, 0x38, 0xBC, 0x02, 0x7F, 0xDD, 0xDC, 0xB0, 0x83, 0x7D, 0x9D},
     {0x03, 0xB3, 0x02, 0xE8, 0x5F, 0xF3, 0x81, 0xB1, 0x3B, 0x8D, 0xAA, 0x2A, 0x90, 0xFF, 0x5E, 0x61},
     {0xCB, 0x15, 0xF4, 0x07, 0xF9, 0x6A, 0x52, 0x3C, 0x04, 0xB9, 0xB2, 0xEE, 0x5C, 0x53, 0xFA, 0x86},
     {0xEC, 0x6D, 0x29, 0x59, 0x26, 0x35, 0xA5, 0x7F, 0x97, 0x2A, 0x0D, 0xBC, 0xA3, 0x26, 0x33, 0x00},
     {0x70, 0x44, 0xA3, 0xAE, 0xEF, 0x5D, 0xA5, 0xF2, 0x85, 0x7F, 0xF2, 0xD6, 0x94, 0xF5, 0x36, 0x3B},
     true},
    // Modes 3 and 1: older PPSSPP versions.
    {{0x84, 0x85, 0xC8, 0x48, 0x75, 0x08, 0x43, 0xBC, 0x9B, 0x9A, 0xEC, 0xA7, 0x9C, 0x7F, 0x60, 0x18},
     {0xC8, 0x71, 0xFD, 0xB3, 0xBC, 0xC5, 0xD2, 0xF2, 0xE2, 0xD7, 0x72, 0x9D, 0xDF, 0x82, 0x68, 0x82},
     {0x1C, 0x9B, 0xC4, 0x90, 0xE3, 0x06, 0x64, 0x81, 0xFA, 0x59, 0xFD, 0xB6, 0x00, 0xBB, 0x28, 0x70},
     {0xFA, 0xAA, 0x50, 0xEC, 0x2F, 0xDE, 0x54, 0x93, 0xAD, 0x14, 0xB2, 0xCE, 0xA5, 0x30, 0x05, 0xDF},
     {0xD8, 0xC0, 0xB0, 0xF3, 0x3E, 0x6B, 0x76, 0x85, 0xFD, 0xFB, 0x4D, 0x7D, 0x45, 0x1E, 0x92, 0x03},
     {0x36, 0xA5, 0x3E, 0xAC, 0xC5, 0x26, 0x9E, 0xA3, 0x83, 0xD9, 0xEC, 0x25, 0x6C, 0x48, 0x48, 0x72},
     true},
    {{0x98, 0x02, 0xC4, 0xE6, 0xEC, 0x9E, 0x9E, 0x2F, 0xFC, 0x63, 0x4C, 0xE4, 0x2F, 0xBB, 0x46, 0x68},
     {0x99, 0x24, 0x4C, 0xD2, 0x58, 0xF5, 0x1B, 0xCB, 0xB0, 0x61, 0x9C, 0xA7, 0x38, 0x30, 0x07, 0x5F},
     {0xAF, 0xFE, 0x8E, 0xB1, 0x3D, 0xD1, 0x7E, 0xD8, 0x0A, 0x61, 0x24, 0x1C, 0x95, 0x92, 0x56, 0xB6},
     {}, {}, {}, false},
};
const Generation &kMode5 = kGenerations[0], &kMode1 = kGenerations[2];

void mix(std::uint8_t *to, const std::uint8_t *with, std::size_t size = 16) {
    for (std::size_t i = 0; i < size; ++i) to[i] ^= with[i];
}

// AES-CMAC (RFC 4493) of whole blocks, then the format's mask and, if given, the game's key
// (sceSdMacFinal; PARAM.SFO hashes have no game key).
Block save_checksum(const Generation &g, Bytes data, const std::uint8_t *game_key) {
    const Block zero{};
    const auto l = aes128_cbc_encrypt(g.checksum_key.data(), zero.data(), 16);
    Block subkey;
    for (std::size_t i = 0; i < 16; ++i) subkey[i] = static_cast<std::uint8_t>((l[i] << 1) | (i < 15 ? l[i + 1] >> 7 : 0));
    if (l[0] & 0x80) subkey[15] ^= 0x87;
    mix(&data[data.size() - 16], subkey.data());
    data = aes128_cbc_encrypt(g.checksum_key.data(), data.data(), data.size());
    Block out;
    std::memcpy(out.data(), &data[data.size() - 16], 16);
    mix(out.data(), g.checksum_mask.data());
    if (g.uses_game_key && game_key) {
        mix(out.data(), game_key);
        std::memcpy(out.data(), aes128_cbc_encrypt(g.checksum_key.data(), out.data(), 16).data(), 16);
    }
    return out;
}

Bytes read_file(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    return Bytes((std::istreambuf_iterator<char>(in)), {});
}

void write_file(const fs::path &path, const Bytes &bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close(); // reports errors of the last flush
    if (!out) throw std::runtime_error("Cannot write to the SD card. Is it full or write-protected?");
}

// XORs `data` (whole blocks) with the save's key stream, which the file's 16-byte header selects:
// the CBC decryption of numbered blocks, 12 bytes of a base from the header, then 1, 2, 3...
// The same step encrypts and decrypts (sceSdCipherUpdate).
void apply_key_stream(const Generation &g, const std::uint8_t *file_header, const std::uint8_t *game_key, Bytes &data) {
    Block header;
    std::memcpy(header.data(), file_header, 16);
    if (g.uses_game_key) mix(header.data(), game_key);
    mix(header.data(), g.header_mask_in.data());
    auto base = aes128_cbc_decrypt(g.header_key.data(), header.data(), 16);
    mix(base.data(), g.header_mask_out.data());
    Bytes stream(data.size());
    for (std::size_t at = 0; at < stream.size(); at += 16) {
        const auto n = static_cast<std::uint32_t>(at / 16 + 1);
        std::memcpy(&stream[at], base.data(), 12);
        for (std::size_t i = 0; i < 4; ++i) stream[at + 12 + i] = static_cast<std::uint8_t>(n >> (8 * i));
    }
    stream = aes128_cbc_decrypt(g.data_key.data(), stream.data(), stream.size());
    mix(data.data(), stream.data(), data.size());
}

Bytes padded_to_block(Bytes data) {
    data.resize((data.size() + 15) / 16 * 16, 0);
    return data;
}

fs::path with_suffix(fs::path path, const char *suffix) { return path += suffix; }

bool is_slot(const std::string &name) {
    const std::string prefix = profile::kSaveSlotPrefix;
    auto digit = [&](std::size_t i) { return name[i] >= '0' && name[i] <= '9'; };
    return name.size() == prefix.size() + 2 && name.compare(0, prefix.size(), prefix) == 0 && digit(prefix.size()) && digit(prefix.size() + 1);
}

} // namespace

std::optional<Bytes> decrypt_save(const Bytes &file, const std::uint8_t key[16], const std::uint8_t checksum[16]) {
    if (file.size() <= 16) return {};
    const Bytes padded = padded_to_block(file);
    for (const auto &g : kGenerations) {
        const Block sum = save_checksum(g, padded, key);
        if (std::memcmp(sum.data(), checksum, 16) != 0) continue;
        Bytes out(padded.begin() + 16, padded.end());
        apply_key_stream(g, file.data(), key, out);
        out.resize(file.size() - 16);
        return out;
    }
    return {};
}

EncryptedSave encrypt_save(const Bytes &plain, const std::uint8_t key[16], const std::uint8_t header[16]) {
    // sceSdCipherInit makes the header from 16 random bytes; any header selects a valid key
    // stream, and the PSP reads it back the same way. The tail of the last block is zero before
    // the checksum, as in EncryptData.
    Bytes data = padded_to_block(plain);
    apply_key_stream(kMode5, header, key, data);
    std::fill(data.begin() + static_cast<std::ptrdiff_t>(plain.size()), data.end(), std::uint8_t{0});
    data.insert(data.begin(), header, header + 16);
    EncryptedSave out;
    const Block sum = save_checksum(kMode5, data, key);
    std::memcpy(out.checksum, sum.data(), 16);
    data.resize(plain.size() + 16);
    out.file = std::move(data);
    return out;
}

Bytes psp_param_sfo(const Bytes &sfo, const std::uint8_t checksum[16]) {
    std::map<std::string, std::string> strings = sfo::strings(sfo);
    std::map<std::string, std::uint32_t> ints;
    for (const auto &e : sfo::parse(sfo))
        if (e.format == sfo::kFormatInt32 && e.size == 4)
            ints[e.key] = static_cast<std::uint32_t>(sfo[e.at] | sfo[e.at + 1] << 8 | sfo[e.at + 2] << 16) | std::uint32_t{sfo[e.at + 3]} << 24;
    strings.try_emplace("CATEGORY", "MS");
    // 99 entries of 32 bytes: name[13], checksum[16], 3 unused (FILE_LIST_COUNT_MAX in PPSSPP).
    Bytes list(99 * 32), params(128);
    std::memcpy(list.data(), profile::kSaveFile, sizeof profile::kSaveFile);
    std::memcpy(&list[13], checksum, 16);
    Bytes out = sfo::write(strings, ints, {{"SAVEDATA_FILE_LIST", list}, {"SAVEDATA_PARAMS", params}});

    // UpdateHash for mode 5, over the file padded to whole blocks, each hash over the result of the
    // last. +0x20 holds a hash under the console's own fuse key (sceSdMacFinal mode 6), which no
    // PC tool can make; it stays zero. PPSSPP reads only byte 0 (GetSaveCryptMode).
    const auto at = sfo::find(out, "SAVEDATA_PARAMS")->at;
    out[at] = 0x01 | 0x40;
    auto hash_into = [&](const Generation &g, std::size_t offset) {
        const Block h = save_checksum(g, padded_to_block(out), nullptr);
        std::memcpy(&out[at + offset], h.data(), 16);
    };
    hash_into(kMode5, 0x70);
    hash_into(kMode1, 0x10);
    return out;
}

namespace {

// Writes `files` and the source's pictures to `target`: a complete copy first, then the folders
// are swapped, so a full card leaves the old save (in <target>.old). Returns whether there was one.
bool install_folder(const fs::path &source, const fs::path &target, const std::vector<std::pair<const char *, const Bytes *>> &files,
                    bool replace, const std::string &occupied_message, const char *same_message) {
    std::error_code ec;
    const bool occupied = fs::exists(target, ec);
    if (occupied && fs::equivalent(source, target, ec)) throw std::runtime_error(same_message);
    if (occupied && !replace) throw SlotOccupied(occupied_message);

    const auto fresh = with_suffix(target, ".new"), old = with_suffix(target, ".old");
    try {
        fs::remove_all(fresh);
        fs::create_directories(fresh);
        for (const auto &[name, bytes] : files) write_file(fresh / name, *bytes);
        for (const char *name : {"ICON0.PNG", "ICON1.PMF", "PIC1.PNG", "SND0.AT3"})
            if (const auto extra = read_file(source / name); !extra.empty()) write_file(fresh / name, extra);
        if (occupied) {
            fs::remove_all(old);
            fs::rename(target, old);
        }
        fs::rename(fresh, target, ec);
        if (ec) {
            if (occupied) fs::rename(old, target);
            throw std::runtime_error("Cannot write to the SD card. Is it full or write-protected?");
        }
    } catch (const fs::filesystem_error &) {
        fs::remove_all(fresh, ec);
        throw std::runtime_error("Cannot write to the SD card. Is it full or write-protected?");
    } catch (...) {
        fs::remove_all(fresh, ec);
        throw;
    }
    return occupied;
}

// The slot of a save folder: its own name if that is a slot, as on a PSP (players rename the
// folder to move a save to another slot), otherwise SAVEDATA_DIRECTORY of its PARAM.SFO.
std::string slot_of(const fs::path &folder, const std::string &sfo_directory) {
    const auto name8 = (folder.has_filename() ? folder : folder.parent_path()).filename().u8string();
    if (const std::string name(name8.begin(), name8.end()); is_slot(name)) return name;
    return sfo_directory;
}

} // namespace

ImportedSave import_save(const fs::path &source, const fs::path &sd, bool replace) {
    auto sfo = read_file(source / "PARAM.SFO");
    auto data = read_file(source / profile::kSaveFile);
    if (sfo.empty() || data.empty())
        throw std::runtime_error("This folder has no Persona 3 Portable save. Choose the save's own folder, for example "
                                 "PSP/SAVEDATA/ULUS10512DATA00.");
    ImportedSave result;
    result.slot = sfo_string(sfo, "SAVEDATA_DIRECTORY");
    result.title = sfo_string(sfo, "SAVEDATA_TITLE");
    result.detail = sfo_string(sfo, "SAVEDATA_DETAIL");
    if (!is_slot(result.slot)) throw std::runtime_error("This save is not from the North American version of the game (ULUS-10512).");
    result.slot = slot_of(source, result.slot);

    // Byte 0 of SAVEDATA_PARAMS tells how the save is protected. 0 or no entry: PPSSPP with
    // encryption turned off, or P3P3DS itself.
    const auto params = sfo_find(sfo, "SAVEDATA_PARAMS");
    if (params.size && sfo[params.at] != 0) {
        const auto list = sfo_find(sfo, "SAVEDATA_FILE_LIST"); // 32 bytes each: name[13], checksum[16], 3 unused
        std::optional<Bytes> plain;
        for (std::size_t e = list.at; e + 32 <= list.at + list.size && !plain; e += 32)
            if (std::strncmp(reinterpret_cast<const char *>(&sfo[e]), profile::kSaveFile, 13) == 0)
                plain = decrypt_save(data, profile::kSaveKey, &sfo[e + 13]);
        if (!plain) throw std::runtime_error("The save is damaged: its checksum does not match.");
        data = std::move(*plain);
        // The copy is no longer encrypted. PPSSPP checks this too, if the save goes back there.
        std::fill_n(sfo.begin() + static_cast<std::ptrdiff_t>(params.at), params.size, std::uint8_t{0});
    }
    // Allow a file padded to whole blocks; the game's buffer has exactly kSaveSize bytes.
    if (data.size() > (profile::kSaveSize + 15) / 16 * 16) throw std::runtime_error("The save has an unexpected size.");
    if (data.size() > profile::kSaveSize) data.resize(profile::kSaveSize);

    std::error_code ec;
    if (!fs::is_directory(sd / "p3p3ds", ec))
        throw std::runtime_error("There is no p3p3ds folder here. Choose the SD card that P3P3DS is installed on.");
    const fs::path target = sd / "p3p3ds" / "ms0" / "PSP" / "SAVEDATA" / result.slot;
    result.replaced = install_folder(source, target, {{profile::kSaveFile, &data}, {"PARAM.SFO", &sfo}}, replace,
                                     "The SD card already has a save in slot " + result.slot + ".", "This save is already on the SD card.");
    return result;
}

ExportedSave export_save(const fs::path &source, const fs::path &destination, bool replace) {
    const auto sfo = read_file(source / "PARAM.SFO");
    const auto data = read_file(source / profile::kSaveFile);
    if (sfo.empty() || data.empty())
        throw std::runtime_error("This folder has no Persona 3 Portable save. Choose the save's own folder on the SD card, for "
                                 "example p3p3ds/ms0/PSP/SAVEDATA/ULUS10512DATA00.");
    ExportedSave result;
    result.slot = sfo_string(sfo, "SAVEDATA_DIRECTORY");
    result.title = sfo_string(sfo, "SAVEDATA_TITLE");
    result.detail = sfo_string(sfo, "SAVEDATA_DETAIL");
    if (!is_slot(result.slot)) throw std::runtime_error("This save is not from the North American version of the game (ULUS-10512).");
    result.slot = slot_of(source, result.slot);
    if (const auto params = sfo_find(sfo, "SAVEDATA_PARAMS"); params.size && sfo[params.at] != 0)
        throw std::runtime_error("This save is already encrypted: it comes from a PSP or PPSSPP and can be copied there as it is.");
    if (data.size() > profile::kSaveSize) throw std::runtime_error("The save has an unexpected size.");

    // A memory stick (or PPSSPP's memstick folder) or its PSP/SAVEDATA folder.
    std::error_code ec;
    fs::path saves = destination;
    if (fs::is_directory(destination / "PSP" / "SAVEDATA", ec)) saves = destination / "PSP" / "SAVEDATA";
    if (!fs::is_directory(saves, ec))
        throw std::runtime_error("This folder does not exist. Choose PSP/SAVEDATA on the memory stick, or PPSSPP's "
                                 "memstick/PSP/SAVEDATA folder.");

    std::array<std::uint8_t, 16> header;
    std::random_device random;
    for (auto &b : header) b = static_cast<std::uint8_t>(random());
    const auto encrypted = encrypt_save(data, profile::kSaveKey, header.data());
    const auto param_sfo = psp_param_sfo(sfo, encrypted.checksum);
    result.folder = saves / result.slot;
    result.replaced = install_folder(source, result.folder, {{profile::kSaveFile, &encrypted.file}, {"PARAM.SFO", &param_sfo}}, replace,
                                     "This folder already has a save in slot " + result.slot + ".", "This save is already in this folder.");
    return result;
}

} // namespace p3p3ds::builder
