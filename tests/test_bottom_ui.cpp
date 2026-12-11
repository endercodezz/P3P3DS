// Runner settings file and bottom-screen UI (#156): config.ini parsing and
// saving, the fallback to the old flag files, UTF-8 decoding, the rotated
// copy to a 3DS framebuffer, glyphs from tiled A4 sheets (the system font's
// layout) and from the 8x8 console font, and touch handling of the tabs.
#include "p3p3ds/settings.hpp"
#include "p3p3ds/ui/bottom_ui.hpp"
#include "p3p3ds/ui/canvas.hpp"
#include "p3p3ds/ui/font.hpp"

#include <cstdint>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " << #x << "\n"; ++failures; } } while (0)

using namespace p3p3ds;

void ini_tests() {
    auto ini = settings::IniText::parse("\xEF\xBB\xBF# comment\r\nplay_movies = 1\r\n\r\n  ge_async=off  \nbroken line\nplay_movies = 0\n");
    CHECK(ini.get("play_movies") == std::optional<std::string>("0")); // the last line of a key wins
    CHECK(ini.get("ge_async") == std::optional<std::string>("off"));
    CHECK(!ini.get("broken line"));
    CHECK(!ini.get("missing"));
    ini.set("ge_async", "on");
    ini.set("language", "ru");
    CHECK(ini.text() == "# comment\nplay_movies = 1\n\nge_async = on\nbroken line\nplay_movies = 0\nlanguage = ru\n");
    const auto again = settings::IniText::parse(ini.text());
    CHECK(again.get("ge_async") == std::optional<std::string>("on"));
    CHECK(again.get("language") == std::optional<std::string>("ru"));

    CHECK(settings::parse_bool(" ON ") == std::optional<bool>(true));
    CHECK(settings::parse_bool("No") == std::optional<bool>(false));
    CHECK(!settings::parse_bool("2"));
}

void resolve_tests() {
    std::map<std::string, std::string> files = {{"play_movies.txt", ""}, {"no_gpu_thread.txt", "1"}, {"dump_every.txt", " 60\n"}};
    const settings::FileReader read = [&](std::string_view name) -> std::optional<std::string> {
        const auto it = files.find(std::string(name));
        if (it == files.end()) return std::nullopt;
        return it->second;
    };
    const auto empty = settings::IniText::parse("");
    CHECK(settings::resolve({"play_movies", "0", "play_movies.txt"}, empty, read) == "1");
    CHECK(settings::resolve({"gpu_thread", "1", "no_gpu_thread.txt", true}, empty, read) == "0");
    CHECK(settings::resolve({"dump_every", "0", "dump_every.txt"}, empty, read) == "60");
    CHECK(settings::resolve({"ge_async", "0", "ge_async.txt"}, empty, read) == "0");
    // config.ini wins over the flag file.
    const auto ini = settings::IniText::parse("play_movies = 0\n");
    CHECK(settings::resolve({"play_movies", "0", "play_movies.txt"}, ini, read) == "0");
}

void utf8_tests() {
    const std::string text = "A\xD0\xAF\xEF\xBC\xA1\xF0\x9F\x98\x80\xC3";
    std::size_t at = 0;
    CHECK(ui::next_codepoint(text, at) == U'A');
    CHECK(ui::next_codepoint(text, at) == 0x42F);   // Cyrillic Ya
    CHECK(ui::next_codepoint(text, at) == 0xFF21);  // full-width A
    CHECK(ui::next_codepoint(text, at) == 0x1F600);
    CHECK(ui::next_codepoint(text, at) == 0xFFFD);  // truncated sequence
    CHECK(at == text.size());
}

void canvas_tests() {
    ui::Canvas c(4, 3);
    c.fill(0, 0, 4, 3, ui::Rgb{0, 0, 0});
    c.fill(1, 0, 1, 1, ui::Rgb{255, 255, 255});
    c.fill(3, 2, 5, 5, ui::Rgb{255, 0, 0}); // clipped
    // Fully clipped: right of, below, left of the canvas, and empty sizes.
    c.fill(4, 0, 2, 3, ui::Rgb{0, 255, 0});
    c.fill(0, 3, 4, 2, ui::Rgb{0, 255, 0});
    c.fill(-3, 0, 2, 3, ui::Rgb{0, 255, 0});
    c.fill(2, 1, -1, 1, ui::Rgb{0, 255, 0});
    c.fill(2, 1, 1, 0, ui::Rgb{0, 255, 0});
    for (const auto p : c.pixels()) CHECK(p != ui::rgb565({0, 255, 0}));
    std::vector<std::uint16_t> fb(12, 0x1234);
    c.copy_rotated(fb.data());
    // Column x holds rows bottom to top: (1, 0) is the last pixel of column 1.
    CHECK(fb[1 * 3 + 2] == 0xFFFF);
    CHECK(fb[3 * 3 + 0] == ui::rgb565({255, 0, 0}));
    CHECK(fb[0] == 0);
    c.blend(0, 0, ui::Rgb{255, 255, 255}, 128);
    const auto mid = ui::from565(c.at(0, 0));
    CHECK(mid.r > 120 && mid.r < 136);
}

// Pixel (x, y) of a tiled sheet: 8x8 tiles in rows, Morton order inside.
int tiled_offset(int x, int y, int width) {
    int m = 0;
    for (int bit = 0; bit < 3; ++bit) m |= ((x >> bit) & 1) << (2 * bit) | ((y >> bit) & 1) << (2 * bit + 1);
    return ((y / 8) * (width / 8) + x / 8) * 64 + m;
}

void sheet_font_tests() {
    // One 32x16 A4 sheet: 2 cells per line, 1 line, cells 10x10 at x = 1 and 12.
    constexpr int kW = 32, kH = 16;
    std::vector<std::uint8_t> sheet(kW * kH / 2, 0);
    auto put = [&](int x, int y, int v) {
        const int o = tiled_offset(x, y, kW);
        sheet[o / 2] = static_cast<std::uint8_t>((sheet[o / 2] & ((o & 1) ? 0x0F : 0xF0)) | (v << ((o & 1) ? 4 : 0)));
    };
    // Glyph 1 (cell 1): a full column at its x = 2, half coverage at x = 3.
    for (int y = 0; y < 10; ++y) { put(12 + 2, 1 + y, 15); put(12 + 3, 1 + y, 7); }
    ui::SheetFontInfo info;
    info.sheets = sheet.data();
    info.sheet_size = static_cast<std::uint32_t>(sheet.size());
    info.sheet_count = 1;
    info.sheet_width = kW;
    info.sheet_height = kH;
    info.format = 0xB;
    info.cell_width = info.cell_height = 10;
    info.per_row = 2;
    info.per_column = 1;
    info.index = [](char32_t cp) { return cp == U'I' ? 1 : -1; };
    info.width = [](int) { return ui::SheetFontInfo::Width{1, 5, 6}; };
    ui::SheetFont font(info, 10);
    CHECK(font.texel(0, 14, 5) == 15);
    CHECK(font.texel(0, 15, 5) == 7);
    CHECK(font.texel(0, 13, 5) == 0);
    const auto &g = font.glyph(U'I');
    CHECK(g.width == 5 && g.height == 10 && g.advance == 6 && g.left == 1);
    CHECK(g.alpha[5 * 5 + 2] == 255);
    CHECK(g.alpha[5 * 5 + 3] == 7 * 255 / 15);
    CHECK(g.alpha[5 * 5 + 1] == 0);
    // Half size: the column and its neighbour average into one pixel.
    ui::SheetFont half(info, 5);
    const auto &h = half.glyph(U'I');
    CHECK(h.height == 5 && h.advance == 3);
    CHECK(h.alpha[2 * h.width + 1] > 100 && h.alpha[2 * h.width + 1] < 255);
    CHECK(font.glyph(U'?').alpha.empty()); // not in the font: a space
}

void bitmap_font_tests() {
    std::vector<std::uint8_t> gfx(8 * 2, 0);
    gfx[8 + 0] = 0x81; // character 'B' (second, first = 'A'): top row, left and right pixel
    ui::BitmapFont font(gfx.data(), 'A', 2);
    const auto &g = font.glyph(U'B');
    CHECK(g.alpha[0] == 255 && g.alpha[7] == 255 && g.alpha[1] == 0 && g.alpha[8] == 0);
    CHECK(ui::text_width(font, "AB\nAAAA") == 16);
    const auto lines = ui::wrap_text(font, "AA AAA A", 40);
    CHECK(lines.size() == 2 && lines[0] == "AA" && lines[1] == "AAA A");
    const auto long_word = ui::wrap_text(font, "AAAAAAAAAA", 32);
    CHECK(long_word.size() == 3 && long_word[0] == "AAAA" && long_word[2] == "AA");
}

void ui_tests() {
    std::vector<std::uint8_t> gfx(8 * 128, 0xFF);
    ui::BitmapFont mono(gfx.data(), 0, 128);
    ui::BottomUi bottom(mono, mono, mono);
    bottom.set_settings({{"play_movies", "Play movies"}, {"ge_async", "GE lists on core 2", false, true, true}});
    CHECK(bottom.dirty());
    ui::Canvas c(ui::BottomUi::kWidth, ui::BottomUi::kHeight);
    bottom.render(c);
    CHECK(!bottom.dirty());
    // Row 0: play_movies; row 1: developer heading; row 2: ge_async.
    CHECK(bottom.setting_at(34 + 5) == 0);
    CHECK(bottom.setting_at(34 + 20 + 5) == -1);
    CHECK(bottom.setting_at(34 + 40 + 5) == 1);
    auto r = bottom.touch(100, 34 + 40 + 5);
    CHECK(r.changed == 1 && bottom.settings()[1].value && bottom.settings()[1].changed && bottom.dirty());
    bottom.render(c);
    // Tabs: debug text redraws only while visible.
    bottom.set_debug_text("fps 20");
    CHECK(!bottom.dirty());
    bottom.touch(160, 10);
    CHECK(bottom.tab() == ui::BottomUi::Tab::Debug && bottom.dirty());
    bottom.render(c);
    bottom.set_debug_text("fps 21");
    CHECK(bottom.dirty());
    CHECK(bottom.touch(20, 230).save_report);
    // Pages: 10 rows fit on one page; 12 settings + the developer heading = 13
    // rows make two pages of 9 above a page bar.
    bottom.touch(10, 10);
    CHECK(bottom.settings_pages() == 1 && bottom.settings_per_page() == 10);
    std::vector<ui::SettingItem> many;
    for (int i = 0; i < 12; ++i)
        many.push_back({"k" + std::to_string(i), "Setting " + std::to_string(i), false, false, i >= 6});
    bottom.set_settings(many);
    CHECK(bottom.settings_pages() == 2 && bottom.settings_per_page() == 9);
    CHECK(bottom.setting_at(34 + 5) == 0);
    CHECK(bottom.setting_at(34 + 6 * 20 + 5) == -1); // developer heading
    CHECK(bottom.setting_at(34 + 8 * 20 + 5) == 7);
    CHECK(bottom.setting_at(230) == -1);              // the page bar
    bottom.render(c);
    CHECK(bottom.touch(100, 230).changed == -1 && bottom.settings_page() == 1 && bottom.dirty());
    bottom.render(c);
    CHECK(bottom.setting_at(34 + 5) == 8);
    CHECK(bottom.setting_at(34 + 3 * 20 + 5) == 11);
    CHECK(bottom.setting_at(34 + 4 * 20 + 5) == -1);  // past the last row
    auto t = bottom.touch(100, 34 + 3 * 20 + 5);
    CHECK(t.changed == 11 && bottom.settings()[11].value);
    bottom.touch(100, 230);
    CHECK(bottom.settings_page() == 0);               // wraps to the first page
    // Choices cycle.
    bottom.touch(10, 10);
    bottom.set_settings({{"language", "Language", false, false, false, {"en", "ru"}, "en"}});
    bottom.touch(100, 40);
    CHECK(bottom.settings()[0].value_text == "ru");
    bottom.touch(100, 40);
    CHECK(bottom.settings()[0].value_text == "en");
    // Language file labels.
    bottom.set_language(settings::IniText::parse("tab.debug = Отладка\n"));
    CHECK(bottom.tr("tab.debug", "Debug") == "Отладка");
    CHECK(bottom.tr("tab.credits", "Credits") == "Credits");
    // Touches are ignored while the save list or a message is shown.
    bottom.show_save_list({"LOAD", {"a", "b"}, 1, "detail", "hint"});
    CHECK(bottom.touch(160, 10).changed == -1 && bottom.tab() == ui::BottomUi::Tab::Settings);
    bottom.render(c);
    bottom.hide_save_list();
    bottom.set_message("Loading...");
    bottom.render(c);
}

} // namespace

int main() {
    ini_tests();
    resolve_tests();
    utf8_tests();
    canvas_tests();
    sheet_font_tests();
    bitmap_font_tests();
    ui_tests();
    if (failures != 0) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "bottom ui: all tests passed\n";
    return 0;
}
