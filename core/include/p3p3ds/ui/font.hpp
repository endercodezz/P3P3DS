#pragma once
// Fonts for the runner's own screens (#156). Glyphs are coverage masks
// (0-255) cached per code point.
//
// SheetFont reads a CTR font's glyph sheets as libctru maps the console's
// system font (3ds/font.h): A4 or A8 sheets in the PICA200's tiled layout,
// `per_row` x `per_column` cells of `cell_width`+1 x `cell_height`+1 pixels
// each starting one pixel in (libctru font.c, fontCalcGlyphPos). The system
// font covers Latin, Cyrillic and Japanese, so labels from a translation file
// and save names typed in full-width letters both show; no font is shipped.
// BitmapFont is an 8x8 one-bit font (libctru's console font, the fallback).
#include "p3p3ds/ui/canvas.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace p3p3ds::ui {

struct Glyph {
    int left{};    // pixels from the pen position to the mask
    int advance{}; // pen movement
    int width{}, height{};
    std::vector<std::uint8_t> alpha; // width x height
};

class Font {
public:
    virtual ~Font() = default;
    [[nodiscard]] virtual const Glyph &glyph(char32_t cp) = 0;
    [[nodiscard]] virtual int line_height() const = 0; // glyph mask height
};

// Width (pixels) of a UTF-8 string; the pen stops at newlines.
[[nodiscard]] int text_width(Font &font, std::string_view text);
// Draws a UTF-8 line with its top at `y`; returns the pen's x after it.
// `max_width` > 0 cuts the text there, ending it with "...".
int draw_text(Canvas &canvas, Font &font, int x, int y, std::string_view text, Rgb color, int max_width = 0);
// Splits text into lines no wider than `width` at spaces (or anywhere, for a
// word longer than the line); newlines always split.
[[nodiscard]] std::vector<std::string> wrap_text(Font &font, std::string_view text, int width);

struct SheetFontInfo {
    const std::uint8_t *sheets{}; // all sheets, back to back
    std::uint32_t sheet_size{};   // bytes per sheet
    int sheet_count{};
    int sheet_width{}, sheet_height{};
    int format{};                 // GPU_TEXCOLOR: 0x8 = A8, 0xB = A4
    int cell_width{}, cell_height{};
    int per_row{}, per_column{};  // TGLP nRows (cells per line) and nLines
    struct Width { int left{}, glyph_width{}, char_width{}; };
    std::function<int(char32_t)> index;  // code point -> glyph index (-1: none)
    std::function<Width(int)> width;     // glyph index -> metrics
};

class SheetFont final : public Font {
public:
    // `pixel_height`: height the cells are scaled to (box filtered).
    SheetFont(SheetFontInfo info, int pixel_height);
    const Glyph &glyph(char32_t cp) override;
    [[nodiscard]] int line_height() const override { return height_; }

    // Coverage (0-15 for A4, 0-255 for A8) of a sheet texel; (x, y) from the
    // sheet's top-left, as fontCalcGlyphPos's texture coordinates place cells.
    [[nodiscard]] int texel(int sheet, int x, int y) const;

private:
    SheetFontInfo info_;
    int height_;
    std::unordered_map<char32_t, Glyph> cache_;
};

class BitmapFont final : public Font {
public:
    // `gfx`: 8 bytes per character, one per row from the top, bit 7 the left
    // column (libctru console.c, consoleDrawChar); characters from `first`.
    BitmapFont(const std::uint8_t *gfx, int first, int count) : gfx_(gfx), first_(first), count_(count) {}
    const Glyph &glyph(char32_t cp) override;
    [[nodiscard]] int line_height() const override { return 8; }

private:
    const std::uint8_t *gfx_;
    int first_, count_;
    std::unordered_map<char32_t, Glyph> cache_;
};

} // namespace p3p3ds::ui
