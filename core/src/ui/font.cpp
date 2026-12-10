#include "p3p3ds/ui/font.hpp"

#include <algorithm>
#include <cmath>

namespace p3p3ds::ui {
namespace {

// Bits of x go to the even positions, bits of y to the odd ones (PICA200
// 8x8 tile order, as citra's MortonInterleave).
int morton(int x, int y) {
    int m = 0;
    for (int bit = 0; bit < 3; ++bit) m |= ((x >> bit) & 1) << (2 * bit) | ((y >> bit) & 1) << (2 * bit + 1);
    return m;
}

} // namespace

int text_width(Font &font, std::string_view text) {
    int width = 0;
    for (std::size_t at = 0; at < text.size();) {
        const char32_t cp = next_codepoint(text, at);
        if (cp == '\n') break;
        width += font.glyph(cp).advance;
    }
    return width;
}

int draw_text(Canvas &canvas, Font &font, int x, int y, std::string_view text, Rgb color, int max_width) {
    const int limit = max_width > 0 ? x + max_width : 1 << 30;
    const int dots = max_width > 0 ? 3 * font.glyph('.').advance : 0;
    const bool fits = max_width <= 0 || text_width(font, text) <= max_width;
    int pen = x;
    for (std::size_t at = 0; at < text.size();) {
        const char32_t cp = next_codepoint(text, at);
        if (cp == '\n') break;
        const Glyph &g = font.glyph(cp);
        if (!fits && pen + g.advance > limit - dots) {
            for (int i = 0; i < 3; ++i) {
                const Glyph &d = font.glyph('.');
                canvas.mask(pen + d.left, y, d.width, d.height, d.alpha.data(), d.width, color);
                pen += d.advance;
            }
            break;
        }
        if (!g.alpha.empty()) canvas.mask(pen + g.left, y, g.width, g.height, g.alpha.data(), g.width, color);
        pen += g.advance;
    }
    return pen;
}

std::vector<std::string> wrap_text(Font &font, std::string_view text, int width) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        std::string_view paragraph = text.substr(start, end - start);
        std::string line;
        int line_width = 0;
        std::size_t at = 0;
        while (at < paragraph.size()) {
            // Next word, with the spaces before it.
            std::size_t word_end = at;
            while (word_end < paragraph.size() && paragraph[word_end] == ' ') ++word_end;
            while (word_end < paragraph.size() && paragraph[word_end] != ' ') ++word_end;
            const std::string_view word = paragraph.substr(at, word_end - at);
            const int w = text_width(font, word);
            if (line_width + w <= width || line.empty()) {
                if (line.empty() && w > width) {
                    // A word wider than the line: as many characters as fit.
                    std::size_t i = 0;
                    std::size_t trimmed = word.find_first_not_of(' ');
                    std::string_view rest = word.substr(trimmed == std::string_view::npos ? word.size() : trimmed);
                    int pen = 0;
                    std::string part;
                    while (i < rest.size()) {
                        std::size_t next = i;
                        const char32_t cp = next_codepoint(rest, next);
                        const int a = font.glyph(cp).advance;
                        if (pen + a > width && !part.empty()) { lines.push_back(part); part.clear(); pen = 0; }
                        part.append(rest.substr(i, next - i));
                        pen += a;
                        i = next;
                    }
                    line = part;
                    line_width = pen;
                } else {
                    line.append(line.empty() ? word.substr(std::min(word.find_first_not_of(' '), word.size())) : word);
                    line_width = text_width(font, line);
                }
            } else {
                lines.push_back(line);
                const std::size_t first = word.find_first_not_of(' ');
                line = std::string(word.substr(first == std::string_view::npos ? word.size() : first));
                line_width = text_width(font, line);
            }
            at = word_end;
        }
        lines.push_back(line);
        if (end == text.size()) break;
        start = end + 1;
    }
    return lines;
}

SheetFont::SheetFont(SheetFontInfo info, int pixel_height) : info_(std::move(info)), height_(std::max(pixel_height, 1)) {}

int SheetFont::texel(int sheet, int x, int y) const {
    if (sheet < 0 || sheet >= info_.sheet_count || x < 0 || y < 0 || x >= info_.sheet_width || y >= info_.sheet_height) return 0;
    const std::uint8_t *data = info_.sheets + static_cast<std::size_t>(sheet) * info_.sheet_size;
    const int offset = ((y >> 3) * (info_.sheet_width >> 3) + (x >> 3)) * 64 + morton(x & 7, y & 7);
    if (info_.format == 0xB) return (data[offset >> 1] >> ((offset & 1) ? 4 : 0)) & 0xF; // A4: low nibble first
    if (info_.format == 0x8) return data[offset];                                         // A8
    return 0;
}

const Glyph &SheetFont::glyph(char32_t cp) {
    if (const auto it = cache_.find(cp); it != cache_.end()) return it->second;
    Glyph g;
    int index = info_.index ? info_.index(cp) : -1;
    const int per_sheet = info_.per_row * info_.per_column;
    if (index >= 0 && per_sheet > 0 && info_.cell_height > 0) {
        const auto w = info_.width(index);
        const float scale = static_cast<float>(height_) / static_cast<float>(info_.cell_height);
        g.left = static_cast<int>(std::lround(w.left * scale));
        g.advance = std::max(1, static_cast<int>(std::lround(w.char_width * scale)));
        g.width = std::max(1, static_cast<int>(std::ceil(w.glyph_width * scale)));
        g.height = height_;
        g.alpha.assign(static_cast<std::size_t>(g.width) * g.height, 0);
        const int sheet = index / per_sheet, cell = index % per_sheet;
        const int x0 = (cell % info_.per_row) * (info_.cell_width + 1) + 1;
        const int y0 = (cell / info_.per_row) * (info_.cell_height + 1) + 1;
        const int max = info_.format == 0xB ? 15 : 255;
        // Box filter: each output pixel averages the cell texels it covers
        // (4x4 samples per output pixel).
        constexpr int kSub = 4;
        for (int oy = 0; oy < g.height; ++oy)
            for (int ox = 0; ox < g.width; ++ox) {
                int sum = 0;
                for (int sy = 0; sy < kSub; ++sy)
                    for (int sx = 0; sx < kSub; ++sx) {
                        const int tx = static_cast<int>((ox + (sx + 0.5f) / kSub) / scale);
                        const int ty = static_cast<int>((oy + (sy + 0.5f) / kSub) / scale);
                        if (tx < w.glyph_width && ty < info_.cell_height) sum += texel(sheet, x0 + tx, y0 + ty);
                    }
                g.alpha[static_cast<std::size_t>(oy) * g.width + ox] = static_cast<std::uint8_t>(std::min(255, sum * 255 / (max * kSub * kSub)));
            }
    } else {
        g.advance = std::max(1, height_ / 3); // unknown character: a space
    }
    return cache_.emplace(cp, std::move(g)).first->second;
}

const Glyph &BitmapFont::glyph(char32_t cp) {
    if (const auto it = cache_.find(cp); it != cache_.end()) return it->second;
    Glyph g;
    g.width = g.height = g.advance = 8;
    g.alpha.assign(64, 0);
    const int c = cp < 0x80 ? static_cast<int>(cp) - first_ : '?' - first_;
    if (gfx_ != nullptr && c >= 0 && c < count_)
        for (int row = 0; row < 8; ++row)
            for (int col = 0; col < 8; ++col)
                if (gfx_[c * 8 + row] & (0x80 >> col)) g.alpha[static_cast<std::size_t>(row) * 8 + col] = 255;
    return cache_.emplace(cp, std::move(g)).first->second;
}

} // namespace p3p3ds::ui
