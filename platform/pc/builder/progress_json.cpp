#include "progress_json.hpp"

#include <cmath>
#include <cstdio>

namespace p3p3ds::builder {

std::string json_string(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    out += '"';
    for (const char c : text) {
        const auto u = static_cast<unsigned char>(c);
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (u < 0x20u || u == 0x7Fu) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", u);
                out += buf;
            } else {
                out += c; // UTF-8 bytes pass through unchanged
            }
        }
    }
    out += '"';
    return out;
}

void JsonObject::key(std::string_view key) {
    if (body_.size() > 1) body_ += ',';
    body_ += json_string(key);
    body_ += ':';
}

JsonObject &JsonObject::add(std::string_view k, std::string_view value) {
    key(k);
    body_ += json_string(value);
    return *this;
}

JsonObject &JsonObject::add(std::string_view k, bool value) {
    key(k);
    body_ += value ? "true" : "false";
    return *this;
}

JsonObject &JsonObject::add(std::string_view k, long long value) {
    key(k);
    body_ += std::to_string(value);
    return *this;
}

JsonObject &JsonObject::add(std::string_view k, double value) {
    key(k);
    if (!std::isfinite(value)) {
        body_ += "null";
        return *this;
    }
    // Fixed notation, trailing zeros trimmed: 0.42, 95, -1. snprintf's decimal
    // point follows the C locale, which the Builder never changes.
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.4f", value);
    std::string number = buf;
    number.erase(number.find_last_not_of('0') + 1);
    if (number.back() == '.') number.pop_back();
    if (number == "-0") number = "0";
    body_ += number;
    return *this;
}

JsonObject &JsonObject::add(std::string_view k, const std::optional<std::string> &value) {
    if (value) return add(k, std::string_view(*value));
    key(k);
    body_ += "null";
    return *this;
}

} // namespace p3p3ds::builder
