#pragma once
// Software drawing for the runner's own screens (New 3DS bottom screen, #156):
// an RGB565 image drawn by the CPU, then copied to the screen's framebuffer.
// No GPU: the PICA200 and the GE worker on core 2 stay the game's.
#include <cstdint>
#include <string_view>
#include <vector>

namespace p3p3ds::ui {

struct Rgb {
    std::uint8_t r{}, g{}, b{};
};

[[nodiscard]] constexpr std::uint16_t rgb565(Rgb c) noexcept {
    return static_cast<std::uint16_t>(((c.r >> 3) << 11) | ((c.g >> 2) << 5) | (c.b >> 3));
}
[[nodiscard]] constexpr Rgb from565(std::uint16_t p) noexcept {
    const auto r = static_cast<std::uint8_t>((p >> 11) & 0x1F), g = static_cast<std::uint8_t>((p >> 5) & 0x3F),
               b = static_cast<std::uint8_t>(p & 0x1F);
    return Rgb{static_cast<std::uint8_t>((r << 3) | (r >> 2)), static_cast<std::uint8_t>((g << 2) | (g >> 4)),
               static_cast<std::uint8_t>((b << 3) | (b >> 2))};
}

class Canvas {
public:
    Canvas(int width, int height) : width_(width), height_(height), pixels_(static_cast<std::size_t>(width) * height) {}

    [[nodiscard]] int width() const noexcept { return width_; }
    [[nodiscard]] int height() const noexcept { return height_; }
    [[nodiscard]] std::uint16_t at(int x, int y) const { return pixels_[static_cast<std::size_t>(y) * width_ + x]; }
    [[nodiscard]] const std::vector<std::uint16_t> &pixels() const noexcept { return pixels_; }

    void fill(int x, int y, int w, int h, Rgb color);
    // Top to bottom from `top` to `bottom`.
    void vgradient(int x, int y, int w, int h, Rgb top, Rgb bottom);
    // Rounded rectangle, anti-aliased corners, `alpha` 0-255 over what is there.
    void round_rect(int x, int y, int w, int h, int radius, Rgb color, std::uint8_t alpha = 255);
    // Coverage mask (0-255 per pixel, rows of `stride` bytes) in `color`.
    void mask(int x, int y, int w, int h, const std::uint8_t *alpha, int stride, Rgb color);
    void blend(int x, int y, Rgb color, std::uint8_t alpha);

    // 3DS framebuffers are stored rotated: column x from the bottom row up,
    // `height` pixels per column (libctru console.c, consoleDrawChar).
    void copy_rotated(std::uint16_t *framebuffer) const;

private:
    int width_, height_;
    std::vector<std::uint16_t> pixels_;
};

// UTF-8 to code points; invalid bytes give U+FFFD.
[[nodiscard]] char32_t next_codepoint(std::string_view text, std::size_t &at);

} // namespace p3p3ds::ui
