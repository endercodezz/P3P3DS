#pragma once
// --progress-json (#173): with it the console Builder writes one JSON object
// per line (JSON Lines) on stdout and its human text on stderr, so a launcher
// that runs it as a child process can follow a run without parsing prose.
//
//   {"event":"start","protocol":1,"builder":"0.4.0","mode":"build"}
//   {"event":"progress","step":"...","fraction":0.42,"eta_seconds":95,"done":100,"total":237}
//   {"event":"log","line":"..."}
//   {"event":"update","version":"0.4.1","page":"https://github.com/..."}
//   {"event":"translation","id":"...","language":"...","team":"...","version":"...","page":"..."}
//   {"event":"mod","id":"...","name":"...","translation":""}
//   {"event":"done","ok":true,"output":"..."}  /  {"event":"done","ok":false,"error":"..."}
//
// Modes: build, import-save, export-save, install-texture-pack, install-mod, list-mods,
// arrange-mods, check-update, list-translations.
// Every run that gets past option parsing starts with `start` and ends with
// `done`. No network or file code here, so it can be unit-tested.
#include <optional>
#include <string>
#include <string_view>

namespace p3p3ds::builder {

// Raised when an event changes incompatibly; a launcher refuses other values.
inline constexpr int kProgressProtocol = 1;

// `text` as a JSON string literal with its quotes: `"` and `\` escaped, control
// characters as \n, \r, \t or \u00XX, everything else (UTF-8 included) as is.
[[nodiscard]] std::string json_string(std::string_view text);

// A flat JSON object built field by field, in insertion order.
class JsonObject {
public:
    JsonObject &add(std::string_view key, std::string_view value);
    JsonObject &add(std::string_view key, const char *value) { return add(key, std::string_view(value)); }
    JsonObject &add(std::string_view key, const std::string &value) { return add(key, std::string_view(value)); }
    JsonObject &add(std::string_view key, bool value);
    JsonObject &add(std::string_view key, long long value);
    JsonObject &add(std::string_view key, unsigned value) { return add(key, static_cast<long long>(value)); }
    JsonObject &add(std::string_view key, int value) { return add(key, static_cast<long long>(value)); }
    // Up to 4 decimals; NaN and infinities become null.
    JsonObject &add(std::string_view key, double value);
    // nullopt: null.
    JsonObject &add(std::string_view key, const std::optional<std::string> &value);
    [[nodiscard]] std::string str() const { return body_ + "}"; }

private:
    std::string body_ = "{";
    void key(std::string_view key);
};

// {"event":<name>} to which the caller adds its fields.
[[nodiscard]] inline JsonObject json_event(std::string_view name) { return JsonObject().add("event", name); }

} // namespace p3p3ds::builder
