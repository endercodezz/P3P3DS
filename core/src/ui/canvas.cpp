#include "p3p3ds/ui/canvas.hpp"

#include <algorithm>
#include <cmath>

namespace p3p3ds::ui {

void Canvas::fill(int x, int y, int w, int h, Rgb color) {
    const int x0 = std::max(x, 0), y0 = std::max(y, 0), x1 = std::min(x + w, width_), y1 = std::min(y + h, height_);
    if (x0 >= x1 || y0 >= y1) return; // fully clipped
    const std::uint16_t p = rgb565(color);
    // Pointer arithmetic, not operator[]: the row end of the last row is one past the buffer (#164).
    std::uint16_t *const base = pixels_.data();
    for (int yy = y0; yy < y1; ++yy) {
        std::uint16_t *const row = base + static_cast<std::size_t>(yy) * width_;
        std::fill(row + x0, row + x1, p);
    }
}

void Canvas::vgradient(int x, int y, int w, int h, Rgb top, Rgb bottom) {
    for (int row = 0; row < h; ++row) {
        const int t = h > 1 ? row * 256 / (h - 1) : 0;
        auto mix = [t](std::uint8_t a, std::uint8_t b) { return static_cast<std::uint8_t>((a * (256 - t) + b * t) >> 8); };
        fill(x, y + row, w, 1, Rgb{mix(top.r, bottom.r), mix(top.g, bottom.g), mix(top.b, bottom.b)});
    }
}

void Canvas::blend(int x, int y, Rgb color, std::uint8_t alpha) {
    if (x < 0 || y < 0 || x >= width_ || y >= height_ || alpha == 0) return;
    std::uint16_t &p = pixels_[static_cast<std::size_t>(y) * width_ + x];
    if (alpha == 255) { p = rgb565(color); return; }
    const Rgb d = from565(p);
    auto mix = [alpha](std::uint8_t dst, std::uint8_t src) { return static_cast<std::uint8_t>((dst * (255 - alpha) + src * alpha + 127) / 255); };
    p = rgb565(Rgb{mix(d.r, color.r), mix(d.g, color.g), mix(d.b, color.b)});
}

void Canvas::round_rect(int x, int y, int w, int h, int radius, Rgb color, std::uint8_t alpha) {
    radius = std::clamp(radius, 0, std::min(w, h) / 2);
    for (int yy = 0; yy < h; ++yy)
        for (int xx = 0; xx < w; ++xx) {
            // Distance from the nearest corner centre, for pixels in a corner square.
            const int cx = xx < radius ? radius - 1 - xx : xx >= w - radius ? xx - (w - radius) : -1;
            const int cy = yy < radius ? radius - 1 - yy : yy >= h - radius ? yy - (h - radius) : -1;
            int cover = 255;
            if (cx >= 0 && cy >= 0) {
                const float d = std::sqrt(static_cast<float>((cx + 0.5f) * (cx + 0.5f) + (cy + 0.5f) * (cy + 0.5f)));
                const float edge = static_cast<float>(radius) - d + 0.5f; // > 1 inside, < 0 outside
                cover = edge >= 1.0f ? 255 : edge <= 0.0f ? 0 : static_cast<int>(edge * 255.0f);
            }
            if (cover > 0) blend(x + xx, y + yy, color, static_cast<std::uint8_t>(cover * alpha / 255));
        }
}

void Canvas::mask(int x, int y, int w, int h, const std::uint8_t *alpha, int stride, Rgb color) {
    for (int yy = 0; yy < h; ++yy)
        for (int xx = 0; xx < w; ++xx) blend(x + xx, y + yy, color, alpha[static_cast<std::size_t>(yy) * stride + xx]);
}

void Canvas::copy_rotated(std::uint16_t *framebuffer) const {
    for (int x = 0; x < width_; ++x) {
        std::uint16_t *column = framebuffer + static_cast<std::size_t>(x) * height_;
        for (int y = 0; y < height_; ++y) column[height_ - 1 - y] = pixels_[static_cast<std::size_t>(y) * width_ + x];
    }
}

char32_t next_codepoint(std::string_view text, std::size_t &at) {
    const auto c = static_cast<unsigned char>(text[at++]);
    if (c < 0x80) return c;
    int extra = c >= 0xF0 && c < 0xF8 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : -1;
    if (extra < 0) return 0xFFFD;
    char32_t cp = c & (0x3F >> extra);
    for (; extra > 0; --extra) {
        if (at >= text.size() || (static_cast<unsigned char>(text[at]) & 0xC0) != 0x80) return 0xFFFD;
        cp = (cp << 6) | (static_cast<unsigned char>(text[at++]) & 0x3F);
    }
    return cp;
}

} // namespace p3p3ds::ui
