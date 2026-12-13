// SPDX-License-Identifier: GPL-3.0-or-later
#include "p3p3ds/interpreter.hpp"

#include <cstdint>
#include <iostream>

int main() {
    using U32 = std::uint32_t;
    using U64 = std::uint64_t;
    psprecomp::Runtime rt;
    p3p3ds::Interpreter interpreter;
    auto &ctx = rt.cpu();
    constexpr U32 pc = 0x08804000u;
    unsigned failures = 0;
    auto check = [&](U32 word, U32 a, U32 b, U64 initial, U64 expected) {
        rt.memory().store32(pc, word);
        ctx.pc = pc;
        ctx.gpr[4] = a;
        ctx.gpr[5] = b;
        ctx.hi = static_cast<U32>(initial >> 32);
        ctx.lo = static_cast<U32>(initial);
        const auto step = interpreter.step(rt, ctx);
        const U64 actual = (U64{ctx.hi} << 32) | ctx.lo;
        if (step != p3p3ds::Interpreter::Step::Continue || actual != expected) {
            std::cerr << std::hex << "word=" << word << " a=" << a << " b=" << b
                      << " HI:LO=" << actual << " expected=" << expected << '\n';
            ++failures;
        }
    };

    // cpu_alu/cpu_div.expected plus both sides of the 16-bit boundary.
    for (U32 op : {0x0080001Bu, 0x0085001Bu}) { // divu a0, zero / a1
        check(op, 0, 0, 1, 0xFFFF);
        check(op, 100, 0, 0, 0x000000640000FFFFull);
        check(op, 0xFFFF, 0, 0, 0x0000FFFF0000FFFFull);
        check(op, 0x10000, 0, 0, 0x00010000FFFFFFFFull);
        check(op, 0xFFFFFFFFu, 0, 0, 0xFFFFFFFFFFFFFFFFull);
    }
    check(0x0085001Bu, 100, 7, 0, 0x000000020000000Eull);

    // Signed products, modulo-2^64 accumulation. Exercise both directions
    // across the signed limit under UBSan, including negative products.
    constexpr U32 madd = 0x0085001Cu, msub = 0x0085002Eu;
    constexpr U64 sign = U64{1} << 63;
    check(madd, 1, 1, sign - 1, sign);
    check(msub, 1, 1, sign, sign - 1);
    check(madd, 0xFFFFFFFFu, 1, sign, sign - 1);
    check(msub, 0xFFFFFFFFu, 1, sign - 1, sign);
    check(madd, 0x80000000u, 0x80000000u, 0, sign >> 1);
    check(msub, 0x80000000u, 2, 0, U64{1} << 32);
    return failures ? 1 : 0;
}
