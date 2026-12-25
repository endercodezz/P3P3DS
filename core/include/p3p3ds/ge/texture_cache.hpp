#pragma once

#include <cstdint>
#include <vector>

namespace p3p3ds::ge {

// A replaced texture leaves the lookup table before the GPU finishes with it.
// Keep its payload charged until the owning frame/slot actually releases it.
struct TextureCacheStats {
    std::uint32_t active{}, deferred{}, peak_deferred{};
    std::uint64_t visits{}, evictions{};
};

// First GPU frame whose textures the GPU may still read while `current` is being
// built; with overlap (two frames in flight) that includes the one before it.
// Both must count submitted GPU frames, not displayed ones: a present that
// submits nothing does not bring the GPU any further.
constexpr std::uint64_t first_gpu_frame_in_use(std::uint64_t current, bool overlap) {
    return current - (overlap && current != 0u ? 1u : 0u);
}

template<class Texture>
class DeferredTextures {
public:
    void add(Texture texture, std::uint32_t bytes, TextureCacheStats &stats) {
        items_.push_back(texture);
        bytes_ += bytes;
        stats.deferred += bytes;
        if (stats.deferred > stats.peak_deferred) stats.peak_deferred = stats.deferred;
    }

    template<class Release>
    void drain(TextureCacheStats &stats, Release release) {
        for (auto &texture : items_) release(&texture);
        items_.clear();
        stats.deferred -= bytes_;
        bytes_ = 0;
    }

private:
    std::vector<Texture> items_;
    std::uint32_t bytes_{};
};

// Evict in exactly the old order (oldest frame, then map iteration order).
// A frame often contributes many victims. Find the oldest group once, then
// erase only as many of its members as needed. Erase preserves survivor order.
template<class Map, class Release>
void evict_textures(Map &cache, TextureCacheStats &stats, std::uint32_t budget,
                    std::uint32_t needed, std::uint64_t first_protected, Release release) {
    if (stats.active + needed <= budget) return;
    auto remove = [&](auto it) {
        stats.active -= it->second.bytes;
        ++stats.evictions;
        release(it->second);
        return cache.erase(it);
    };

    // Keep the one-victim path a single minimum search.
    auto oldest = cache.end();
    auto minimum = first_protected;
    stats.visits += cache.size();
    for (auto it = cache.begin(); it != cache.end(); ++it)
        if (it->second.last_frame < minimum) {
            minimum = it->second.last_frame;
            oldest = it;
        }
    while (oldest != cache.end()) {
        const auto frame = minimum;
        remove(oldest);
        if (stats.active + needed <= budget) return;

        // The previous pass proved all other entries of this frame are
        // next in line. Retire them while finding the next oldest frame.
        oldest = cache.end();
        minimum = first_protected;
        std::uint32_t visits = 0;
        for (auto it = cache.begin(); it != cache.end();) {
            ++visits;
            if (it->second.last_frame == frame) {
                it = remove(it);
                if (stats.active + needed <= budget) break;
            } else {
                if (it->second.last_frame < minimum) {
                    minimum = it->second.last_frame;
                    oldest = it;
                }
                ++it;
            }
        }
        stats.visits += visits;
        if (stats.active + needed <= budget) return;
    }
}

} // namespace p3p3ds::ge
