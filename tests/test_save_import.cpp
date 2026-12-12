// Builder save import and export (platform/pc/builder/save_import.cpp): the PSP save cipher
// against files encrypted by an independent implementation (PPSSPP's, run once outside this
// repository), import_save and export_save on synthetic folders.
// P3P3DS_REAL_SAVE=<folder of a PSP or PPSSPP save> also checks a real save (never committed):
// decrypting and encrypting it again with its own header gives the same file and checksum.
#include "p3p3ds/sfo.hpp"
#include "save_import.hpp"
#include "savedata.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>

namespace fs = std::filesystem;
using namespace p3p3ds;
using namespace p3p3ds::builder;
using Bytes = std::vector<std::uint8_t>;

namespace {

int failures = 0;
void check(bool ok, const char *what) {
    if (!ok) { std::printf("FAIL: %s\n", what); ++failures; }
}

Bytes hex(const std::string &s) {
    Bytes out;
    for (std::size_t i = 0; i + 1 < s.size(); i += 2) out.push_back(static_cast<std::uint8_t>(std::stoul(s.substr(i, 2), nullptr, 16)));
    return out;
}
Bytes bytes(const std::string &s) { return Bytes(s.begin(), s.end()); }
Bytes read(const fs::path &p) {
    std::ifstream in(p, std::ios::binary);
    return Bytes((std::istreambuf_iterator<char>(in)), {});
}
void write(const fs::path &p, const Bytes &b) {
    std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char *>(b.data()), static_cast<std::streamsize>(b.size()));
}

const std::string kPlain = "P3P3DS test save, 43 bytes, not whole block";
struct Vector { const char *what, *checksum, *file; };
const Vector kVectors[] = {
    {"mode 5", "b03d4649f67c5c486d1b766c8ce5bc44",
     "0fc117a69c67e6da8e2c4f2d1f2b36aa9dba1cb17a686bf65405f33016e0dca23fc2c88798157fc216c88fec913ba4e58a25332815482fa009b79b"},
    {"mode 3", "7546749ae8deeb6d4a832c70a01cd519",
     "afe3dc8ac51ab19b7099694e64d08c0b5846e2b3cdf29a635c4225db7a3a06aec2657f6db980d3db3ee78ac44bc9c18d3fc16e343784f54408c55b"},
    {"mode 1", "123d70a3ea7da9a5987ec83eed3c36c6",
     "c46d55c69d9f0982be85f45faa4c419c1bc261839419ebe87c7a3bf2bfdfa81b8e4d028f3a383697112015ad6805423a81956357caea30141f91bf"},
};

// PARAM.SFO with string (0x0204) and binary (0x0004) entries.
Bytes make_sfo(const std::vector<std::pair<std::string, Bytes>> &entries) {
    Bytes index, keys, values;
    auto put = [](Bytes &b, std::size_t v, int n) { for (int i = 0; i < n; ++i) b.push_back(static_cast<std::uint8_t>(v >> (8 * i))); };
    for (const auto &[key, value] : entries) {
        put(index, keys.size(), 2);
        put(index, key == "SAVEDATA_PARAMS" || key == "SAVEDATA_FILE_LIST" ? 0x0004 : 0x0204, 2);
        put(index, value.size(), 4);
        put(index, value.size(), 4);
        put(index, values.size(), 4);
        keys.insert(keys.end(), key.begin(), key.end());
        keys.push_back(0);
        values.insert(values.end(), value.begin(), value.end());
    }
    Bytes out = {0, 'P', 'S', 'F', 1, 1, 0, 0};
    put(out, 20 + index.size(), 4);
    put(out, 20 + index.size() + keys.size(), 4);
    put(out, entries.size(), 4);
    for (const auto *part : {&index, &keys, &values}) out.insert(out.end(), part->begin(), part->end());
    return out;
}

Bytes save_sfo(const std::string &directory, std::uint8_t protection, const Bytes &checksum) {
    Bytes params(128), list(64);
    params[0] = protection;
    params[16] = 0xAB; // a PSP keeps more checksums here
    const std::string file = profile::kSaveFile, other = "OTHER.BIN";
    std::copy(other.begin(), other.end(), list.begin());
    std::copy(file.begin(), file.end(), list.begin() + 32);
    std::copy(checksum.begin(), checksum.end(), list.begin() + 32 + 13);
    return make_sfo({{"SAVEDATA_DETAIL", bytes("LV 1")}, {"SAVEDATA_DIRECTORY", bytes(directory)}, {"SAVEDATA_FILE_LIST", list},
                     {"SAVEDATA_PARAMS", params}, {"SAVEDATA_TITLE", bytes("4/7 Dorm")}});
}

// The message of the exception import_save throws, or "" if it succeeds.
std::string error_of(const fs::path &source, const fs::path &sd, bool replace = false) {
    try { import_save(source, sd, replace); } catch (const std::exception &e) { return e.what(); }
    return {};
}
std::string export_error_of(const fs::path &source, const fs::path &to, bool replace = false) {
    try { export_save(source, to, replace); } catch (const std::exception &e) { return e.what(); }
    return {};
}

Bytes value_of(const Bytes &sfo, const char *key) {
    const auto e = sfo::find(sfo, key);
    return e ? Bytes(sfo.begin() + static_cast<std::ptrdiff_t>(e->at), sfo.begin() + static_cast<std::ptrdiff_t>(e->at + e->size)) : Bytes{};
}

// A PSP or PPSSPP save: decrypt it, encrypt it again with its own header.
void check_real_save(const fs::path &folder) {
    const auto file = read(folder / profile::kSaveFile), sfo = read(folder / "PARAM.SFO");
    const auto list = value_of(sfo, "SAVEDATA_FILE_LIST");
    check(file.size() > 16 && list.size() >= 32 && std::strncmp(reinterpret_cast<const char *>(list.data()), profile::kSaveFile, 13) == 0,
          "real save: P3PSAVE.BIN is in the file list");
    if (failures) return;
    const auto plain = decrypt_save(file, profile::kSaveKey, &list[13]);
    check(plain && plain->size() == profile::kSaveSize, "real save: decrypts");
    if (!plain) return;
    const auto again = encrypt_save(*plain, profile::kSaveKey, file.data());
    check(again.file == file, "real save: encrypting again gives the same file");
    check(std::memcmp(again.checksum, &list[13], 16) == 0, "real save: and the same checksum");
    std::printf("real save %s: %zu bytes, mode byte %02x\n", folder.filename().string().c_str(), file.size(),
                value_of(sfo, "SAVEDATA_PARAMS").empty() ? 0 : value_of(sfo, "SAVEDATA_PARAMS")[0]);
}

} // namespace

int main() {
    for (const auto &v : kVectors) {
        const auto plain = decrypt_save(hex(v.file), profile::kSaveKey, hex(v.checksum).data());
        check(plain && *plain == bytes(kPlain), v.what);
        auto damaged = hex(v.file);
        damaged[40] ^= 1;
        check(!decrypt_save(damaged, profile::kSaveKey, hex(v.checksum).data()), "a changed byte is found");
    }
    const std::uint8_t other_key[16] = {1};
    check(!decrypt_save(hex(kVectors[0].file), other_key, hex(kVectors[0].checksum).data()), "another game's key is refused");
    check(!decrypt_save(Bytes(16), profile::kSaveKey, hex(kVectors[0].checksum).data()), "a file without data is refused");

    // Encryption: with the header of PPSSPP's mode 5 file, the same file and checksum.
    {
        const auto vector = hex(kVectors[0].file);
        const auto again = encrypt_save(bytes(kPlain), profile::kSaveKey, vector.data());
        check(again.file == vector && Bytes(again.checksum, again.checksum + 16) == hex(kVectors[0].checksum), "encrypt: PPSSPP's mode 5 file");
        const std::uint8_t header[16] = {9, 8, 7, 6, 5, 4, 3, 2, 1};
        const Bytes full(profile::kSaveSize, 0x5A);
        const auto enc = encrypt_save(full, profile::kSaveKey, header);
        const auto dec = decrypt_save(enc.file, profile::kSaveKey, enc.checksum);
        check(enc.file.size() == full.size() + 16 && dec && *dec == full, "encrypt: a whole save round-trips");
    }
    if (const char *real = std::getenv("P3P3DS_REAL_SAVE")) check_real_save(real);

    const fs::path root = fs::temp_directory_path() / "p3p3ds_save_import_test", source = root / "psp", sd = root / "sd";
    const fs::path saves = sd / "p3p3ds" / "ms0" / "PSP" / "SAVEDATA", slot = saves / "ULUS10512DATA03";
    fs::remove_all(root);
    fs::create_directories(source);
    fs::create_directories(sd);
    check(error_of(source, sd).find("has no Persona 3 Portable save") != std::string::npos, "empty folder");

    const auto encrypted = hex(kVectors[0].file);
    const auto sfo = save_sfo("ULUS10512DATA03", 0x41, hex(kVectors[0].checksum));
    write(source / "PARAM.SFO", sfo);
    write(source / profile::kSaveFile, encrypted);
    write(source / "ICON0.PNG", bytes("icon"));
    check(error_of(source, sd).find("no p3p3ds folder") != std::string::npos, "not a P3P3DS card");
    fs::create_directories(sd / "p3p3ds");

    const auto save = import_save(source, sd, false);
    check(save.slot == "ULUS10512DATA03" && save.title == "4/7 Dorm" && save.detail == "LV 1" && !save.replaced, "result");
    check(read(slot / profile::kSaveFile) == bytes(kPlain), "the imported file is plain");
    check(read(slot / "ICON0.PNG") == bytes("icon"), "pictures are copied");
    check(read(source / profile::kSaveFile) == encrypted && read(source / "PARAM.SFO") == sfo, "the source is unchanged");
    const auto imported_sfo = read(slot / "PARAM.SFO");
    check(imported_sfo.size() == sfo.size() && imported_sfo != sfo &&
              std::find(imported_sfo.begin(), imported_sfo.end(), 0xAB) == imported_sfo.end(), "PARAM.SFO no longer says encrypted");

    // An occupied slot.
    write(slot / profile::kSaveFile, bytes("progress on the 3DS"));
    bool occupied = false;
    try { import_save(source, sd, false); } catch (const SlotOccupied &) { occupied = true; }
    check(occupied && read(slot / profile::kSaveFile) == bytes("progress on the 3DS"), "an occupied slot is left alone");
    check(import_save(source, sd, true).replaced && read(slot / profile::kSaveFile) == bytes(kPlain), "replace");
    const fs::path old = saves / "ULUS10512DATA03.old";
    check(read(old / profile::kSaveFile) == bytes("progress on the 3DS"), "the old save is kept");
    check(error_of(slot, sd, true).find("already on the SD card") != std::string::npos, "a save is not imported onto itself");

    // A damaged save changes nothing, even with replace.
    auto damaged = encrypted;
    damaged.back() ^= 1;
    write(source / profile::kSaveFile, damaged);
    check(error_of(source, sd, true).find("damaged") != std::string::npos, "damaged save");
    check(read(slot / profile::kSaveFile) == bytes(kPlain) && read(old / profile::kSaveFile) == bytes("progress on the 3DS"),
          "a damaged save changes nothing");

    // Not encrypted: PPSSPP with encryption turned off, or a P3P3DS save.
    write(source / "PARAM.SFO", save_sfo("ULUS10512DATA04", 0, {}));
    write(source / profile::kSaveFile, Bytes(profile::kSaveSize, 7));
    check(error_of(source, sd).empty() && read(saves / "ULUS10512DATA04" / profile::kSaveFile) == Bytes(profile::kSaveSize, 7), "plain save");
    write(source / profile::kSaveFile, Bytes(profile::kSaveSize + 100, 7));
    check(error_of(source, sd, true).find("unexpected size") != std::string::npos, "too large");

    // A renamed folder moves the save to that slot (PARAM.SFO still names the old one).
    const fs::path renamed = root / "ULUS10512DATA07";
    fs::create_directories(renamed);
    write(renamed / "PARAM.SFO", sfo);
    write(renamed / profile::kSaveFile, encrypted);
    check(import_save(renamed, sd, false).slot == "ULUS10512DATA07" && read(saves / "ULUS10512DATA07" / profile::kSaveFile) == bytes(kPlain),
          "the folder name decides the slot");
    check(error_of(renamed / "", sd).find("ULUS10512DATA07") != std::string::npos, "a path that ends with a separator");

    for (const char *directory : {"ULES01523DATA00", "ULUS10512DATA0", "ULUS10512DATA../..", "ULUS10512DATA/0", ""}) {
        write(source / "PARAM.SFO", save_sfo(directory, 0, {}));
        check(error_of(source, sd).find("North American") != std::string::npos, "another game or a bad folder name");
    }
    for (const auto &e : fs::directory_iterator(saves)) check(e.path().extension() != ".new", "no unfinished copy is left");

    // Export: a P3P3DS save (PARAM.SFO as core/src/hle/savedata.cpp writes it) to a memory stick.
    const fs::path own = saves / "ULUS10512DATA05", stick = root / "stick", psp_saves = stick / "PSP" / "SAVEDATA";
    fs::create_directories(own);
    Bytes plain(profile::kSaveSize);
    for (std::size_t i = 0; i < plain.size(); ++i) plain[i] = static_cast<std::uint8_t>(i * 7);
    const auto own_sfo = sfo::write({{"CATEGORY", "MS"}, {"SAVEDATA_DIRECTORY", "ULUS10512DATA05"}, {"TITLE", "PERSONA 3 PORTABLE"},
                                     {"SAVEDATA_TITLE", "SAVE DATA"}, {"SAVEDATA_DETAIL", "4/7 (Tu) Evening Dorm"}},
                                    {{"PARENTAL_LEVEL", 9}});
    write(own / "PARAM.SFO", own_sfo);
    write(own / profile::kSaveFile, plain);
    write(own / "ICON0.PNG", bytes("icon"));
    check(export_error_of(own, stick).find("does not exist") != std::string::npos, "export: no SAVEDATA folder");
    fs::create_directories(psp_saves);
    const auto exported = export_save(own, stick, false);
    const fs::path out = psp_saves / "ULUS10512DATA05";
    check(exported.slot == "ULUS10512DATA05" && exported.folder == out && !exported.replaced && exported.title == "SAVE DATA", "export: result");
    const auto out_file = read(out / profile::kSaveFile), out_sfo = read(out / "PARAM.SFO");
    check(out_file.size() == profile::kSaveSize + 16 && read(out / "ICON0.PNG") == bytes("icon"), "export: files");
    const auto params = value_of(out_sfo, "SAVEDATA_PARAMS"), list = value_of(out_sfo, "SAVEDATA_FILE_LIST");
    check(params.size() == 128 && params[0] == 0x41, "export: SAVEDATA_PARAMS says mode 5");
    // 16 bytes of SAVEDATA_PARAMS from `at`: iterators, so the last field ends at end() (#194).
    auto field = [&](std::size_t at) { return std::pair(params.begin() + static_cast<std::ptrdiff_t>(at), params.begin() + static_cast<std::ptrdiff_t>(at + 16)); };
    auto any_set = [&](std::size_t at) { const auto [b, e] = field(at); return std::any_of(b, e, [](auto x) { return x != 0; }); };
    check(params.size() == 128 && any_set(0x10) && !any_set(0x20) && any_set(0x70), "export: PARAM.SFO hashes");
    check(list.size() == 99 * 32 && std::strcmp(reinterpret_cast<const char *>(list.data()), profile::kSaveFile) == 0, "export: file list");
    check(list.size() == 99 * 32 && decrypt_save(out_file, profile::kSaveKey, &list[13]) == plain, "export: the file decrypts to the save");
    const auto strings = sfo::strings(out_sfo);
    check(strings.at("SAVEDATA_DETAIL") == "4/7 (Tu) Evening Dorm" && strings.at("TITLE") == "PERSONA 3 PORTABLE" &&
              value_of(out_sfo, "PARENTAL_LEVEL") == Bytes{9, 0, 0, 0}, "export: PARAM.SFO keeps the save's entries");
    check(read(own / profile::kSaveFile) == plain && read(own / "PARAM.SFO") == own_sfo, "export: the source is unchanged");

    // And back: the exported save imports as the same data.
    const fs::path sd2 = root / "sd2";
    fs::create_directories(sd2 / "p3p3ds");
    check(import_save(out, sd2, false).slot == "ULUS10512DATA05" &&
              read(sd2 / "p3p3ds" / "ms0" / "PSP" / "SAVEDATA" / "ULUS10512DATA05" / profile::kSaveFile) == plain, "export then import");

    // Occupied slot, replace, the SAVEDATA folder itself as destination.
    bool taken = false;
    try { export_save(own, stick, false); } catch (const SlotOccupied &) { taken = true; }
    check(taken && read(out / profile::kSaveFile) == out_file, "export: an occupied slot is left alone");
    check(export_save(own, psp_saves, true).replaced && read(psp_saves / "ULUS10512DATA05.old" / profile::kSaveFile) == out_file,
          "export: replace keeps the old save");
    check(read(out / profile::kSaveFile) != out_file, "export: each export has a new header");
    // A save that is still encrypted, a save of another game.
    check(export_error_of(out, root / "stick").find("already encrypted") != std::string::npos, "export: an encrypted save");
    write(own / "PARAM.SFO", save_sfo("ULES01523DATA00", 0, {}));
    fs::rename(own, saves / "OTHER");
    check(export_error_of(saves / "OTHER", stick).find("North American") != std::string::npos, "export: another game");

    fs::remove_all(root);
    if (failures == 0) std::printf("test_save_import: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
