#pragma once
// The runner's bottom screen (#156): tabs Settings / Debug / Credits, the
// save and load lists of sceUtilitySavedata, and the boot and exit messages.
// Drawn by the CPU (canvas.hpp) only when something changed: render() is
// cheap to skip, dirty() says when it is needed.
//
// Labels are built-in English for now, each with a key: set_language() can
// replace them with a file's entries (`key = text`, UTF-8; AGENTS.md section
// 9) later; the 3DS runner loads none yet. Touch only: the PSP has no touch screen, so the
// game never needs it; the buttons stay the game's (the save list, which the
// game waits on, is driven by the D-Pad as before).
#include "p3p3ds/settings.hpp"
#include "p3p3ds/ui/canvas.hpp"
#include "p3p3ds/ui/font.hpp"

#include <string>
#include <vector>

namespace p3p3ds::ui {

struct SettingItem {
    std::string key;     // config.ini key; also the label's key ("set.<key>")
    std::string label;   // built-in English label
    bool value{};
    bool restart{};      // read at start: applies after a restart
    bool developer{};    // listed under the developer heading
    std::vector<std::string> choices; // non-empty: a choice (tap cycles), value_text is one of them
    std::string value_text;
    bool changed{};      // changed since start (restart items show it)
};

struct SaveListView {
    std::string title;
    std::vector<std::string> rows; // UTF-8 (save names may be full-width)
    int cursor{};
    std::string detail;
    std::string hint;
};

struct TouchResult {
    int changed{-1};       // index of the setting that changed, -1 if none
    bool save_report{};    // "save report" tapped
};

class BottomUi {
public:
    static constexpr int kWidth = 320, kHeight = 240;
    enum class Tab { Settings, Debug, Credits };

    // `text`: labels (about 14 px), `title`: headings, `mono`: the debug report.
    BottomUi(Font &text, Font &title, Font &mono) : text_(text), title_(title), mono_(mono) {}

    void set_language(settings::IniText strings) { strings_ = std::move(strings); dirty_ = true; }
    // Label `key`, from the language file if it has one, else `fallback`.
    [[nodiscard]] std::string tr(std::string_view key, std::string_view fallback) const;

    std::vector<SettingItem> &settings() { return settings_; }
    void set_settings(std::vector<SettingItem> items) { settings_ = std::move(items); dirty_ = true; }
    void set_credits(std::vector<std::string> lines) { credits_ = std::move(lines); dirty_ = true; }
    void set_build(std::string build) { build_ = std::move(build); dirty_ = true; }

    // Debug report; redraws only when it is visible.
    void set_debug_text(std::string text);
    // Short note in the debug tab's bottom bar ("report saved").
    void set_debug_note(std::string note);

    // Boot and exit screen (replaces the tabs while set; empty: tabs again).
    void set_message(std::string text) { message_ = std::move(text); dirty_ = true; }
    void show_save_list(SaveListView view) { save_ = std::move(view); save_active_ = true; dirty_ = true; }
    void hide_save_list() { if (save_active_) { save_active_ = false; dirty_ = true; } }
    [[nodiscard]] bool save_list_visible() const noexcept { return save_active_; }

    // A touch at (x, y) on the 320x240 screen (one per press).
    TouchResult touch(int x, int y);

    [[nodiscard]] bool dirty() const noexcept { return dirty_; }
    void render(Canvas &canvas);
    [[nodiscard]] Tab tab() const noexcept { return tab_; }

    // Layout, public for tests: the settings row under y, or -1.
    [[nodiscard]] int setting_at(int y) const;
    // Settings pages: 10 rows on one page, else 9 per page above a page bar
    // (tap it for the next page).
    [[nodiscard]] int settings_per_page() const;
    [[nodiscard]] int settings_pages() const;
    [[nodiscard]] int settings_page() const noexcept { return settings_page_; }

private:
    void draw_tabs(Canvas &c);
    void draw_settings(Canvas &c);
    void draw_debug(Canvas &c);
    void draw_credits(Canvas &c);
    void draw_message(Canvas &c);
    void draw_save_list(Canvas &c);
    [[nodiscard]] int debug_lines_per_page() const;
    [[nodiscard]] std::vector<std::string> debug_lines() const;

    // Rows of the settings tab: -1 = developer heading, else a setting index.
    [[nodiscard]] std::vector<int> setting_rows() const;

    Font &text_, &title_, &mono_;
    settings::IniText strings_;
    std::vector<SettingItem> settings_;
    std::vector<std::string> credits_;
    std::string build_, debug_, debug_note_, message_;
    SaveListView save_;
    bool save_active_{};
    Tab tab_{Tab::Settings};
    int debug_page_{};
    int settings_page_{};
    bool dirty_{true};
};

} // namespace p3p3ds::ui
