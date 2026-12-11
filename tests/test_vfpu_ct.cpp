// Compile-time VFPU helpers used by the generated code (PSPRecomp
// allegrex_context.hpp, P3P3DS patch) against the generic helpers they
// replace: matrix read/write for every matrix register and side, vmmul against
// the loop the code generator emitted before, matrix init / vmmov / vmscl with
// and without prefixes, the no-prefix fast path of vector writes, and the
// lv.q / sv.q memory accessors. Every float is compared bit for bit.
#include "psprecomp/allegrex_context.hpp"
#include "psprecomp/guest_memory.hpp"

#include <bit>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <random>
#include <utility>

namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " << #x << "\n"; ++failures; } } while (0)

using psprecomp::AllegrexContext;
std::mt19937 rng(12345u);

void randomize(AllegrexContext &c) {
    std::uniform_real_distribution<float> d(-4.0f, 4.0f);
    for (auto &v : c.vfpu) v = d(rng);
    c.vfpu[5] = -0.0f; // signed zeros take part in the sums
    c.vfpu[77] = 0.0f;
}

bool same(const AllegrexContext &a, const AllegrexContext &b) {
    return std::memcmp(a.vfpu.data(), b.vfpu.data(), sizeof a.vfpu) == 0 &&
           a.vfpu_ctrl == b.vfpu_ctrl;
}

// The vmmul the code generator emitted before the compile-time form.
void vmmul_generic(AllegrexContext &ctx, std::uint32_t d, std::uint32_t s, std::uint32_t t, std::uint32_t side) {
    float vfpu_s[16]{}, vfpu_t[16]{}, vfpu_d[16]{};
    ctx.read_vfpu_matrix(vfpu_s, s, side);
    ctx.read_vfpu_matrix(vfpu_t, t, side);
    for (std::uint32_t a = 0; a < side; ++a)
        for (std::uint32_t b = 0; b < side; ++b) {
            float sum = 0.0f;
            for (std::uint32_t c = 0; c < side; ++c) sum += vfpu_s[b * 4u + c] * vfpu_t[a * 4u + c];
            vfpu_d[a * 4u + b] = sum;
        }
    ctx.write_vfpu_matrix(vfpu_d, d, side);
    ctx.eat_vfpu_prefixes();
}

template <std::uint32_t R, std::uint32_t Side>
void check_matrix_rw() {
    AllegrexContext a;
    randomize(a);
    float x[16]{}, y[16]{};
    a.read_vfpu_matrix(x, R, Side);
    a.read_vfpu_matrix_ct<R, Side>(y);
    for (std::uint32_t j = 0; j < Side; ++j)
        for (std::uint32_t i = 0; i < Side; ++i) CHECK(std::bit_cast<std::uint32_t>(x[j * 4 + i]) == std::bit_cast<std::uint32_t>(y[j * 4 + i]));
    AllegrexContext b = a, c = a;
    float src[16];
    for (auto &v : src) v = std::uniform_real_distribution<float>(-2.0f, 2.0f)(rng);
    b.write_vfpu_matrix(src, R, Side);
    c.write_vfpu_matrix_ct<R, Side>(src);
    CHECK(same(b, c));
}

template <std::uint32_t R, std::uint32_t Length>
void check_vector_write() {
    AllegrexContext a;
    randomize(a);
    a.vfpu_ctrl[2] = 0u;
    AllegrexContext b = a;
    const float v[4]{1.5f, -2.25f, 3.0f, -0.0f};
    a.write_vfpu_vector_with_destination_prefix(v, R, Length);
    b.write_vfpu_vector_with_destination_prefix_ct<R, Length>(v);
    CHECK(same(a, b));
    // with a destination prefix (saturate lane 0, mask lane 1): the generic path
    AllegrexContext c, e;
    randomize(c);
    c.vfpu_ctrl[2] = 0x201u;
    e = c;
    c.write_vfpu_vector_with_destination_prefix(v, R, Length);
    e.write_vfpu_vector_with_destination_prefix_ct<R, Length>(v);
    CHECK(same(c, e));
}

template <std::uint32_t D, std::uint32_t S, std::uint32_t T, std::uint32_t Side>
void check_matrix_ops() {
    for (int prefixed = 0; prefixed < 2; ++prefixed) {
        AllegrexContext a;
        randomize(a);
        if (prefixed) { a.vfpu_ctrl[0] = 0x2F01Bu; a.vfpu_ctrl[1] = 0x1A4E4u; a.vfpu_ctrl[2] = 0x305u; }
        AllegrexContext b = a;
        vmmul_generic(a, D, S, T, Side);
        b.execute_vfpu_vmmul_ct<D, S, T, Side>();
        CHECK(same(a, b));

        AllegrexContext c = b, e = b;
        if (prefixed) { c.vfpu_ctrl[0] = e.vfpu_ctrl[0] = 0x6F01Bu; c.vfpu_ctrl[2] = e.vfpu_ctrl[2] = 0x2C1u; }
        c.execute_vfpu_vmmov(D, S, Side);
        e.execute_vfpu_vmmov_ct<D, S, Side>();
        CHECK(same(c, e));

        AllegrexContext f = e, g = e;
        if (prefixed) { f.vfpu_ctrl[1] = g.vfpu_ctrl[1] = 0xE1E4u; f.vfpu_ctrl[2] = g.vfpu_ctrl[2] = 0x103u; }
        f.execute_vfpu_vmscl(D, S, T, Side);
        g.execute_vfpu_vmscl_ct<D, S, T, Side>();
        CHECK(same(f, g));

        for (int op : {3, 6, 7}) {
            AllegrexContext h = g, k = g;
            if (prefixed) { h.vfpu_ctrl[0] = k.vfpu_ctrl[0] = 0x3F0E4u; h.vfpu_ctrl[2] = k.vfpu_ctrl[2] = 0x500u; }
            h.execute_vfpu_matrix_init(D, Side, static_cast<std::uint32_t>(op));
            if (op == 3) k.execute_vfpu_matrix_init_ct<D, Side, 3u>();
            else if (op == 6) k.execute_vfpu_matrix_init_ct<D, Side, 6u>();
            else k.execute_vfpu_matrix_init_ct<D, Side, 7u>();
            CHECK(same(h, k));
        }
    }
}

template <std::size_t... R>
void all_registers(std::index_sequence<R...>) {
    (check_matrix_rw<static_cast<std::uint32_t>(R), 1u>(), ...);
    (check_matrix_rw<static_cast<std::uint32_t>(R), 2u>(), ...);
    (check_matrix_rw<static_cast<std::uint32_t>(R), 3u>(), ...);
    (check_matrix_rw<static_cast<std::uint32_t>(R), 4u>(), ...);
    (check_vector_write<static_cast<std::uint32_t>(R), 1u>(), ...);
    (check_vector_write<static_cast<std::uint32_t>(R), 2u>(), ...);
    (check_vector_write<static_cast<std::uint32_t>(R), 3u>(), ...);
    (check_vector_write<static_cast<std::uint32_t>(R), 4u>(), ...);
}

// Matrix operands as games use them (E000 / M100 / transposed, overlapping
// source and destination) plus a spread of other encodings.
template <std::uint32_t Side>
void matrix_ops_for_side() {
    check_matrix_ops<32u, 36u, 40u, Side>();  // E000 = E100 * E200 (vmmul.q in 0x08B57284)
    check_matrix_ops<0u, 4u, 8u, Side>();
    check_matrix_ops<0u, 0u, 4u, Side>();     // destination = source
    check_matrix_ops<4u, 8u, 4u, Side>();     // destination = target
    check_matrix_ops<36u, 32u, 32u, Side>();
    check_matrix_ops<96u, 64u, 100u, Side>(); // transposed + row offsets
    check_matrix_ops<64u, 96u, 2u, Side>();
    check_matrix_ops<28u, 61u, 127u, Side>();
    check_matrix_ops<1u, 66u, 35u, Side>();
    check_matrix_ops<97u, 33u, 7u, Side>();
}
} // namespace

int main() {
    all_registers(std::make_index_sequence<128>{});
    matrix_ops_for_side<1u>();
    matrix_ops_for_side<2u>();
    matrix_ops_for_side<3u>();
    matrix_ops_for_side<4u>();

    // lv.q / sv.q accessors: same words as four 32-bit accesses, also at the
    // end of RAM and through uncached / mirror addresses.
    psprecomp::GuestMemory memory;
    auto view = memory.aot_fast_view();
    const std::uint32_t addresses[] = {0x08800000u, 0x48800010u, 0x09FFFFF0u, 0x08000000u};
    for (const auto address : addresses) {
        const float v[4]{1.0f, -2.5f, 1e-30f, -0.0f};
        view.aot_storeq(address, v);
        for (std::uint32_t i = 0; i < 4u; ++i)
            CHECK(view.aot_load32(address + 4u * i) == std::bit_cast<std::uint32_t>(v[i]));
        float w[4]{};
        view.aot_loadq(address, w);
        CHECK(std::memcmp(v, w, sizeof v) == 0);
        float z[4]{};
        memory.aot_loadq(address, z);
        CHECK(std::memcmp(v, z, sizeof v) == 0);
    }

    std::cout << "test_vfpu_ct: " << (failures == 0 ? "all checks passed" : "FAILED") << "\n";
    return failures == 0 ? 0 : 1;
}
