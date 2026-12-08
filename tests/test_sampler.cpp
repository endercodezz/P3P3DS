// The --sample profiler must never allocate while the sampled thread is
// suspended: that thread may hold the heap lock, and both would wait forever.
// A regression shows up as the CTest timeout.
#include "../platform/pc/sampler.hpp"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

int main() {
#ifndef _WIN32
    std::puts("SKIP: the sampler is Windows only");
    return 77;
#else
    const auto path = std::filesystem::temp_directory_path() / "p3p3ds_test_sampler.txt";
    std::filesystem::remove(path);
    std::uint64_t allocations = 0;
    {
        p3p3ds::pc::Sampler sampler(path.string());
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        std::vector<std::unique_ptr<char[]>> blocks(256);
        while (std::chrono::steady_clock::now() < end)
            for (int i = 0; i < 1000; ++i, ++allocations)
                blocks[allocations % blocks.size()] = std::make_unique<char[]>(16 + allocations * 37 % 6000);
    }
    std::uint64_t modules = 0, samples = 0;
    std::ifstream in(path);
    for (std::string line; std::getline(in, line);) {
        if (line.starts_with("module ")) ++modules;
        else samples += std::stoull(line.substr(line.find(' ') + 1));
    }
    in.close();
    std::filesystem::remove(path);
    std::printf("allocations=%llu modules=%llu samples=%llu\n", static_cast<unsigned long long>(allocations),
                static_cast<unsigned long long>(modules), static_cast<unsigned long long>(samples));
    if (modules == 0 || samples == 0) {
        std::puts("FAIL: nothing sampled");
        return 1;
    }
    std::puts("PASS");
    return 0;
#endif
}
