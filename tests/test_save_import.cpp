// Builder save import (platform/pc/builder/save_import.cpp): the PSP save cipher against
// files encrypted by an independent implementation (PPSSPP's, run once outside this
// repository), and import_save on synthetic folders.
#include "save_import.hpp"
#include "savedata.hpp"

#include <algorithm>
#include <cstdio>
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

    fs::remove_all(root);
    if (failures == 0) std::printf("test_save_import: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
