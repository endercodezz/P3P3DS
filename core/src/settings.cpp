#include "p3p3ds/settings.hpp"

#include <algorithm>
#include <cctype>

namespace p3p3ds::settings {
namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

std::string lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

} // namespace

IniText IniText::parse(std::string_view text) {
    IniText ini;
    if (text.size() >= 3 && text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3); // UTF-8 BOM (Windows editors)
    std::size_t at = 0;
    while (at < text.size()) {
        std::size_t end = text.find('\n', at);
        if (end == std::string_view::npos) end = text.size();
        std::string_view raw = text.substr(at, end - at);
        if (!raw.empty() && raw.back() == '\r') raw.remove_suffix(1);
        at = end + 1;
        Line line;
        line.raw = std::string(raw);
        const std::string_view body = trim(raw);
        const std::size_t eq = body.find('=');
        if (!body.empty() && body.front() != '#' && body.front() != ';' && eq != std::string_view::npos) {
            line.key = std::string(trim(body.substr(0, eq)));
            line.value = std::string(trim(body.substr(eq + 1)));
        }
        ini.lines_.push_back(std::move(line));
    }
    return ini;
}

std::optional<std::string> IniText::get(std::string_view key) const {
    // The last line of a key wins, as when the file is read top to bottom.
    for (auto it = lines_.rbegin(); it != lines_.rend(); ++it)
        if (!it->key.empty() && it->key == key) return it->value;
    return std::nullopt;
}

void IniText::set(std::string_view key, std::string_view value) {
    for (auto it = lines_.rbegin(); it != lines_.rend(); ++it)
        if (!it->key.empty() && it->key == key) {
            it->value = std::string(value);
            it->raw = it->key + " = " + it->value;
            return;
        }
    Line line;
    line.key = std::string(key);
    line.value = std::string(value);
    line.raw = line.key + " = " + line.value;
    lines_.push_back(std::move(line));
}

std::string IniText::text() const {
    std::string out;
    for (const auto &line : lines_) {
        out += line.raw;
        out += '\n';
    }
    return out;
}

std::optional<bool> parse_bool(std::string_view value) {
    const std::string v = lower(trim(value));
    if (v == "1" || v == "true" || v == "on" || v == "yes") return true;
    if (v == "0" || v == "false" || v == "off" || v == "no") return false;
    return std::nullopt;
}

std::string resolve(const Option &option, const IniText &ini, const FileReader &read_file) {
    if (auto value = ini.get(option.key)) return *value;
    if (!option.flag_file.empty() && read_file) {
        if (const auto contents = read_file(option.flag_file)) {
            if (option.inverted) return "0";
            const std::string_view body = trim(*contents);
            if (!body.empty() && std::all_of(body.begin(), body.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
                return std::string(body);
            return "1";
        }
    }
    return std::string(option.default_value);
}

} // namespace p3p3ds::settings
