// Builder --progress-json writer (#173, platform/pc/builder/progress_json.cpp):
// string escaping, non-ASCII text, numbers and whole events.
#include "progress_json.hpp"

#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <string>

using namespace p3p3ds::builder;

namespace {
int failures = 0;
void check_eq(const std::string &got, const std::string &want, const char *what) {
    if (got != want) {
        std::printf("FAIL: %s\n  got:  %s\n  want: %s\n", what, got.c_str(), want.c_str());
        ++failures;
    }
}
} // namespace

int main() {
    // Escaping.
    check_eq(json_string(""), R"("")", "empty");
    check_eq(json_string(R"(a"b\c)"), R"("a\"b\\c")", "quote and backslash");
    check_eq(json_string("C:\\P3P3DS\\output\\p3p3ds.3dsx"), R"("C:\\P3P3DS\\output\\p3p3ds.3dsx")", "Windows path");
    check_eq(json_string("l1\nl2\r\tx"), R"("l1\nl2\r\tx")", "newline, CR, tab");
    check_eq(json_string(std::string("\x01\x1f\x7f", 3)), R"("\u0001\u001f\u007f")", "other control characters");
    check_eq(json_string(std::string("a\0b", 3)), R"("a\u0000b")", "NUL");
    check_eq(json_string("/"), R"("/")", "slash as is");
    // UTF-8 passes through byte for byte (Cyrillic, CJK, an emoji).
    const std::string utf8 = "/media/\xd0\xba\xd0\xb0\xd1\x80\xd1\x82\xd0\xb0/\xe3\x83\x9a\xe3\x83\xab\xe3\x82\xbd\xe3\x83\x8a/\xf0\x9f\x8e\xae";
    check_eq(json_string(utf8), "\"" + utf8 + "\"", "UTF-8 path");

    // Numbers.
    check_eq(JsonObject().add("f", 0.42).str(), R"({"f":0.42})", "fraction");
    check_eq(JsonObject().add("f", 1.0).str(), R"({"f":1})", "whole number");
    check_eq(JsonObject().add("f", 0.123456).str(), R"({"f":0.1235})", "4 decimals");
    check_eq(JsonObject().add("f", -1.0).str(), R"({"f":-1})", "negative");
    check_eq(JsonObject().add("f", -0.00001).str(), R"({"f":0})", "negative zero");
    check_eq(JsonObject().add("f", std::nan("")).str(), R"({"f":null})", "NaN");
    check_eq(JsonObject().add("f", std::numeric_limits<double>::infinity()).str(), R"({"f":null})", "infinity");
    check_eq(JsonObject().add("n", 237u).add("i", -5).str(), R"({"n":237,"i":-5})", "integers");

    // Whole events.
    check_eq(json_event("progress").add("step", "Compiling").add("fraction", 0.42).add("eta_seconds", 95.0)
                 .add("done", 100u).add("total", 237u).str(),
             R"({"event":"progress","step":"Compiling","fraction":0.42,"eta_seconds":95,"done":100,"total":237})", "progress");
    check_eq(json_event("done").add("ok", false).add("error", "No \"EBOOT.BIN\"\nin the image").str(),
             R"({"event":"done","ok":false,"error":"No \"EBOOT.BIN\"\nin the image"})", "done with error");
    check_eq(json_event("done").add("latest", std::optional<std::string>{}).add("x", std::optional<std::string>{"v1"}).str(),
             R"({"event":"done","latest":null,"x":"v1"})", "optional");
    check_eq(JsonObject().str(), "{}", "empty object");

    std::printf("progress_json failures=%d\n", failures);
    return failures == 0 ? 0 : 1;
}
