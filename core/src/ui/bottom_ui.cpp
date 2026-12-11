#include "p3p3ds/ui/bottom_ui.hpp"

#include <algorithm>

namespace p3p3ds::ui {
namespace {

// Theme: night blue, an original palette (no game art).
constexpr Rgb kBackTop{6, 16, 40}, kBackBottom{12, 42, 96};
constexpr Rgb kBar{7, 22, 56};
constexpr Rgb kAccent{70, 184, 255}, kAccentDim{36, 104, 196};
constexpr Rgb kText{236, 244, 255}, kMuted{140, 172, 218};
constexpr Rgb kToggleOff{44, 66, 110}, kKnob{246, 250, 255};
constexpr Rgb kWhite{255, 255, 255};

constexpr int kTabHeight = 28;
constexpr int kContentTop = 34;
constexpr int kRowHeight = 20; // 10 rows fit under the tabs
constexpr int kDebugBar = 24; // debug tab: bottom bar with the save button
constexpr int kSaveButtonWidth = 124;

void background(Canvas &c) { c.vgradient(0, 0, c.width(), c.height(), kBackTop, kBackBottom); }

int centred(Font &font, std::string_view text, int width) { return (width - text_width(font, text)) / 2; }

} // namespace

std::string BottomUi::tr(std::string_view key, std::string_view fallback) const {
    if (auto value = strings_.get(key)) return *value;
    return std::string(fallback);
}

void BottomUi::set_debug_text(std::string text) {
    if (text == debug_) return;
    debug_ = std::move(text);
    if (tab_ == Tab::Debug && message_.empty() && !save_active_) dirty_ = true;
}

void BottomUi::set_debug_note(std::string note) {
    if (note == debug_note_) return;
    debug_note_ = std::move(note);
    if (tab_ == Tab::Debug) dirty_ = true;
}

std::vector<int> BottomUi::setting_rows() const {
    std::vector<int> rows;
    for (int i = 0; i < static_cast<int>(settings_.size()); ++i)
        if (!settings_[static_cast<std::size_t>(i)].developer) rows.push_back(i);
    bool heading = false;
    for (int i = 0; i < static_cast<int>(settings_.size()); ++i)
        if (settings_[static_cast<std::size_t>(i)].developer) {
            if (!heading) { rows.push_back(-1); heading = true; }
            rows.push_back(i);
        }
    return rows;
}

// 10 rows fit; a longer list shows 9 per page above a page bar.
int BottomUi::settings_per_page() const {
    constexpr int kAll = (kHeight - kContentTop) / kRowHeight;
    return static_cast<int>(setting_rows().size()) <= kAll ? kAll : (kHeight - kContentTop - kDebugBar) / kRowHeight;
}

int BottomUi::settings_pages() const {
    const int per_page = settings_per_page();
    return std::max(1, (static_cast<int>(setting_rows().size()) + per_page - 1) / per_page);
}

int BottomUi::setting_at(int y) const {
    if (y < kContentTop) return -1;
    if (settings_pages() > 1 && y >= kHeight - kDebugBar) return -1; // the page bar
    const auto rows = setting_rows();
    const int per_page = settings_per_page();
    const int in_page = (y - kContentTop) / kRowHeight;
    if (in_page >= per_page) return -1;
    const int row = std::min(settings_page_, settings_pages() - 1) * per_page + in_page;
    return row < static_cast<int>(rows.size()) ? rows[static_cast<std::size_t>(row)] : -1;
}

int BottomUi::debug_lines_per_page() const { return (kHeight - kContentTop - kDebugBar) / mono_.line_height(); }

std::vector<std::string> BottomUi::debug_lines() const {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start < debug_.size()) {
        std::size_t end = debug_.find('\n', start);
        if (end == std::string::npos) end = debug_.size();
        lines.push_back(debug_.substr(start, end - start));
        start = end + 1;
    }
    return lines;
}

TouchResult BottomUi::touch(int x, int y) {
    TouchResult result;
    if (!message_.empty() || save_active_) return result;
    if (y < kTabHeight) {
        const auto tab = static_cast<Tab>(std::clamp(x * 3 / kWidth, 0, 2));
        if (tab != tab_) { tab_ = tab; dirty_ = true; }
        return result;
    }
    switch (tab_) {
    case Tab::Settings: {
        if (const int pages = settings_pages(); pages > 1 && y >= kHeight - kDebugBar) {
            settings_page_ = (std::min(settings_page_, pages - 1) + 1) % pages;
            dirty_ = true;
            break;
        }
        const int index = setting_at(y);
        if (index < 0) break;
        SettingItem &s = settings_[static_cast<std::size_t>(index)];
        if (!s.choices.empty()) {
            auto it = std::find(s.choices.begin(), s.choices.end(), s.value_text);
            s.value_text = it == s.choices.end() || ++it == s.choices.end() ? s.choices.front() : *it;
        } else {
            s.value = !s.value;
        }
        s.changed = true;
        result.changed = index;
        dirty_ = true;
        break;
    }
    case Tab::Debug:
        if (y >= kHeight - kDebugBar && x < 8 + kSaveButtonWidth) {
            result.save_report = true;
        } else if (y >= kContentTop) {
            const int per_page = std::max(1, debug_lines_per_page());
            const int pages = std::max(1, (static_cast<int>(debug_lines().size()) + per_page - 1) / per_page);
            debug_page_ = (debug_page_ + 1) % pages;
            dirty_ = true;
        }
        break;
    case Tab::Credits: break;
    }
    return result;
}

void BottomUi::render(Canvas &c) {
    dirty_ = false;
    background(c);
    if (!message_.empty()) { draw_message(c); return; }
    if (save_active_) { draw_save_list(c); return; }
    draw_tabs(c);
    switch (tab_) {
    case Tab::Settings: draw_settings(c); break;
    case Tab::Debug: draw_debug(c); break;
    case Tab::Credits: draw_credits(c); break;
    }
}

void BottomUi::draw_tabs(Canvas &c) {
    c.fill(0, 0, kWidth, kTabHeight, kBar);
    const std::string names[3] = {tr("tab.settings", "Settings"), tr("tab.debug", "Debug"), tr("tab.credits", "Credits")};
    for (int i = 0; i < 3; ++i) {
        const int x0 = i * kWidth / 3, x1 = (i + 1) * kWidth / 3;
        const bool active = static_cast<int>(tab_) == i;
        if (active) {
            c.round_rect(x0 + 4, 3, x1 - x0 - 8, kTabHeight - 6, 6, kAccentDim, 150);
            c.fill(x0 + 10, kTabHeight - 3, x1 - x0 - 20, 3, kAccent);
        }
        const int tx = x0 + centred(text_, names[i], x1 - x0);
        draw_text(c, text_, tx, (kTabHeight - text_.line_height()) / 2, names[i], active ? kText : kMuted, x1 - x0 - 8);
    }
    c.fill(0, kTabHeight, kWidth, 1, kAccentDim);
}

void BottomUi::draw_settings(Canvas &c) {
    const auto rows = setting_rows();
    const int per_page = settings_per_page(), pages = settings_pages();
    settings_page_ = std::min(settings_page_, pages - 1);
    const auto first = static_cast<std::size_t>(settings_page_ * per_page);
    const auto last = std::min(rows.size(), first + static_cast<std::size_t>(per_page));
    if (pages > 1) {
        const int bar = kHeight - kDebugBar;
        c.fill(0, bar, kWidth, kDebugBar, kBar);
        c.fill(0, bar, kWidth, 1, kAccentDim);
        const std::string page = std::to_string(settings_page_ + 1) + "/" + std::to_string(pages);
        const int pw = text_width(text_, page), ty = bar + (kDebugBar - text_.line_height()) / 2;
        draw_text(c, text_, kWidth - 10 - pw, ty, page, kMuted);
        draw_text(c, text_, 10, ty, tr("set.next_page", "Tap here for the next page"), kMuted, kWidth - pw - 30);
    }
    int y = kContentTop;
    for (std::size_t r = first; r < last; ++r, y += kRowHeight) {
        const int ty = y + (kRowHeight - text_.line_height()) / 2;
        if (rows[r] < 0) {
            draw_text(c, text_, 12, ty, tr("set.developer", "Developer"), kAccent);
            c.fill(12 + text_width(text_, tr("set.developer", "Developer")) + 8, y + kRowHeight / 2, kWidth - 24 - text_width(text_, tr("set.developer", "Developer")) - 8, 1, kAccentDim);
            continue;
        }
        const SettingItem &s = settings_[static_cast<std::size_t>(rows[r])];
        if (r % 2 == 0) c.round_rect(6, y + 1, kWidth - 12, kRowHeight - 2, 5, kWhite, 14);
        int label_room = kWidth - 12 - 60;
        std::string label = tr("set." + s.key, s.label);
        if (s.restart && s.changed) label += "  " + tr("set.restart", "(after restart)");
        if (!s.choices.empty()) {
            const std::string value = tr("choice." + s.value_text, s.value_text == "en" ? "English" : s.value_text);
            const int vw = text_width(text_, value);
            draw_text(c, text_, kWidth - 14 - vw, ty, value, kAccent);
            label_room = kWidth - 12 - vw - 24;
        } else {
            // Toggle: a pill with its knob right (on) or left (off).
            const int tw = 36, th = 16, tx = kWidth - 14 - tw, toy = y + (kRowHeight - th) / 2;
            c.round_rect(tx, toy, tw, th, th / 2, s.value ? kAccent : kToggleOff);
            c.round_rect(s.value ? tx + tw - th + 2 : tx + 2, toy + 2, th - 4, th - 4, (th - 4) / 2, kKnob);
        }
        draw_text(c, text_, 14, ty, label, s.restart && s.changed ? kMuted : kText, label_room);
    }
}

void BottomUi::draw_debug(Canvas &c) {
    const auto lines = debug_lines();
    const int per_page = std::max(1, debug_lines_per_page());
    const int pages = std::max(1, (static_cast<int>(lines.size()) + per_page - 1) / per_page);
    debug_page_ = std::min(debug_page_, pages - 1);
    int y = kContentTop - 2;
    for (int i = debug_page_ * per_page; i < std::min(static_cast<int>(lines.size()), (debug_page_ + 1) * per_page); ++i) {
        draw_text(c, mono_, 4, y, lines[static_cast<std::size_t>(i)], kText, kWidth - 8);
        y += mono_.line_height();
    }
    const int bar = kHeight - kDebugBar;
    c.fill(0, bar, kWidth, kDebugBar, kBar);
    c.fill(0, bar, kWidth, 1, kAccentDim);
    c.round_rect(8, bar + 3, kSaveButtonWidth, kDebugBar - 6, 6, kAccentDim);
    const std::string save = tr("debug.save", "Save report");
    draw_text(c, text_, 8 + centred(text_, save, kSaveButtonWidth), bar + (kDebugBar - text_.line_height()) / 2, save, kText, kSaveButtonWidth - 8);
    const std::string page = std::to_string(debug_page_ + 1) + "/" + std::to_string(pages);
    const int pw = text_width(text_, page);
    draw_text(c, text_, kWidth - 10 - pw, bar + (kDebugBar - text_.line_height()) / 2, page, kMuted);
    if (!debug_note_.empty())
        draw_text(c, text_, 8 + kSaveButtonWidth + 10, bar + (kDebugBar - text_.line_height()) / 2, debug_note_, kMuted,
                  kWidth - kSaveButtonWidth - pw - 36);
}

void BottomUi::draw_credits(Canvas &c) {
    int y = kContentTop + 6;
    draw_text(c, title_, centred(title_, "P3P3DS", kWidth), y, "P3P3DS", kAccent);
    y += title_.line_height() + 6;
    for (const auto &entry : credits_) {
        if (entry.empty()) { y += text_.line_height() / 2; continue; }
        // A leading '~' marks a muted line (the legal note).
        const bool muted = entry.front() == '~';
        const std::string body = muted ? entry.substr(1) : entry;
        for (const auto &line : wrap_text(text_, body, kWidth - 24)) {
            if (y + text_.line_height() > kHeight - 4) return;
            draw_text(c, text_, centred(text_, line, kWidth), y, line, muted ? kMuted : kText);
            y += text_.line_height() + 2;
        }
    }
    if (!build_.empty() && y + text_.line_height() <= kHeight - 4)
        draw_text(c, text_, centred(text_, build_, kWidth), kHeight - 4 - text_.line_height(), build_, kMuted);
}

void BottomUi::draw_message(Canvas &c) {
    c.fill(0, 0, kWidth, kTabHeight, kBar);
    c.fill(0, kTabHeight, kWidth, 1, kAccentDim);
    draw_text(c, title_, 12, (kTabHeight - title_.line_height()) / 2, "P3P3DS", kAccent);
    int y = kContentTop;
    for (const auto &line : wrap_text(text_, message_, kWidth - 24)) {
        if (y + text_.line_height() > kHeight) break;
        draw_text(c, text_, 12, y, line, kText);
        y += text_.line_height() + 2;
    }
}

void BottomUi::draw_save_list(Canvas &c) {
    c.fill(0, 0, kWidth, kTabHeight, kBar);
    c.fill(0, kTabHeight, kWidth, 1, kAccentDim);
    draw_text(c, title_, 12, (kTabHeight - title_.line_height()) / 2, save_.title, kAccent);
    const int footer = 2 * (text_.line_height() + 2) + text_.line_height() + 8;
    const int row_h = text_.line_height() + 4;
    const int rows = std::max(1, (kHeight - kContentTop - footer) / row_h);
    const int n = static_cast<int>(save_.rows.size());
    const int top = std::clamp(save_.cursor - rows / 2, 0, std::max(0, n - rows));
    int y = kContentTop - 2;
    for (int i = top; i < std::min(n, top + rows); ++i, y += row_h) {
        const bool sel = i == save_.cursor;
        if (sel) c.round_rect(6, y, kWidth - 12, row_h, 5, kAccentDim, 200);
        const std::string number = (i + 1 < 10 ? "0" : "") + std::to_string(i + 1);
        draw_text(c, text_, 12, y + 2, number, sel ? kText : kMuted);
        draw_text(c, text_, 40, y + 2, save_.rows[static_cast<std::size_t>(i)], kText, kWidth - 52);
    }
    int fy = kHeight - footer + 2;
    c.fill(0, fy - 4, kWidth, 1, kAccentDim);
    const auto detail = wrap_text(text_, save_.detail, kWidth - 24);
    for (std::size_t i = 0; i < 2; ++i, fy += text_.line_height() + 2)
        if (i < detail.size()) draw_text(c, text_, 12, fy, detail[i], kText, kWidth - 24);
    draw_text(c, text_, 12, kHeight - 4 - text_.line_height(), save_.hint, kAccent, kWidth - 24);
}

} // namespace p3p3ds::ui
