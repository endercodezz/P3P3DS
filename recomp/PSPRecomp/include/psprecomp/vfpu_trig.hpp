// Copyright (c) 2012- PPSSPP Project.

// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 2.0 or later versions.

// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License 2.0 for more details.

// A copy of the GPL 2.0 should have been included with the program.
// If not, see http://www.gnu.org/licenses/

// Official git repository and contact information can be found at
// https://github.com/hrydgard/ppsspp and http://www.ppsspp.org/.

// P3P3DS: the sine and cosine of the VFPU (vsin, vcos, vnsin, vrot; #257), taken on 2026-12-19
// from Core/MIPS/MIPSVFPUUtils.cpp of PPSSPP f92340c092e800145f859f67de249ad2c43e10ae. The
// coefficients were fitted by PPSSPP to the output of fp64's tables
// (https://github.com/hrydgard/ppsspp/issues/16946). Changes: only this function family, in a
// header and a namespace, with C++20 bit operations. Checked against the PSP transcript
// pspautotests cpu/vfpu/exact.expected by tests/test_vfpu_trig.cpp.

#pragma once

#include <bit>
#include <cstdint>
#include <cstdlib>

namespace psprecomp {
namespace vfpu_math {

// One quadratic interpolator with 128 segments: the top 7 bits of a 23-bit index pick the segment,
// the other 16 bits, x2, enter the linear term in full. The sum is a significand in ulps of a
// per-segment exponent e, truncated to 22 bits like every VFPU result.
struct VFPUSegment {
	std::int32_t c0;  // value at x2 = 0, in ulps of 2^(e - 150), implicit bit included
	std::int32_t m;   // slope in 2^-17 ulps per step of x2
	std::int16_t n;   // squared term coefficient
	std::int16_t e;   // binade whose ulps the segment works in
};

// sin(pi/2 * (1 - y)) for y in [0, 1): the hardware indexes the quarter wave from the top.
inline constexpr VFPUSegment vfpu_sin_segments[128] = {
	{ 0x100013C, -0x00009DC, -0x09E, 0x7E }, { 0x0FFFC4D, -0x0001D9C, -0x09E, 0x7E },
	{ 0x0FFED7F, -0x0003158, -0x09E, 0x7E }, { 0x0FFD4D3, -0x0004510, -0x09E, 0x7E },
	{ 0x0FFB24B, -0x00058C8, -0x09E, 0x7E }, { 0x0FF85E7, -0x0006C7C, -0x09E, 0x7E },
	{ 0x0FF4FA7, -0x0008028, -0x09D, 0x7E }, { 0x0FF0F92, -0x00093D4, -0x09D, 0x7E },
	{ 0x0FEC5A7, -0x000A778, -0x09D, 0x7E }, { 0x0FE71EA, -0x000BB18, -0x09D, 0x7E },
	{ 0x0FE145E, -0x000CEB0, -0x09D, 0x7E }, { 0x0FDAD04, -0x000E240, -0x09C, 0x7E },
	{ 0x0FD3BE4, -0x000F5C4, -0x09C, 0x7E }, { 0x0FCC101, -0x0010940, -0x09C, 0x7E },
	{ 0x0FC3C5E, -0x0011CB4, -0x09B, 0x7E }, { 0x0FBAE03, -0x001301C, -0x09B, 0x7E },
	{ 0x0FB15F4, -0x0014378, -0x09B, 0x7E }, { 0x0FA7436, -0x00156C8, -0x09A, 0x7E },
	{ 0x0F9C8D1, -0x0016A08, -0x09A, 0x7E }, { 0x0F913CC, -0x0017D40, -0x09A, 0x7E },
	{ 0x0F8552A, -0x0019064, -0x099, 0x7E }, { 0x0F78CF7, -0x001A37C, -0x099, 0x7E },
	{ 0x0F6BB37, -0x001B680, -0x098, 0x7E }, { 0x0F5DFF4, -0x001C974, -0x097, 0x7E },
	{ 0x0F4FB39, -0x001DC5C, -0x097, 0x7E }, { 0x0F40D0B, -0x001EF2C, -0x097, 0x7E },
	{ 0x0F31573, -0x00201E8, -0x096, 0x7E }, { 0x0F2147C, -0x0021494, -0x095, 0x7E },
	{ 0x0F10A30, -0x0022728, -0x094, 0x7E }, { 0x0EFF69B, -0x00239A8, -0x094, 0x7E },
	{ 0x0EED9C4, -0x0024C14, -0x093, 0x7E }, { 0x0EDB3B7, -0x0025E68, -0x092, 0x7E },
	{ 0x0EC8482, -0x00270A4, -0x092, 0x7E }, { 0x0EB4C2E, -0x00282C8, -0x091, 0x7E },
	{ 0x0EA0AC7, -0x00294D4, -0x090, 0x7E }, { 0x0E8C05A, -0x002A6C8, -0x08F, 0x7E },
	{ 0x0E76CF4, -0x002B8A0, -0x08E, 0x7E }, { 0x0E610A2, -0x002CA5C, -0x08D, 0x7E },
	{ 0x0E4AB73, -0x002DBFC, -0x08D, 0x7E }, { 0x0E33D72, -0x002ED84, -0x08C, 0x7E },
	{ 0x0E1C6AE, -0x002FEEC, -0x08B, 0x7E }, { 0x0E04735, -0x0031038, -0x08A, 0x7E },
	{ 0x0DEBF17, -0x0032164, -0x089, 0x7E }, { 0x0DD2E63, -0x0033270, -0x088, 0x7E },
	{ 0x0DB9528, -0x0034360, -0x087, 0x7E }, { 0x0D9F376, -0x003542C, -0x086, 0x7E },
	{ 0x0D8495D, -0x00364DC, -0x085, 0x7E }, { 0x0D696ED, -0x0037568, -0x084, 0x7E },
	{ 0x0D4DC37, -0x00385D0, -0x083, 0x7E }, { 0x0D3194D, -0x0039618, -0x082, 0x7E },
	{ 0x0D14E3F, -0x003A63C, -0x081, 0x7E }, { 0x0CF7B1F, -0x003B638, -0x080, 0x7E },
	{ 0x0CD9FFE, -0x003C614, -0x07E, 0x7E }, { 0x0CBBCF2, -0x003D5CC, -0x07D, 0x7E },
	{ 0x0C9D20A, -0x003E558, -0x07C, 0x7E }, { 0x0C7DF5B, -0x003F4C4, -0x07B, 0x7E },
	{ 0x0C5E4F7, -0x0040404, -0x07A, 0x7E }, { 0x0C3E2F2, -0x0041320, -0x079, 0x7E },
	{ 0x0C1D95E, -0x0042210, -0x077, 0x7E }, { 0x0BFC853, -0x00430DC, -0x076, 0x7E },
	{ 0x0BDAFE3, -0x0043F7C, -0x075, 0x7E }, { 0x0BB9021, -0x0044DF0, -0x073, 0x7E },
	{ 0x0B96926, -0x0045C3C, -0x072, 0x7E }, { 0x0B73B05, -0x0046A60, -0x071, 0x7E },
	{ 0x0B505D1, -0x0047854, -0x06F, 0x7E }, { 0x0B2C9A5, -0x004861C, -0x06E, 0x7E },
	{ 0x0B08693, -0x00493B8, -0x06C, 0x7E }, { 0x0AE3CB4, -0x004A128, -0x06B, 0x7E },
	{ 0x0ABEC1C, -0x004AE68, -0x069, 0x7E }, { 0x0A994E5, -0x004BB7C, -0x068, 0x7E },
	{ 0x0A73722, -0x004C860, -0x066, 0x7E }, { 0x0A4D2EF, -0x004D518, -0x065, 0x7E },
	{ 0x0A26861, -0x004E19C, -0x064, 0x7E }, { 0x09FF78F, -0x004EDF4, -0x062, 0x7E },
	{ 0x09D8091, -0x004FA14, -0x060, 0x7E }, { 0x09B0384, -0x005060C, -0x05F, 0x7E },
	{ 0x098807A, -0x00511CC, -0x05D, 0x7E }, { 0x095F791, -0x0051D5C, -0x05C, 0x7E },
	{ 0x09368DE, -0x00528B8, -0x05A, 0x7E }, { 0x090D47D, -0x00533E4, -0x058, 0x7E },
	{ 0x08E3A88, -0x0053EDC, -0x057, 0x7E }, { 0x08B9B15, -0x00549A0, -0x055, 0x7E },
	{ 0x088F643, -0x0055430, -0x054, 0x7E }, { 0x0864C26, -0x0055E88, -0x052, 0x7E },
	{ 0x0839CDD, -0x00568B0, -0x050, 0x7E }, { 0x080E882, -0x00572A0, -0x04F, 0x7E },
	{ 0x0FC5E5B, -0x00AF8B8, -0x09A, 0x7D }, { 0x0F6E1F7, -0x00B0BC0, -0x096, 0x7D },
	{ 0x0F15C10, -0x00B1E5C, -0x093, 0x7D }, { 0x0EBCCDB, -0x00B308C, -0x090, 0x7D },
	{ 0x0E6348D, -0x00B424C, -0x08C, 0x7D }, { 0x0E09361, -0x00B539C, -0x089, 0x7D },
	{ 0x0DAE98A, -0x00B647C, -0x085, 0x7D }, { 0x0D53745, -0x00B74EC, -0x082, 0x7D },
	{ 0x0CF7CC6, -0x00B84EC, -0x07E, 0x7D }, { 0x0C9BA49, -0x00B947C, -0x07B, 0x7D },
	{ 0x0C3F003, -0x00BA394, -0x077, 0x7D }, { 0x0BE1E30, -0x00BB240, -0x073, 0x7D },
	{ 0x0B8450A, -0x00BC074, -0x070, 0x7D }, { 0x0B264C7, -0x00BCE34, -0x06C, 0x7D },
	{ 0x0AC7DA6, -0x00BDB84, -0x069, 0x7D }, { 0x0A68FDC, -0x00BE858, -0x065, 0x7D },
	{ 0x0A09BA7, -0x00BF4BC, -0x061, 0x7D }, { 0x09AA142, -0x00C00A8, -0x05E, 0x7D },
	{ 0x094A0E5, -0x00C0C1C, -0x05A, 0x7D }, { 0x08E9ACE, -0x00C171C, -0x056, 0x7D },
	{ 0x0888F37, -0x00C21A4, -0x052, 0x7D }, { 0x0827E5E, -0x00C2BB4, -0x04F, 0x7D },
	{ 0x0F8D0F8, -0x0186A98, -0x096, 0x7C }, { 0x0EC9B9D, -0x0187CD8, -0x08F, 0x7C },
	{ 0x0E05D21, -0x0188E24, -0x087, 0x7C }, { 0x0D415FF, -0x0189E7C, -0x07F, 0x7C },
	{ 0x0C7C6B0, -0x018ADE4, -0x077, 0x7C }, { 0x0BB6FAF, -0x018BC58, -0x070, 0x7C },
	{ 0x0AF1172, -0x018C9D8, -0x068, 0x7C }, { 0x0A2AC78, -0x018D664, -0x061, 0x7C },
	{ 0x0964135, -0x018E1F8, -0x059, 0x7C }, { 0x089D028, -0x018EC98, -0x051, 0x7C },
	{ 0x0FAB399, -0x031EC88, -0x093, 0x7B }, { 0x0E1BD36, -0x031FDF0, -0x084, 0x7B },
	{ 0x0C8BE1E, -0x0320D6C, -0x074, 0x7B }, { 0x0AFB74A, -0x0321AF4, -0x065, 0x7B },
	{ 0x096A9AF, -0x0322694, -0x055, 0x7B }, { 0x0FB2C8C, -0x0646088, -0x08C, 0x7A },
	{ 0x0C8FC0A, -0x0647008, -0x06D, 0x7A }, { 0x096C3C8, -0x0647BA8, -0x04E, 0x7A },
	{ 0x0C90B6A, -0x0C906D0, -0x05D, 0x79 }, { 0x0C90F0C, -0x1921D20, -0x03E, 0x78 },
};

// The squarer only sees the top 10 bits of x2, as a distance from the middle of the segment.
inline std::int32_t vfpu_square(std::uint32_t x2) {
	const std::int32_t t = std::abs(std::int32_t(x2 >> 6) - 512);
	return (t * t + 255) >> 8;
}

// The untruncated result, in ulps of 2^(seg.e - 150).
inline std::int32_t vfpu_interp(const VFPUSegment &seg, std::uint32_t x2) {
	return seg.c0 + std::int32_t(((std::int64_t)seg.m * x2) >> 17) + ((seg.n * vfpu_square(x2)) >> 9);
}

// Sine of a quarter-wave angle arg in [0, 2^23] (0 to pi/2), in fixed point with 28 fraction bits.
// The segments are indexed from the top of the quarter wave. Each has its own exponent, and its
// results are truncated to 4 of its ulps even where they fall into a lower binade.
inline std::uint32_t vfpu_sin_fixed(std::uint32_t arg) {
	if (arg == 0u) return 0u;
	if (arg == 0x00800000u) return 0x10000000u;
	const std::uint32_t y = 0x00800000u - arg;
	const VFPUSegment &seg = vfpu_sin_segments[y >> 16];
	const std::uint32_t v = std::uint32_t(vfpu_interp(seg, y & 0xFFFF)) & ~3u;
	return seg.e >= 122 ? v << (seg.e - 122) : v >> (122 - seg.e);
}

// Reduces an angle in quarter turns (the VFPU's unit) to a half turn, in units of 2^-23 quarter
// turns. Sets *odd for an odd half turn, where the sine changes sign. Returns false for inf and NaN.
inline bool vfpu_sin_reduce(std::uint32_t bits, std::uint32_t *angle, bool *odd) {
	const std::uint32_t exponent = (bits >> 23) & 0xFFu;
	std::uint32_t significand = (bits & 0x007FFFFFu) | 0x00800000u;
	if (exponent == 0xFFu)
		return false;
	if (exponent < 0x7Fu) {
		if (exponent < 0x7Fu - 23u) significand = 0u;
		else significand >>= (0x7F - exponent);
	} else if (exponent > 0x7Fu) {
		// There is weirdness for large exponents.
		if (exponent - 0x7Fu >= 25u && exponent - 0x7Fu < 32u) significand = 0u;
		else if ((exponent & 0x9Fu) == 0x9Fu) significand = 0u;
		else significand <<= ((exponent - 0x7Fu) & 31);
	}
	*odd = (significand >> 24) & 1;
	*angle = significand & 0x00FFFFFFu;
	return true;
}

// Float bits of v * 2^-fracBits, with the sign bit set if negative (also for zero). v has to fit
// in a float's significand, which every result here does, since the VFPU keeps 22 bits.
inline std::uint32_t vfpu_fixed_to_bits(std::uint64_t v, int fracBits, bool negative) {
	const std::uint32_t sign = negative ? 0x80000000u : 0u;
	if (v == 0)
		return sign;
	const int top = 63 - std::countl_zero(v);
	const std::uint64_t significand = top <= 23 ? v << (23 - top) : v >> (top - 23);
	return sign + (std::uint32_t(top - fracBits + 127) << 23) + (std::uint32_t(significand) & 0x007FFFFFu);
}

inline std::uint32_t vfpu_sin_from_reduced(std::uint32_t angle, bool negate) {
	if (angle > 0x00800000u) angle = 0x01000000u - angle;
	return vfpu_fixed_to_bits(vfpu_sin_fixed(angle), 28, negate);
}

inline std::uint32_t vfpu_cos_from_reduced(std::uint32_t angle, bool negate) {
	if (angle >= 0x00800000u) {
		angle = 0x01000000u - angle;
		negate = !negate;
	}
	return vfpu_fixed_to_bits(vfpu_sin_fixed(0x00800000u - angle), 28, negate);
}

} // namespace vfpu_math

// The angle is in quarter turns. An infinity or NaN gives the VFPU's signaling NaN, so the results
// are built from bits.
[[nodiscard]] inline float vfpu_sin(float x) noexcept {
	const std::uint32_t bits = std::bit_cast<std::uint32_t>(x);
	std::uint32_t angle;
	bool odd;
	if (!vfpu_math::vfpu_sin_reduce(bits, &angle, &odd))
		return std::bit_cast<float>((bits & 0x80000000u) ^ 0x7F800001u);
	return std::bit_cast<float>(vfpu_math::vfpu_sin_from_reduced(angle, (bits >> 31) != odd));
}

[[nodiscard]] inline float vfpu_cos(float x) noexcept {
	std::uint32_t angle;
	bool odd;
	if (!vfpu_math::vfpu_sin_reduce(std::bit_cast<std::uint32_t>(x), &angle, &odd))
		return std::bit_cast<float>(0x7F800001u);
	return std::bit_cast<float>(vfpu_math::vfpu_cos_from_reduced(angle, odd));
}

[[nodiscard]] inline float vfpu_nsin(float x) noexcept {
	return std::bit_cast<float>(std::bit_cast<std::uint32_t>(vfpu_sin(x)) ^ 0x80000000u);
}

} // namespace psprecomp
