#pragma once
// H.264 Annex B helpers of the mvd:STD probe (platform/3ds/mvd_probe.cpp, #198),
// without 3DS dependencies so tests/test_annexb.cpp checks them on the PC.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace p3p3ds::annexb {

// Annex B reader: each NAL unit from its 3-byte start code (00 00 01) up to the
// zero bytes before the next one.
class NalReader {
public:
    explicit NalReader(std::FILE *f) : f_(f), buf_(4u << 20) {}

    bool next(std::vector<std::uint8_t> &nal) {
        for (;;) {
            const auto start = find_start(pos_);
            if (start == end_) { if (!refill()) return false; continue; }
            const auto after = find_start(start + 3);
            if (after == end_ && !eof_) { if (!refill()) return false; continue; }
            auto stop = after;
            while (stop > start + 3 && buf_[stop - 1] == 0) --stop;
            nal.assign(buf_.begin() + static_cast<std::ptrdiff_t>(start), buf_.begin() + static_cast<std::ptrdiff_t>(stop));
            pos_ = after;
            return true;
        }
    }

private:
    std::size_t find_start(std::size_t from) const {
        for (std::size_t i = from; i + 3 <= end_; ++i)
            if (buf_[i] == 0 && buf_[i + 1] == 0 && buf_[i + 2] == 1) return i;
        return end_;
    }
    // Keeps the bytes from pos_ and reads more; false when nothing is left.
    bool refill() {
        if (eof_) { pos_ = end_; return false; }
        std::memmove(buf_.data(), buf_.data() + pos_, end_ - pos_);
        end_ -= pos_;
        pos_ = 0;
        if (end_ == buf_.size()) buf_.resize(buf_.size() * 2); // a NAL unit larger than the buffer
        const auto got = std::fread(buf_.data() + end_, 1, buf_.size() - end_, f_);
        end_ += got;
        if (got == 0) eof_ = true;
        return end_ > 0;
    }

    std::FILE *f_;
    std::vector<std::uint8_t> buf_;
    std::size_t pos_ = 0, end_ = 0;
    bool eof_ = false;
};

// adler32 seeded with 0, as FFmpeg's framecrc (libavformat/framecrcenc.c), over every
// second byte from `first`.
inline std::uint32_t adler32_every_other(const std::uint8_t *data, std::size_t size, std::size_t first) {
    std::uint32_t a = 0, b = 0;
    for (std::size_t i = first; i < size; i += 2) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

} // namespace p3p3ds::annexb
