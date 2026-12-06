#include "p3p3ds/hle/sysmem.hpp"
#include "p3p3ds/kernel_state.hpp"
#include "psprecomp/allegrex_context.hpp"
#include "psprecomp/runtime.hpp"

#include <algorithm>

namespace p3p3ds::hle {

SysMemManager::SysMemManager(std::uint32_t user_base, std::uint32_t user_end)
    : user_heap_base_(user_base), user_heap_end_(user_end) {}

std::vector<std::pair<std::uint32_t, std::uint32_t>> SysMemManager::free_ranges() const {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> ranges;
    std::uint32_t cursor = user_heap_base_;
    for (const auto &[start, end] : used_) {
        if (start > cursor) ranges.emplace_back(cursor, start);
        cursor = end;
    }
    if (user_heap_end_ > cursor) ranges.emplace_back(cursor, user_heap_end_);
    return ranges;
}

std::optional<std::uint32_t> SysMemManager::reserve(PspSysMemBlockType type, std::uint32_t size, std::uint32_t argument) {
    if (size == 0u) return std::nullopt;
    // 64-bit: guest sizes and addresses may be anything.
    constexpr std::uint64_t mask = kGranularity - 1u;
    const std::uint64_t bytes = (std::uint64_t{size} + mask) & ~mask;
    const auto take = [this](std::uint64_t start, std::uint64_t end) {
        used_.emplace(static_cast<std::uint32_t>(start), static_cast<std::uint32_t>(end));
        return static_cast<std::uint32_t>(start);
    };
    const auto ranges = free_ranges();
    if (type == PspSysMemBlockType::Addr) {
        // uOFW _allocSysMemory, case 2: an address inside a unit is refused
        // (pspautotests sysmem/partition "Near high"). [INFERRED] so is a
        // request for a whole free range: numSegs >= curSeg->size (PPSSPP
        // allows it).
        if ((argument & mask) != 0u) return std::nullopt;
        const std::uint64_t start = argument, end = start + bytes;
        for (const auto &[lo, hi] : ranges)
            if (start >= lo && end <= hi && end - start < hi - lo) return take(start, end);
        return std::nullopt;
    }
    const bool aligned = type == PspSysMemBlockType::LowAligned || type == PspSysMemBlockType::HighAligned;
    const std::uint64_t align = aligned ? std::max(argument, kGranularity) : kGranularity;
    if (type == PspSysMemBlockType::High || type == PspSysMemBlockType::HighAligned) {
        for (auto it = ranges.rbegin(); it != ranges.rend(); ++it) {
            const auto [lo, hi] = *it;
            if (bytes > hi - lo) continue;
            const std::uint64_t start = (hi - bytes) & ~(align - 1u);
            if (start >= lo) return take(start, start + bytes);
        }
        return std::nullopt;
    }
    for (const auto &[lo, hi] : ranges) {
        const std::uint64_t start = (lo + align - 1u) & ~(align - 1u);
        if (start + bytes <= hi) return take(start, start + bytes);
    }
    return std::nullopt;
}

bool SysMemManager::release(std::uint32_t address) { return used_.erase(address) != 0u; }

std::int32_t SysMemManager::alloc_partition_memory(std::uint32_t partition_id, const std::string &name,
                                                   std::uint32_t type, std::uint32_t size,
                                                   std::uint32_t addr_or_align) {
    // Codes: pspautotests sysmem/partition.expected.
    if (type > static_cast<std::uint32_t>(PspSysMemBlockType::HighAligned)) return SCE_KERNEL_ERROR_ILLEGAL_MEMBLOCKTYPE;
    const auto block_type = static_cast<PspSysMemBlockType>(type);
    if ((block_type == PspSysMemBlockType::LowAligned || block_type == PspSysMemBlockType::HighAligned) &&
        (addr_or_align == 0u || (addr_or_align & (addr_or_align - 1u)) != 0u)) {
        return SCE_KERNEL_ERROR_ILLEGAL_ALIGNMENT_SIZE;
    }
    if (partition_id < 1u || partition_id > 6u) return SCE_KERNEL_ERROR_ILLEGAL_ARGUMENT;
    // 2 and 6 are user memory. 5 (volatile memory) also exists on the PSP but
    // is not modelled.
    if (partition_id != 2u && partition_id != 6u) return SCE_KERNEL_ERROR_ILLEGAL_PARTITION;

    const auto address = reserve(block_type, size, addr_or_align);
    if (!address) return SCE_KERNEL_ERROR_MEMBLOCK_ALLOC_FAILED;

    const std::int32_t uid = next_uid_++;
    blocks_[uid] = PartitionBlock{uid, partition_id, name, block_type, size, *address};
    return uid;
}

std::int32_t SysMemManager::free_partition_memory(std::int32_t uid) {
    auto it = blocks_.find(uid);
    if (it == blocks_.end()) {
        return SCE_KERNEL_ERROR_UNKNOWN_UID;
    }
    release(it->second.address);
    blocks_.erase(it);
    return 0;
}

std::uint32_t SysMemManager::get_block_head_addr(std::int32_t uid) const {
    auto it = blocks_.find(uid);
    if (it == blocks_.end()) {
        return 0u;
    }
    return it->second.address;
}

const PartitionBlock *SysMemManager::find_block(std::int32_t uid) const {
    auto it = blocks_.find(uid);
    return it != blocks_.end() ? &it->second : nullptr;
}

std::uint32_t SysMemManager::total_free_memory() const {
    std::uint32_t total = 0u;
    for (const auto &[lo, hi] : free_ranges()) total += hi - lo;
    return total;
}

std::uint32_t SysMemManager::max_free_memory() const {
    std::uint32_t largest = 0u;
    for (const auto &[lo, hi] : free_ranges()) largest = std::max(largest, hi - lo);
    return largest;
}

void sceKernelSetCompiledSdkVersion600_602(KernelState &kernel, std::uint32_t version) noexcept {
    kernel.set_compiled_sdk_version(version);
}

void sceKernelSetCompilerVersion(KernelState &kernel, std::uint32_t version) noexcept {
    kernel.set_compiler_version(version);
}

void register_sysmem_user_for_user(psprecomp::Runtime &runtime, KernelState &kernel) {
    // SysMemUserForUser::0x35669D4C - sceKernelSetCompiledSdkVersion600_602
    runtime.register_hle("SysMemUserForUser", 0x35669D4Cu,
        [&kernel](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) {
            const std::uint32_t version = ctx.gpr[4]; // $a0
            sceKernelSetCompiledSdkVersion600_602(kernel, version);
            ctx.set_gpr(2, 0u); // $v0 = 0 (SCE_KERNEL_ERROR_OK)
        });

    // SysMemUserForUser::0xF77D77CB - sceKernelSetCompilerVersion
    runtime.register_hle("SysMemUserForUser", 0xF77D77CBu,
        [&kernel](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) {
            const std::uint32_t version = ctx.gpr[4]; // $a0
            sceKernelSetCompilerVersion(kernel, version);
            ctx.set_gpr(2, 0u); // $v0 = 0 (SCE_KERNEL_ERROR_OK)
        });

    // SysMemUserForUser::0x237DBD4F - sceKernelAllocPartitionMemory
    runtime.register_hle("SysMemUserForUser", 0x237DBD4Fu,
        [&kernel](psprecomp::Runtime &rt, psprecomp::AllegrexContext &ctx) {
            const std::uint32_t partition = ctx.gpr[4]; // $a0
            const std::uint32_t name_ptr = ctx.gpr[5];  // $a1
            const std::uint32_t type = ctx.gpr[6];      // $a2
            const std::uint32_t size = ctx.gpr[7];      // $a3
            const std::uint32_t addr_align = ctx.gpr[8]; // $t0 (5th argument in Allegrex ABI)
            if (name_ptr == 0u) { ctx.set_gpr(2, static_cast<std::uint32_t>(SCE_KERNEL_ERROR_ERROR)); return; }
            std::string name; // like UID names elsewhere, 31 characters are kept; longer ones are legal
            for (std::uint32_t i = 0; i < 31u && rt.memory().contains(name_ptr + i, 1u); ++i) {
                const auto c = static_cast<char>(rt.memory().load8(name_ptr + i));
                if (c == 0) break;
                name.push_back(c);
            }
            const std::int32_t uid = kernel.sysmem().alloc_partition_memory(partition, name, type, size, addr_align);
            ctx.set_gpr(2, static_cast<std::uint32_t>(uid)); // $v0
        });

    // SysMemUserForUser::0x9D9A5BA1 - sceKernelGetBlockHeadAddr
    runtime.register_hle("SysMemUserForUser", 0x9D9A5BA1u,
        [&kernel](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) {
            const auto uid = static_cast<std::int32_t>(ctx.gpr[4]); // $a0
            const std::uint32_t addr = kernel.sysmem().get_block_head_addr(uid);
            ctx.set_gpr(2, addr); // $v0
        });

    // SysMemUserForUser::0xB6D61D02 - sceKernelFreePartitionMemory
    runtime.register_hle("SysMemUserForUser", 0xB6D61D02u,
        [&kernel](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) {
            const auto uid = static_cast<std::int32_t>(ctx.gpr[4]); // $a0
            const std::int32_t res = kernel.sysmem().free_partition_memory(uid);
            ctx.set_gpr(2, static_cast<std::uint32_t>(res)); // $v0
        });

    // SysMemUserForUser::0x13A5ABEF - printf / sceKernelPrintf
    runtime.register_hle("SysMemUserForUser", 0x13A5ABEFu,
        [](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) {
            // DIRTY_FIRST_FRAME: minimal printf stub for PSP kernel debug output
            ctx.set_gpr(2, 0u); // $v0 = 0
        });

    // SysMemUserForUser::0xF919F628 - sceKernelTotalFreeMemSize
    runtime.register_hle("SysMemUserForUser", 0xF919F628u,
        [&kernel](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) {
            ctx.set_gpr(2, kernel.sysmem().total_free_memory());
        });

    // SysMemUserForUser::0xA291F107 - sceKernelMaxFreeMemSize
    runtime.register_hle("SysMemUserForUser", 0xA291F107u,
        [&kernel](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) {
            ctx.set_gpr(2, kernel.sysmem().max_free_memory());
        });
}

} // namespace p3p3ds::hle
