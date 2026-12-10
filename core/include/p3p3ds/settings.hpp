#pragma once
// Runner settings in one text file (`sdmc:/p3p3ds/config.ini` on the New
// 3DS, #156): `key = value` lines, `#` or `;` comments. Lines are kept as
// written, so saving after a change keeps comments, unknown keys and their
// order; a changed key keeps its line, a new key is appended.
//
// Before #156 each option was an empty flag file (`play_movies.txt`, ...).
// A key missing from the file still falls back to its flag file, so
// existing setups and the unattended test runs keep working.
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace p3p3ds::settings {

class IniText {
public:
    static IniText parse(std::string_view text);
    [[nodiscard]] std::optional<std::string> get(std::string_view key) const;
    void set(std::string_view key, std::string_view value);
    [[nodiscard]] std::string text() const;
    [[nodiscard]] bool empty() const noexcept { return lines_.empty(); }

private:
    struct Line {
        std::string raw;   // the line as read (comments, blank lines)
        std::string key;   // empty: not a key/value line
        std::string value;
    };
    std::vector<Line> lines_;
};

// "1/0", "true/false", "on/off", "yes/no" (any case); nullopt for anything else.
[[nodiscard]] std::optional<bool> parse_bool(std::string_view value);

// An option and where its value comes from when config.ini does not set it.
struct Option {
    std::string_view key;
    std::string_view default_value;
    // Legacy flag file name (in the same folder), empty if none. Present: the
    // option is on ("1"), or off ("0") when `inverted`; a file holding a
    // number (dump_every.txt) gives that number.
    std::string_view flag_file;
    bool inverted{};
};

// Contents of a file in the settings folder, nullopt if it does not exist.
using FileReader = std::function<std::optional<std::string>(std::string_view name)>;

// The option's value: config.ini, else its flag file, else the default.
[[nodiscard]] std::string resolve(const Option &option, const IniText &ini, const FileReader &read_file);

} // namespace p3p3ds::settings
