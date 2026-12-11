#pragma once

#include "psprecomp/runtime.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace psprecomp {

// ULUS-10512 0x08B57284. The two lv.q groups populate consecutive VFPU
// columns. Keep the product local until every input has been consumed,
// including when the guest destination overlaps either input.
inline void p3p_matrix_product(AllegrexContext &ctx,
                                  const GuestMemory::AotFastView &memory) {
    const auto destination = ctx.gpr[4];
    ctx.gpr[2] = destination;
    float *left = ctx.vfpu.data() + 16;
    float *right = ctx.vfpu.data() + 32;
    for (unsigned column = 0; column < 4; ++column)
        memory.aot_loadq(ctx.gpr[5] + 16 * column, left + 4 * column);
    for (unsigned column = 0; column < 4; ++column)
        memory.aot_loadq(ctx.gpr[6] + 16 * column, right + 4 * column);

    // vmmul.q E000, M200, E100. Match vfpu_mmul_lane's accumulation
    // order, including its initial positive zero.
    float product[16];
    for (unsigned column = 0; column < 4; ++column) {
        const float *weights = right + 4 * column;
        // Spell out the four terms so GCC does not emit a counted dot loop.
        for (unsigned row = 0; row < 4; ++row) {
            float sum = 0.0f;
            sum += weights[0] * left[row];
            sum += weights[1] * left[4 + row];
            sum += weights[2] * left[8 + row];
            sum += weights[3] * left[12 + row];
            product[4 * column + row] = sum;
        }
    }
    // Multiple NaN operands can propagate distinct payloads depending on
    // register allocation. Use the original AOT operation for those results.
    if (std::any_of(std::begin(product), std::end(product), [](float x) { return std::isnan(x); })) {
        ctx.execute_vfpu_vmmul_ct<32u, 8u, 36u, 4u>();
        std::memcpy(product, ctx.vfpu.data(), sizeof product);
    } else {
        std::memcpy(ctx.vfpu.data(), product, sizeof product);
        ctx.eat_vfpu_prefixes();
    }
    for (unsigned column = 0; column < 4; ++column)
        memory.aot_storeq(destination + 16 * column, product + 4 * column);
}
inline bool matrix_check_enabled{};
inline std::uint64_t matrix_checked{}, matrix_mismatches{};

inline void p3p_native_matrix_mul(Runtime &, AllegrexContext &ctx,
                                  const GuestMemory::AotFastView &memory) {
    if (!matrix_check_enabled) {
        p3p_matrix_product(ctx, memory);
        return;
    }
    AllegrexContext reference = ctx;
    reference.gpr[2] = reference.gpr[4];
    // Original lv.q, vmmul.q, sv.q sequence. Read every source before
    // executing the replacement, since the destination may alias an input.
    for (unsigned i = 0; i < 8; ++i) {
        float quad[4];
        memory.aot_loadq(reference.gpr[5 + i / 4] + 16 * (i % 4), quad);
        reference.write_vfpu_vector(quad, 4 + i, 4);
    }
    reference.execute_vfpu_vmmul_ct<32u, 8u, 36u, 4u>();
    p3p_matrix_product(ctx, memory);
    float expected[16], actual[16];
    for (unsigned i = 0; i < 4; ++i) {
        reference.read_vfpu_vector(expected + 4 * i, i, 4);
        memory.aot_loadq(reference.gpr[4] + 16 * i, actual + 4 * i);
    }
    ++matrix_checked;
    if (std::memcmp(actual, expected, sizeof actual) ||
        std::memcmp(ctx.vfpu.data(), reference.vfpu.data(), sizeof ctx.vfpu) ||
        ctx.gpr != reference.gpr ||
        std::memcmp(ctx.fpr.data(), reference.fpr.data(), sizeof ctx.fpr) ||
        ctx.pc != reference.pc || ctx.vfpu_ctrl != reference.vfpu_ctrl) {
        ++matrix_mismatches;
        ctx = reference;
        for (unsigned i = 0; i < 4; ++i)
            memory.aot_storeq(ctx.gpr[4] + 16 * i, expected + 4 * i);
    }
}
} // namespace psprecomp
