// SPDX-License-Identifier: GPL-3.0-or-later
// P3P3DS: vrcp, vnrcp, vrsq, vsqrt and vasin of the VFPU for both engines (#264). The rules were
// fitted to a PSP's own results, pspautotests cpu/vfpu/exact.expected; tests/test_vfpu_arith.cpp
// states how many of its rows they give bit for bit.
//
// - Results have 22 significand bits: the low two bits of the float are zero. vrcp and vsqrt cut
//   the exact value off there; vrsq adds a quarter of a step first.
// - Subnormal inputs and results are zero. An invalid operation gives 7F800001 or FF800001.
#pragma once

#include <bit>
#include <cmath>
#include <cstdint>

namespace psprecomp {
namespace vfpu_math {
inline constexpr std::uint32_t kSign = 0x80000000u, kInfinity = 0x7F800000u, kInvalid = 0x7F800001u, kSmallest = 0x00800000u;
inline float from_bits(std::uint32_t bits) { return std::bit_cast<float>(bits); }

// `rounded` is the nearest float to a positive exact value; `above`: it is larger than that value.
// Only a float that ends in 00 can have been rounded up over a step.
template <class Above>
float cut_off(float rounded, Above above) {
    const auto bits = std::bit_cast<std::uint32_t>(rounded);
    if ((bits & 3u) != 0u) return from_bits(bits & ~3u);
    return above() ? from_bits(bits - 4u) : rounded;
}
} // namespace vfpu_math

inline float vfpu_rcp(float x) {
    using namespace vfpu_math;
    const auto bits = std::bit_cast<std::uint32_t>(x), sign = bits & kSign, size = bits & ~kSign;
    if (size > kInfinity) return from_bits(sign | kInvalid);
    if (size < kSmallest) return from_bits(sign | kInfinity);
    const float a = from_bits(size), q = 1.0f / a;
    if (std::bit_cast<std::uint32_t>(q) < kSmallest) return from_bits(sign);
    // The product of two floats is exact in double. 0.1 times a power of two is a value the PSP
    // rounds up: 1/0.1 is 10 there (pspautotests cpu/vfpu/vector.expected).
    const float r = cut_off(q, [&] { return (bits & 0x007FFFFFu) != 0x004CCCCDu && static_cast<double>(q) * a > 1.0; });
    return from_bits(std::bit_cast<std::uint32_t>(r) | sign);
}

inline float vfpu_nrcp(float x) { return vfpu_math::from_bits(std::bit_cast<std::uint32_t>(vfpu_rcp(x)) ^ vfpu_math::kSign); }

inline float vfpu_sqrt(float x) {
    using namespace vfpu_math;
    const auto bits = std::bit_cast<std::uint32_t>(x), size = bits & ~kSign;
    if (size < kSmallest) return 0.0f;
    if (bits > kInfinity) return from_bits(kInvalid); // NaN or negative
    if (bits == kInfinity) return x;
    const float q = std::sqrt(x);
    return cut_off(q, [&] { return static_cast<double>(q) * q > x; });
}

inline float vfpu_rsq(float x) {
    using namespace vfpu_math;
    const auto bits = std::bit_cast<std::uint32_t>(x), sign = bits & kSign, size = bits & ~kSign;
    if (size < kSmallest) return from_bits(sign | kInfinity);
    if (bits > kInfinity) return from_bits(sign | kInvalid);
    if (bits == kInfinity) return 0.0f;
    return from_bits((std::bit_cast<std::uint32_t>(1.0f / std::sqrt(x)) + 1u) & ~3u);
}

// In quarter turns, on a grid of 2^-23.
inline float vfpu_asin(float x) {
    using namespace vfpu_math;
    const auto bits = std::bit_cast<std::uint32_t>(x), sign = bits & kSign, size = bits & ~kSign;
    if (size > 0x3F800000u) return from_bits(sign | kInvalid);
    const float quarters = std::asin(from_bits(size)) * 0.63661977236758134308f;
    const float r = static_cast<float>(static_cast<std::int32_t>(quarters * 8388608.0f)) * (1.0f / 8388608.0f);
    return from_bits(std::bit_cast<std::uint32_t>(r) | sign);
}
} // namespace psprecomp
