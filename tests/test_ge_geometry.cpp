// Shared GE front end (geometry.hpp): decode_texture must equal fetch_texel
// for every texel of every non-DXT format, linear and swizzled, with CLUT
// shift/mask/start; texture_hash must change with texture bytes and palette; decode_model_vertices
// must equal decode_model_vertex for every vertex type.
#include "p3p3ds/ge/async_renderer.hpp"
#include "p3p3ds/ge/geometry.hpp"
#include "p3p3ds/ge/model_batch.hpp"
#include "p3p3ds/ge/texture_cache.hpp"
#include "p3p3ds/ge/vertex_cache.hpp"
#include "psprecomp/guest_memory.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <thread>
#include <unordered_map>
#include <vector>

using namespace p3p3ds::ge;

namespace {
int failures = 0;
void check(bool ok, const char *what) {
    if (!ok) { std::printf("FAIL: %s\n", what); ++failures; }
}
constexpr std::uint32_t kTex = 0x08910000u;

std::uint32_t rng_state = 0x12345678u;
std::uint32_t rng() { rng_state = rng_state * 1664525u + 1013904223u; return rng_state >> 8; }

GeRegisters regs_for(std::uint32_t format, std::uint32_t clut_format, bool swizzled, std::uint32_t wlog, std::uint32_t hlog,
                     std::uint32_t stride, std::uint32_t clut_shift, std::uint32_t clut_mask, std::uint32_t clut_start) {
    GeRegisters g;
    g.reg[0xA0] = kTex & 0xFFFFF0u;
    g.reg[0xA8] = stride | (((kTex >> 24) & 0xFFu) << 16);
    g.reg[0xB8] = wlog | (hlog << 8);
    g.reg[0xC3] = format;
    g.reg[0xC2] = swizzled ? 1u : 0u;
    g.reg[0xC5] = clut_format | (clut_shift << 2) | (clut_mask << 8) | (clut_start << 16);
    g.clut_words = 256;
    for (auto &w : g.clut) w = rng() ^ (rng() << 16);
    return g;
}

void compare_case(psprecomp::GuestMemory &m, std::uint32_t format, std::uint32_t clut_format, bool swizzled,
                  std::uint32_t wlog, std::uint32_t hlog, std::uint32_t shift, std::uint32_t mask, std::uint32_t start) {
    const std::uint32_t width = 1u << wlog;
    const std::uint32_t stride = width < 16u ? 16u : width; // swizzled rows are whole 16-byte blocks
    const auto g = regs_for(format, clut_format, swizzled, wlog, hlog, stride, shift, mask, start);
    for (std::uint32_t i = 0; i < 0x20000u; i += 4) m.store32(kTex + i, rng() ^ (rng() << 16));
    const auto t = texture_info(g);
    std::vector<std::uint32_t> decoded;
    decode_texture(m, g, t, decoded);
    bool same = decoded.size() == static_cast<std::size_t>(t.width) * t.height;
    for (std::uint32_t y = 0; same && y < t.height; ++y)
        for (std::uint32_t x = 0; x < t.width; ++x) {
            const auto c = fetch_texel(m, g, t, static_cast<std::int32_t>(x), static_cast<std::int32_t>(y));
            const std::uint32_t expect = c[0] | (c[1] << 8) | (c[2] << 16) | (static_cast<std::uint32_t>(c[3]) << 24);
            if (decoded[static_cast<std::size_t>(y) * t.width + x] != expect) { same = false; break; }
        }
    char what[96];
    std::snprintf(what, sizeof what, "decode_texture fmt=%u clut=%u swz=%d %ux%u", format, clut_format, swizzled ? 1 : 0, width, 1u << hlog);
    check(same, what);
}

// convert_clut_to_pica must write exactly what decode_texture followed by the
// per-texel PICA tiling (row flip, Morton tiles, texel conversion) writes.
void pica_case(psprecomp::GuestMemory &m, std::uint32_t format, std::uint32_t clut_format, bool swizzled, std::uint32_t wlog,
               std::uint32_t hlog, std::uint32_t extra_stride, PicaTexel f, std::uint32_t shift, std::uint32_t mask, std::uint32_t start) {
    const std::uint32_t width = 1u << wlog;
    const std::uint32_t stride = (width < 32u ? 32u : width) + extra_stride; // whole 16-byte swizzle blocks for CLUT4 too
    const auto g = regs_for(format, clut_format, swizzled, wlog, hlog, stride, shift, mask, start);
    for (std::uint32_t i = 0; i < 0x40000u; i += 4) m.store32(kTex + i, rng() ^ (rng() << 16));
    const auto t = texture_info(g);
    const std::uint32_t w = t.width, h = t.height, n = w * h;
    std::vector<std::uint32_t> decoded;
    decode_texture(m, g, t, decoded);
    std::vector<std::uint32_t> ref32(n, 0xDEADBEEFu), got32(n, 0xDEADBEEFu);
    std::vector<std::uint16_t> ref16(n, 0xBEEFu), got16(n, 0xBEEFu);
    for (std::uint32_t y = 0; y < h; ++y)
        for (std::uint32_t x = 0; x < w; ++x) {
            const std::uint32_t c = decoded[static_cast<std::size_t>(y) * w + x];
            const std::uint32_t at = pica_tiled_index(x, h - 1u - y, w);
            if (f == PicaTexel::Rgba8) ref32[at] = pica_rgba8(c);
            else ref16[at] = pica_16(c, f);
        }
    const bool ok = convert_clut_to_pica(m, g, t, f, f == PicaTexel::Rgba8 ? static_cast<void *>(got32.data()) : got16.data());
    const bool same = f == PicaTexel::Rgba8 ? got32 == ref32 : got16 == ref16;
    char what[128];
    std::snprintf(what, sizeof what, "convert_clut_to_pica fmt=%u clut=%u swz=%d %ux%u stride=%u out=%u", format, clut_format,
                  swizzled ? 1 : 0, w, h, stride, static_cast<unsigned>(f));
    check(ok && same, what);
}
} // namespace

// #286: a texture the GPU may still read survives eviction. The frames are submitted GPU frames;
// with overlap the one before the open frame may still be drawn.
void texture_lifetime_checks() {
    struct Entry { unsigned bytes; std::uint64_t last_frame; };
    for (const bool overlap : {false, true}) {
        std::unordered_map<unsigned, Entry> cache;
        TextureCacheStats stats;
        for (std::uint64_t gpu_frame = 1; gpu_frame <= 8u; ++gpu_frame) { // a new texture per frame, room for one
            evict_textures(cache, stats, 1u, 1u, first_gpu_frame_in_use(gpu_frame, overlap), [&](const Entry &entry) {
                check(entry.last_frame + (overlap ? 2u : 1u) <= gpu_frame, "evicted a texture the GPU may still read");
            });
            cache.emplace(static_cast<unsigned>(gpu_frame), Entry{1u, gpu_frame});
            ++stats.active;
            check(cache.size() == (overlap && gpu_frame > 1u ? 2u : 1u), "textures kept for the frames in flight");
        }
    }
    check(first_gpu_frame_in_use(0u, true) == 0u, "no frame before the first");
}

void texture_cache_checks() {
    struct Entry {
        unsigned id, bytes;
        std::uint64_t last_frame;
    };
    std::unordered_map<unsigned, Entry> cache;
    for (unsigned trial = 0; trial < 512; ++trial) {
        cache.clear();
        TextureCacheStats stats;
        const unsigned count = trial < 2 ? 256u : trial % 65u;
        for (unsigned id = 0; id < count; ++id) {
            const unsigned bytes = trial == 0 ? 1u : 1u + rng() % 64u;
            cache.emplace(id, Entry{id, bytes, trial == 0 ? 1u : rng() % 8u});
            stats.active += bytes;
        }
        const unsigned budget = stats.active;
        const unsigned needed = trial == 0 ? 128u : trial == 1 ? 1u : rng() % (budget + 2u);
        const unsigned protected_from = trial % 2 ? 6u : 7u; // frame 7, with and without overlap

        // Stable sorting gives the former minimum search order. Use this map's
        // iteration order for equal frames (a copied map can reorder ties).
        std::vector<Entry> candidates;
        for (const auto &[id, entry] : cache)
            if (entry.last_frame < protected_from) candidates.push_back(entry);
        std::stable_sort(candidates.begin(), candidates.end(), [](const Entry &a, const Entry &b) {
            return a.last_frame < b.last_frame;
        });
        std::vector<unsigned> expected, actual;
        unsigned left = budget;
        for (const auto &entry : candidates) {
            if (left + needed <= budget) break;
            expected.push_back(entry.id);
            left -= entry.bytes;
        }
        evict_textures(cache, stats, budget, needed, protected_from, [&](const Entry &e) { actual.push_back(e.id); });
        check(actual == expected && stats.active == left && stats.evictions == expected.size() &&
              cache.size() + actual.size() == count, "texture eviction: order, protection and bytes");
        if (trial == 0) check(stats.visits <= 2 * count, "texture eviction: one group needs at most two passes");
        if (actual.size() == 1 && left + needed <= budget)
            check(stats.visits == count, "texture eviction: a single victim needs one pass");
        if (!needed) check(stats.visits == 0, "texture eviction: no scan when the upload fits");
    }

    TextureCacheStats stats;
    DeferredTextures<unsigned> slots[2];
    unsigned releases = 0;
    auto release = [&](unsigned *id) { check(*id == releases++, "texture retirement: release in slot order"); };
    for (unsigned i = 0; i < 4096; ++i) {
        auto &slot = slots[i % 2];
        slot.drain(stats, release);
        slot.drain(stats, release);
        slot.add(i, 256, stats);
        check(stats.deferred == (i ? 512u : 256u), "texture retirement: only two slots retained");
    }
    for (auto &slot : slots) slot.drain(stats, release);
    check(releases == 4096 && !stats.deferred && stats.peak_deferred == 512, "texture retirement: no outstanding payload");
}

// VertexCache: reuse only for identical guest bytes, volatile sources left
// uncached, budget with eviction of sources not used recently, and the cached
// conversion of real decoded vertices equal to a fresh one after a CPU write.
void vertex_cache_checks(psprecomp::GuestMemory &m) {
    constexpr std::uint32_t kSrc = 0x08930000u;
    constexpr std::size_t kRaw = 18u * 6u, kOut = 36u * 6u;
    for (std::uint32_t i = 0; i < 0x1000u; ++i) m.store8(kSrc + i, static_cast<std::uint8_t>(rng()));
    int converts = 0;
    auto convert_from = [&](std::uint32_t address) {
        return [&m, &converts, address](std::uint8_t *out) {
            ++converts;
            for (std::size_t i = 0; i < kOut; ++i) out[i] = static_cast<std::uint8_t>(m.load8(address + static_cast<std::uint32_t>(i % kRaw)) ^ 0xA5u);
        };
    };
    auto expected = [&](std::uint32_t address, const std::uint8_t *got) {
        for (std::size_t i = 0; i < kOut; ++i)
            if (got[i] != static_cast<std::uint8_t>(m.load8(address + static_cast<std::uint32_t>(i % kRaw)) ^ 0xA5u)) return false;
        return true;
    };
    VertexCache cache(1u << 20);
    const VertexCacheKey key{kSrc, 0x15Au, 0, 6, 0};
    const std::uint8_t *raw = m.raw_pointer(kSrc, kRaw);
    check(raw != nullptr, "raw_pointer of guest RAM");
    const std::uint8_t *a = cache.get(key, raw, kRaw, kOut, 1, convert_from(kSrc));
    check(a != nullptr && converts == 1 && expected(kSrc, a), "vertex cache: first use converts");
    const std::uint8_t *b = cache.get(key, raw, kRaw, kOut, 2, convert_from(kSrc));
    check(b != nullptr && converts == 1 && expected(kSrc, b) && cache.stats().hits == 1u, "vertex cache: unchanged bytes hit");
    m.store8(kSrc + 7u, static_cast<std::uint8_t>(m.load8(kSrc + 7u) ^ 0x01u));
    const std::uint8_t *c = cache.get(key, raw, kRaw, kOut, 3, convert_from(kSrc));
    check(c != nullptr && converts == 2 && expected(kSrc, c), "vertex cache: a changed byte converts again");
    VertexCacheKey other = key;
    other.material = 0x336699u;
    check(cache.get(other, raw, kRaw, kOut, 3, convert_from(kSrc)) != nullptr && converts == 3, "vertex cache: material is part of the key");

    // Changes on kVolatileAfter uses in a row: uncached for kVolatileFrames.
    std::uint64_t frame = 4;
    check(cache.get(key, raw, kRaw, kOut, frame++, convert_from(kSrc)) != nullptr, "vertex cache: hit resets the change count");
    const std::uint8_t *v = nullptr;
    for (std::uint32_t i = 0; i < VertexCache::kVolatileAfter; ++i) {
        m.store8(kSrc + 3u, static_cast<std::uint8_t>(m.load8(kSrc + 3u) + 1u));
        v = cache.get(key, raw, kRaw, kOut, frame++, convert_from(kSrc));
    }
    check(v == nullptr && cache.stats().volatile_skips == 1u, "vertex cache: a source changing every use becomes volatile");
    check(cache.get(key, raw, kRaw, kOut, frame, convert_from(kSrc)) == nullptr, "vertex cache: volatile source stays uncached");
    const int before = converts;
    const std::uint8_t *back = cache.get(key, raw, kRaw, kOut, frame + VertexCache::kVolatileFrames, convert_from(kSrc));
    check(back != nullptr && converts == before + 1 && expected(kSrc, back), "vertex cache: cached again after the volatile window");

    // Budget: room for two sources; a third in the same frame is refused, and
    // admitted once the others were not used for two frames.
    VertexCache small(2u * (kRaw + kOut + VertexCache::kEntryOverhead));
    const VertexCacheKey k1{kSrc, 1, 0, 6, 0}, k2{kSrc, 2, 0, 6, 0}, k3{kSrc, 3, 0, 6, 0};
    check(small.get(k1, raw, kRaw, kOut, 10, convert_from(kSrc)) != nullptr, "vertex cache budget: first source");
    check(small.get(k2, raw, kRaw, kOut, 10, convert_from(kSrc)) != nullptr, "vertex cache budget: second source");
    check(small.get(k3, raw, kRaw, kOut, 10, convert_from(kSrc)) == nullptr && small.stats().full == 1u, "vertex cache budget: full");
    check(small.get(k3, raw, kRaw, kOut, 12, convert_from(kSrc)) != nullptr && small.stats().entries == 1u,
          "vertex cache budget: stale sources evicted");

    // Real conversion: decoded model vertices through the cache equal a fresh
    // decode, also after the game rewrites one vertex.
    GeRegisters r;
    r.reg[0x55] = 0x336699u; r.reg[0x58] = 0x80u;
    const auto layout = vertex_layout(0x00015Au); // battle models: s16 position/normal, u16 UV, 4444 colour
    constexpr std::uint32_t kN = 9;
    constexpr std::size_t kPacked = 16u * sizeof(float) + 4u; // like the 3DS shader vertex
    const std::size_t raw_size = layout.size * kN, out_size = kN * kPacked;
    VertexCache models(1u << 20);
    auto decode_into = [&](std::uint8_t *out) {
        std::vector<ModelVertex> tmp(kN);
        decode_model_vertices(m, r, layout, kSrc, 0, kN, tmp.data());
        for (const auto &mv : tmp) {
            std::memcpy(out, mv.pos, sizeof mv.pos);
            std::memcpy(out + 12, mv.normal, sizeof mv.normal);
            std::memcpy(out + 24, mv.uv, sizeof mv.uv);
            std::memcpy(out + 32, mv.weights, sizeof mv.weights);
            std::memcpy(out + 64, mv.color.data(), 4);
            out += kPacked;
        }
    };
    bool equal = true;
    for (int round = 0; round < 3; ++round) {
        if (round == 2) m.store16(kSrc + layout.pos_offset, static_cast<std::uint16_t>(m.load16(kSrc + layout.pos_offset) + 0x100u));
        const std::uint8_t *got = models.get({kSrc, 0x15Au, 0, kN, 0}, m.raw_pointer(kSrc, raw_size), raw_size, out_size,
                                             static_cast<std::uint64_t>(20 + round), decode_into);
        std::vector<std::uint8_t> fresh(out_size);
        decode_into(fresh.data());
        equal &= got != nullptr && std::memcmp(got, fresh.data(), out_size) == 0;
    }
    check(equal && models.stats().hits == 1u && models.stats().misses == 2u, "vertex cache: cached decode equals fresh decode");
}

// ModelRun + append_triangles: draws merged into runs (one reserved block per
// run, filled when the run ends) give the same triangles, corner by corner in
// guest memory, as converting every draw on its own.
void model_run_checks() {
    constexpr std::uint32_t kSize = 18u, kBase = 0x08940000u, kCapacity = 64u;
    struct Draw { Prim prim; std::uint32_t count, address; };
    std::vector<Draw> draws;
    std::uint32_t address = kBase;
    for (int i = 0; i < 400; ++i) {
        if (rng() % 7u == 0u) address = kBase + (rng() % 2000u) * kSize; // a VADDR command: the run breaks
        const Prim prims[3] = {Prim::Triangles, Prim::TriangleStrip, Prim::TriangleFan};
        const Draw d{prims[rng() % 3u], 3u + rng() % 9u, address};
        draws.push_back(d);
        address += d.count * kSize; // non-indexed draws advance the vertex address
    }
    std::vector<std::uint32_t> reference;
    for (const auto &d : draws)
        append_triangles(d.prim, d.count, [&](std::uint32_t i) { return d.address + i * kSize; },
                         [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) { reference.insert(reference.end(), {a, b, c}); });

    std::vector<std::uint32_t> list; // list slot -> guest address of the vertex converted there
    std::vector<std::uint32_t> indices;
    ModelRun run;
    int runs = 0;
    auto close = [&] {
        if (!run.active) return;
        for (std::uint32_t k = 0; k < run.count; ++k) list[run.first + k] = run.address + k * kSize;
        list.resize(run.first + run.count); // unused reserved tail returned
        run.active = false;
    };
    for (const auto &d : draws) {
        if (!run.continues(d.address, 0x15Au, 0u, d.count)) {
            close();
            run = ModelRun{true, d.address, kSize, 0x15Au, 0u, 0u, std::max(kCapacity, d.count), static_cast<std::uint32_t>(list.size())};
            list.resize(list.size() + run.capacity, 0u);
            ++runs;
        }
        const std::uint32_t base = run.append(d.count);
        append_triangles(d.prim, d.count, [&](std::uint32_t i) { return base + i; },
                         [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) { indices.insert(indices.end(), {a, b, c}); });
    }
    close();
    std::vector<std::uint32_t> resolved;
    for (const auto i : indices) resolved.push_back(i < list.size() ? list[i] : 0u);
    check(!reference.empty() && resolved == reference, "model runs: same triangles as per-draw conversion");
    check(runs > 0 && runs < static_cast<int>(draws.size()) / 2, "model runs: contiguous draws are merged");
    ModelRun other{true, kBase, kSize, 0x15Au, 0u, 4u, 8u, 0u};
    check(other.continues(kBase + 4u * kSize, 0x15Au, 0u, 4u), "model run continues at its end address");
    check(!other.continues(kBase + 4u * kSize, 0x15Au, 0u, 5u), "model run: no room beyond its capacity");
    check(!other.continues(kBase + 4u * kSize, 0x14342u, 0u, 4u), "model run: another vertex type breaks it");
    check(!other.continues(kBase + 4u * kSize, 0x15Au, 0x336699u, 4u), "model run: another material breaks it");
    check(!other.continues(kBase + 5u * kSize, 0x15Au, 0u, 2u), "model run: a gap breaks it");
}

// AsyncRenderer: a renderer driven through the queue on a worker thread sees
// exactly the calls, registers, matrices and CLUT it would see when called
// directly, also across many wraps of the smallest queue; posted calls run in
// order; drain() waits until everything was replayed.
void async_renderer_checks(psprecomp::GuestMemory &m) {
    struct Recorder final : GeRenderer {
        std::vector<std::uint64_t> log;
        DrawStats s;
        void note(const GeRegisters &r, std::uint64_t what) {
            std::uint64_t h = 0xCBF29CE484222325ull ^ what;
            auto mix = [&h](const void *p, std::size_t n) {
                const auto *b = static_cast<const std::uint8_t *>(p);
                for (std::size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 0x100000001B3ull;
            };
            mix(r.reg.data(), sizeof r.reg);
            mix(r.bone.data(), sizeof r.bone);
            mix(r.world.data(), sizeof r.world);
            mix(r.view.data(), sizeof r.view);
            mix(r.proj.data(), sizeof r.proj);
            mix(r.tgen.data(), sizeof r.tgen);
            mix(r.clut.data(), sizeof r.clut);
            mix(&r.clut_words, sizeof r.clut_words);
            mix(&r.state_version, sizeof r.state_version);
            log.push_back(h);
        }
        void draw(psprecomp::GuestMemory &, const GeRegisters &r, Prim p, std::uint32_t c, std::uint32_t v, std::uint32_t i) override {
            note(r, (static_cast<std::uint64_t>(p) << 56) ^ (static_cast<std::uint64_t>(c) << 32) ^ v ^ (static_cast<std::uint64_t>(i) << 8));
        }
        void transfer(psprecomp::GuestMemory &, const GeRegisters &r) override { note(r, 0x7777u); }
        void sync() override { log.push_back(0x5555u); }
        const DrawStats &stats() const override { return s; }
    };
    // track: mark every change as GeManager does, so the queue sends deltas.
    auto run = [&m](GeRenderer &target, Recorder *post_into, bool via_post, bool track = false) {
        std::uint32_t state = 0x9E3779B9u;
        auto next = [&state] { state = state * 1664525u + 1013904223u; return state >> 8; };
        GeRegisters r;
        // The queue's contract: a renderer sees the registers as of the first
        // draw or transfer after a state change (new state_version); writes that
        // leave state_version (VADDR, BASE, ...) reach it with the next change.
        GeRegisters shown;
        bool any_shown = false;
        auto seen = [&]() -> const GeRegisters & {
            if (via_post) return r;
            if (!any_shown || shown.state_version != r.state_version) shown = r;
            any_shown = true;
            return shown;
        };
        for (int i = 0; i < 6000; ++i) {
            const auto what = next() % 16u;
            if (what < 5u) { // a state change: registers, matrices, sometimes the CLUT (as GeManager does)
                const auto index = next() % 256u;
                r.reg[index] = next();
                if (track) r.mark_reg(index);
                r.world[next() % 12u] = static_cast<float>(next());
                if (track) r.matrix_dirty |= GeRegisters::kWorldDirty;
                const auto bone = next() % 96u;
                r.bone[bone] = static_cast<float>(next());
                if (track) r.matrix_dirty |= 1u << (bone / 12u);
                if (next() % 4u == 0u) {
                    const auto m = next() % 3u;
                    auto &target_m = m == 0u ? r.view : m == 1u ? r.tgen : r.world;
                    target_m[next() % 12u] = static_cast<float>(next());
                    if (track) r.matrix_dirty |= m == 0u ? GeRegisters::kViewDirty : m == 1u ? GeRegisters::kTgenDirty : GeRegisters::kWorldDirty;
                    r.proj[next() % 16u] = static_cast<float>(next());
                    if (track) r.matrix_dirty |= GeRegisters::kProjDirty;
                }
                if (what == 0u) {
                    for (auto &w : r.clut) w = next();
                    r.clut_words = next() % 256u;
                    r.clut_hash = (static_cast<std::uint64_t>(next()) << 32) | next();
                }
                ++r.state_version;
            } else if (what == 5u) {
                // VADDR/IADDR/BASE-like write: no new state_version, so the
                // worker gets it with the next state change (as a full copy would).
                const auto index = next() % 256u;
                r.reg[index] = next();
                if (track) r.mark_reg(index);
            } else if (what < 13u) {
                target.draw(m, seen(), static_cast<Prim>(next() % 7u), next() % 64u, 0x08800000u + next(), 0x08900000u + next());
            } else if (what == 13u) {
                target.transfer(m, seen());
            } else if (what == 14u) {
                target.sync();
            } else if (via_post) {
                static_cast<AsyncRenderer &>(target).post([post_into, i](GeRenderer &) { post_into->log.push_back(0xC000u + static_cast<std::uint64_t>(i)); });
            } else {
                post_into->log.push_back(0xC000u + static_cast<std::uint64_t>(i));
            }
        }
    };
    Recorder direct;
    run(direct, &direct, false);

    std::thread worker;
    WorkerHooks hooks;
    hooks.start = [&worker](void (*entry)(void *), void *arg) { worker = std::thread(entry, arg); return true; };
    hooks.join = [&worker] { if (worker.joinable()) worker.join(); };
    hooks.pause = [] { std::this_thread::yield(); };
    auto inner = std::make_unique<Recorder>();
    Recorder *queued = inner.get();
    {
        AsyncRenderer async(std::move(inner), 0, std::move(hooks)); // 0: the smallest queue, many wraps
        check(async.threaded(), "async renderer: worker started");
        run(async, queued, true);
        async.drain();
        check(queued->log == direct.log, "async renderer: replayed calls, registers and CLUT equal direct calls");
        check(async.async_stats().states < async.async_stats().draws, "async renderer: state sent only when it changed");
        check(async.async_stats().delta_states == 0u, "async renderer: untracked writer gets full states");
    }
    std::uint64_t full_bytes = 0;
    {
        WorkerHooks h2;
        std::thread w2;
        h2.start = [&w2](void (*entry)(void *), void *arg) { w2 = std::thread(entry, arg); return true; };
        h2.join = [&w2] { if (w2.joinable()) w2.join(); };
        h2.pause = [] { std::this_thread::yield(); };
        auto rec = std::make_unique<Recorder>();
        Recorder *seen = rec.get();
        AsyncRenderer async(std::move(rec), 0, std::move(h2));
        run(async, seen, true, false);
        async.drain();
        full_bytes = async.async_stats().posted_bytes;
    }
    {
        WorkerHooks h3;
        std::thread w3;
        h3.start = [&w3](void (*entry)(void *), void *arg) { w3 = std::thread(entry, arg); return true; };
        h3.join = [&w3] { if (w3.joinable()) w3.join(); };
        h3.pause = [] { std::this_thread::yield(); };
        auto rec = std::make_unique<Recorder>();
        Recorder *seen = rec.get();
        AsyncRenderer async(std::move(rec), 0, std::move(h3));
        run(async, seen, true, true);
        async.drain();
        const auto &s = async.async_stats();
        check(seen->log == direct.log, "async renderer deltas: replayed registers, matrices and CLUT equal direct calls");
        check(s.delta_states > 0u && s.delta_states < s.states, "async renderer deltas: first state full, then deltas");
        check(s.posted_bytes * 2u < full_bytes, "async renderer deltas: under half the queue bytes of full states");
        std::printf("async renderer: %llu states (%llu deltas), %llu KiB posted with deltas vs %llu KiB full\n",
                    static_cast<unsigned long long>(s.states), static_cast<unsigned long long>(s.delta_states),
                    static_cast<unsigned long long>(s.posted_bytes / 1024u), static_cast<unsigned long long>(full_bytes / 1024u));
    }
    AsyncRenderer fallback(std::make_unique<Recorder>(), 0, WorkerHooks{});
    check(!fallback.threaded(), "async renderer: no start hook -> direct calls");
}

int main() {
    psprecomp::GuestMemory m;
    for (std::uint32_t format = 0; format < 8; ++format)
        for (std::uint32_t clut_format = 0; clut_format < 4; ++clut_format) {
            if (format < 4 && clut_format != 0) continue;
            for (int swz = 0; swz < 2; ++swz) {
                compare_case(m, format, clut_format, swz != 0, 6, 5, 0, 0xFF, 0);
                compare_case(m, format, clut_format, swz != 0, 3, 3, 0, 0xFF, 0);
            }
        }
    compare_case(m, 5, 2, false, 5, 5, 4, 0x0F, 3); // CLUT8 with shift/mask/start
    compare_case(m, 4, 3, true, 7, 4, 0, 0x0F, 1);  // CLUT4 32-bit palette, start block

    // Direct CLUT -> PICA conversion: every palette format and output texel
    // format, swizzled and linear, square/wide/tall, padded stride, CLUT index
    // shift/mask/start, up to the 512x256 textures seen at the dorm loads.
    const PicaTexel outs[] = {PicaTexel::Rgba8, PicaTexel::Rgb565, PicaTexel::Rgba5551, PicaTexel::Rgba4};
    for (std::uint32_t format = 4; format <= 5; ++format)
        for (std::uint32_t clut_format = 0; clut_format < 4; ++clut_format)
            for (int swz = 0; swz < 2; ++swz)
                for (const auto f : outs) {
                    pica_case(m, format, clut_format, swz != 0, 3, 3, 0, f, 0, 0xFF, 0);
                    pica_case(m, format, clut_format, swz != 0, 6, 4, 0, f, 0, 0xFF, 0);
                    pica_case(m, format, clut_format, swz != 0, 4, 7, 32, f, 0, 0xFF, 0);
                }
    pica_case(m, 5, 3, true, 9, 8, 0, PicaTexel::Rgba8, 0, 0xFF, 0);  // 512x256 CLUT8, 32-bit palette (dorm)
    pica_case(m, 4, 3, true, 9, 8, 0, PicaTexel::Rgba8, 0, 0xFF, 0);  // 512x256 CLUT4
    pica_case(m, 4, 3, true, 8, 9, 0, PicaTexel::Rgba8, 0, 0xFF, 0);  // 256x512 CLUT4
    pica_case(m, 5, 2, false, 5, 5, 0, PicaTexel::Rgba4, 4, 0x0F, 3); // CLUT8 with shift/mask/start
    pica_case(m, 4, 3, true, 7, 4, 0, PicaTexel::Rgba8, 0, 0x0F, 1);  // CLUT4, start block
    {
        // Not a CLUT4/CLUT8 texture, or smaller than a tile: refused, nothing written.
        std::vector<std::uint32_t> out(64 * 64, 0x5A5A5A5Au);
        const auto direct16 = regs_for(1, 0, true, 6, 6, 64, 0, 0xFF, 0);
        const auto tiny = regs_for(5, 3, true, 2, 3, 32, 0, 0xFF, 0);
        const bool refused = !convert_clut_to_pica(m, direct16, texture_info(direct16), PicaTexel::Rgba8, out.data()) &&
                             !convert_clut_to_pica(m, tiny, texture_info(tiny), PicaTexel::Rgba8, out.data());
        check(refused && std::all_of(out.begin(), out.end(), [](std::uint32_t v) { return v == 0x5A5A5A5Au; }),
              "convert_clut_to_pica refuses other formats and textures below 8 texels");
    }

    // texture_hash reacts to texture bytes and to the palette.
    auto g = regs_for(5, 1, false, 5, 5, 32, 0, 0xFF, 0);
    const auto t = texture_info(g);
    const auto h0 = texture_hash(m, g, t);
    check(h0 == texture_hash(m, g, t), "texture_hash is stable");
    m.store8(kTex + 17u, static_cast<std::uint8_t>(m.load8(kTex + 17u) ^ 0x5Au));
    const auto h1 = texture_hash(m, g, t);
    check(h1 != h0, "texture_hash changes with texture bytes");
    g.clut[3] ^= 0x00010000u;
    check(texture_hash(m, g, t) != h1, "texture_hash changes with the palette");

    // decode_model_vertices equals decode_model_vertex for every vertex type
    // (weights, UV, colour, normal, position formats; transform mode).
    {
        constexpr std::uint32_t kVerts = 0x08920000u;
        for (std::uint32_t i = 0; i < 0x4000u; i += 4) m.store32(kVerts + i, rng() ^ (rng() << 16));
        GeRegisters r;
        r.reg[0x55] = 0x336699u; r.reg[0x58] = 0x80u;
        bool same = true;
        int layouts = 0;
        for (std::uint32_t wf = 0; wf < 4; ++wf)
            for (std::uint32_t wc = 0; wc < 8; wc += 3)
                for (std::uint32_t uv = 0; uv < 4; ++uv)
                    for (std::uint32_t col : {0u, 4u, 5u, 6u, 7u})
                        for (std::uint32_t nf = 0; nf < 4; ++nf)
                            for (std::uint32_t pf = 1; pf < 4; ++pf) {
                                const std::uint32_t vtype = uv | (col << 2) | (nf << 5) | (pf << 7) | (wf << 9) | (wc << 14);
                                const auto l = vertex_layout(vtype);
                                std::vector<ModelVertex> fast(17);
                                if (!decode_model_vertices(m, r, l, kVerts, 3, 17, fast.data())) { same = false; continue; }
                                ++layouts;
                                for (std::uint32_t k = 0; k < 17u; ++k) {
                                    ModelVertex slow;
                                    decode_model_vertex(m, r, l, kVerts, 3 + k, slow);
                                    const auto &f = fast[k];
                                    // bitwise: random float components may be NaN
                                    same &= f.color == slow.color && f.has_color == slow.has_color &&
                                            std::memcmp(f.pos, slow.pos, sizeof f.pos) == 0 &&
                                            std::memcmp(f.normal, slow.normal, sizeof f.normal) == 0 &&
                                            std::memcmp(f.uv, slow.uv, sizeof f.uv) == 0 &&
                                            std::memcmp(f.weights, slow.weights, sizeof f.weights) == 0;
                                }
                            }
        check(same && layouts > 0, "decode_model_vertices equals decode_model_vertex");

        // decode_packed_vertices writes the same values in the packed layout.
        bool packed_same = true;
        for (std::uint32_t wf = 0; wf < 4; ++wf)
            for (std::uint32_t wc = 0; wc < 8; ++wc)
                for (std::uint32_t uv = 0; uv < 4; ++uv)
                    for (std::uint32_t col : {0u, 4u, 5u, 6u, 7u})
                        for (std::uint32_t nf = 0; nf < 4; ++nf)
                            for (std::uint32_t pf = 1; pf < 4; ++pf) {
                                const std::uint32_t vtype = uv | (col << 2) | (nf << 5) | (pf << 7) | (wf << 9) | (wc << 14);
                                const auto l = vertex_layout(vtype);
                                const std::uint32_t stride = l.weights != 0u ? kPackedVertexBytes : kPackedWeightOffset;
                                std::vector<std::uint8_t> out(17u * stride, 0xCDu);
                                if (!decode_packed_vertices(m, r, l, kVerts, 3, 17, out.data(), stride)) { packed_same = false; continue; }
                                for (std::uint32_t k = 0; k < 17u; ++k) {
                                    ModelVertex slow;
                                    decode_model_vertex(m, r, l, kVerts, 3 + k, slow);
                                    const std::uint8_t *p = out.data() + k * stride;
                                    packed_same &= std::memcmp(p, slow.pos, 12) == 0 && std::memcmp(p + 12, slow.normal, 12) == 0 &&
                                                   std::memcmp(p + 24, slow.uv, 8) == 0 &&
                                                   std::memcmp(p + kPackedColorOffset, slow.color.data(), 4) == 0;
                                    if (stride == kPackedVertexBytes)
                                        packed_same &= std::memcmp(p + kPackedWeightOffset, slow.weights, 32) == 0;
                                }
                            }
        check(packed_same, "decode_packed_vertices equals decode_model_vertex");
    }

    // Compare the through-mode fast path against the original per-vertex decoder.
    {
        constexpr std::uint32_t vertices = 0x08920000u;
        constexpr std::uint32_t indices = 0x08925000u;
        constexpr std::uint32_t count = 7u;
        for (std::uint32_t i = 0; i < count; ++i) m.store16(indices + 2u * i, static_cast<std::uint16_t>(count - i));
        GeRegisters r;
        r.reg[0x55] = 0x336699u;
        r.reg[0x58] = 0x80u;
        auto same_float = [](float a, float b) { return std::memcmp(&a, &b, sizeof a) == 0; };
        auto matches_reference = [&](std::uint32_t address) {
            const auto layout = vertex_layout(r.reg[0x12]);
            std::vector<ScreenVertex> actual;
            decode_screen_vertices(m, r, count, address, indices, actual);
            for (std::uint32_t i = 0; i < count; ++i) {
                ModelVertex model;
                const bool valid = decode_model_vertex(m, r, layout, address,
                                                       vertex_index(m, layout, indices, i), model);
                ScreenVertex expected;
                expected.clipped = !valid;
                if (valid) {
                    expected.x = model.pos[0]; expected.y = model.pos[1]; expected.z = model.pos[2];
                    expected.u = model.uv[0]; expected.v = model.uv[1]; expected.color = model.color;
                }
                const auto &v = actual[i];
                if (v.clipped != expected.clipped || v.color != expected.color ||
                    !same_float(v.x, expected.x) || !same_float(v.y, expected.y) ||
                    !same_float(v.z, expected.z) || !same_float(v.w, expected.w) ||
                    !same_float(v.u, expected.u) || !same_float(v.v, expected.v)) return false;
            }
            return true;
        };
        bool same = true;
        for (std::uint32_t pos = 0; pos < 4; ++pos)
            for (std::uint32_t uv = 0; uv < 4; ++uv)
                for (std::uint32_t color : {0u, 4u, 5u, 6u, 7u})
                    for (std::uint32_t index = 0; index < 3; ++index) {
                        r.reg[0x12] = (1u << 23) | (index << 11) | (2u << 9) | (pos << 7) |
                                      (1u << 5) | (color << 2) | uv;
                        same &= matches_reference(vertices);
                    }
        check(same, "through vertices match model decode across layouts and index formats");
        r.reg[0x12] = (1u << 23) | (2u << 7);
        check(matches_reference(0u), "through vertices retain defaults for invalid addresses");
        check(matches_reference(0x041FFFFCu), "through vertices match across an EDRAM mirror");
    }

    texture_cache_checks();
    texture_lifetime_checks();
    vertex_cache_checks(m);
    model_run_checks();
    async_renderer_checks(m);

    if (failures == 0) std::printf("test_ge_geometry: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
