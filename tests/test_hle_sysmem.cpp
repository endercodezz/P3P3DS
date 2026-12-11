#include "p3p3ds/kernel_state.hpp"
#include "p3p3ds/hle/sysmem.hpp"
#include "p3p3ds/hle/hle_modules.hpp"

#include "psprecomp/allegrex_context.hpp"
#include "psprecomp/runtime.hpp"

#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <string_view>

namespace {

int g_failure_count = 0;

void check_condition(bool condition, std::string_view expr, std::string_view file, int line) {
    if (!condition) {
        std::cerr << "FAILED check at " << file << ":" << line << ": (" << expr << ")\n";
        ++g_failure_count;
    }
}

template <typename T, typename U>
void check_equal(const T &actual, const U &expected, std::string_view expr_actual,
                 std::string_view expr_expected, std::string_view file, int line) {
    if (actual != expected) {
        std::cerr << "FAILED check at " << file << ":" << line << ": "
                  << expr_actual << " == " << expr_expected << "\n"
                  << "  Actual:   0x" << std::hex << actual << "\n"
                  << "  Expected: 0x" << std::hex << expected << std::dec << "\n";
        ++g_failure_count;
    }
}

#define TEST_CHECK(cond) check_condition((cond), #cond, __FILE__, __LINE__)
#define TEST_CHECK_EQ(act, exp) check_equal((act), (exp), #act, #exp, __FILE__, __LINE__)

} // namespace

int main() {
    std::cout << "[TEST] Running focused SysMem HLE unit tests...\n";

    // 1. Direct function semantics test: sceKernelSetCompiledSdkVersion600_602
    {
        p3p3ds::KernelState direct_kernel;
        TEST_CHECK(!direct_kernel.has_compiled_sdk_version());
        TEST_CHECK_EQ(direct_kernel.compiled_sdk_version(), 0u);

        p3p3ds::hle::sceKernelSetCompiledSdkVersion600_602(direct_kernel, 0x06020010u);
        TEST_CHECK(direct_kernel.has_compiled_sdk_version());
        TEST_CHECK_EQ(direct_kernel.compiled_sdk_version(), 0x06020010u);
        TEST_CHECK((direct_kernel.system_flags() & 0x1000u) != 0u);
        std::cout << "  [PASS] Direct sceKernelSetCompiledSdkVersion600_602 semantics\n";
    }

    // 2. Direct function semantics test: sceKernelSetCompilerVersion
    {
        p3p3ds::KernelState direct_kernel;
        TEST_CHECK(!direct_kernel.has_compiler_version());
        TEST_CHECK_EQ(direct_kernel.compiler_version(), 0u);

        p3p3ds::hle::sceKernelSetCompilerVersion(direct_kernel, 0x00030306u);
        TEST_CHECK(direct_kernel.has_compiler_version());
        TEST_CHECK_EQ(direct_kernel.compiler_version(), 0x00030306u);
        TEST_CHECK((direct_kernel.system_flags() & 0x2000u) != 0u);
        std::cout << "  [PASS] Direct sceKernelSetCompilerVersion semantics\n";
    }

    // 3. Runtime import dispatch test: SysMemUserForUser::0x35669D4C
    {
        psprecomp::Runtime runtime;
        p3p3ds::KernelState kernel;

        p3p3ds::hle::register_all_hle_modules(runtime, kernel);

        // Prepare guest register state
        runtime.cpu().set_gpr(4, 0x06020010u); // $a0 = compiled SDK version (6.2.0 r16)
        runtime.cpu().set_gpr(2, 0xDEADBEEFu); // $v0 = dirty value

        // Dispatch SysMemUserForUser::0x35669D4C (sceKernelSetCompiledSdkVersion600_602)
        runtime.invoke_import("SysMemUserForUser", 0x35669D4Cu, runtime.cpu());

        // Verify runtime did not encounter missing import error
        TEST_CHECK(!runtime.stopped());

        // Verify kernel state recorded expected SDK version and flag
        TEST_CHECK(kernel.has_compiled_sdk_version());
        TEST_CHECK_EQ(kernel.compiled_sdk_version(), 0x06020010u);
        TEST_CHECK((kernel.system_flags() & 0x1000u) != 0u);

        // Verify guest return value in $v0 is 0 (SCE_KERNEL_ERROR_OK)
        TEST_CHECK_EQ(runtime.cpu().gpr[2], 0u);

        std::cout << "  [PASS] Runtime import dispatch (SysMemUserForUser::0x35669D4C)\n";
    }

    // 4. Runtime import dispatch test: SysMemUserForUser::0xF77D77CB
    {
        psprecomp::Runtime runtime;
        p3p3ds::KernelState kernel;

        p3p3ds::hle::register_all_hle_modules(runtime, kernel);

        // Prepare guest register state
        runtime.cpu().set_gpr(4, 0x00030306u); // $a0 = compiler version (3.3.6)
        runtime.cpu().set_gpr(2, 0xCAFEBABEu); // $v0 = dirty value

        // Dispatch SysMemUserForUser::0xF77D77CB (sceKernelSetCompilerVersion)
        runtime.invoke_import("SysMemUserForUser", 0xF77D77CBu, runtime.cpu());

        // Verify runtime did not encounter missing import error
        TEST_CHECK(!runtime.stopped());

        // Verify kernel state recorded expected compiler version and flag
        TEST_CHECK(kernel.has_compiler_version());
        TEST_CHECK_EQ(kernel.compiler_version(), 0x00030306u);
        TEST_CHECK((kernel.system_flags() & 0x2000u) != 0u);

        // Verify guest return value in $v0 is 0 (SCE_KERNEL_ERROR_OK)
        TEST_CHECK_EQ(runtime.cpu().gpr[2], 0u);

        std::cout << "  [PASS] Runtime import dispatch (SysMemUserForUser::0xF77D77CB)\n";
    }

    // 5. Combined sequence test: both services invoked on same kernel state
    {
        psprecomp::Runtime runtime;
        p3p3ds::KernelState kernel;

        p3p3ds::hle::register_all_hle_modules(runtime, kernel);

        runtime.cpu().set_gpr(4, 0x06020010u);
        runtime.cpu().set_gpr(2, 0x11111111u);
        runtime.invoke_import("SysMemUserForUser", 0x35669D4Cu, runtime.cpu());
        TEST_CHECK(!runtime.stopped());
        TEST_CHECK_EQ(runtime.cpu().gpr[2], 0u);

        runtime.cpu().set_gpr(4, 0x00030306u);
        runtime.cpu().set_gpr(2, 0x22222222u);
        runtime.invoke_import("SysMemUserForUser", 0xF77D77CBu, runtime.cpu());
        TEST_CHECK(!runtime.stopped());
        TEST_CHECK_EQ(runtime.cpu().gpr[2], 0u);

        TEST_CHECK_EQ(kernel.compiled_sdk_version(), 0x06020010u);
        TEST_CHECK_EQ(kernel.compiler_version(), 0x00030306u);
        TEST_CHECK_EQ(kernel.system_flags(), 0x3000u); // 0x1000 | 0x2000
        std::cout << "  [PASS] Combined SysMem services sequence (0x35669D4C + 0xF77D77CB)\n";
    }

    // 6. Direct Partition Allocator test: LowAligned allocation matching P3P UserSbrk
    {
        p3p3ds::KernelState kernel;
        auto &sm = kernel.sysmem();

        // P3P UserSbrk params: partition 2, name "UserSbrk", type 3 (LowAligned), size 16 MiB, align 4096
        const std::int32_t uid = sm.alloc_partition_memory(2u, "UserSbrk", 3u, 0x01000000u, 4096u);
        TEST_CHECK(uid > 0);
        TEST_CHECK_EQ(sm.block_count(), 1u);

        const std::uint32_t head = sm.get_block_head_addr(uid);
        TEST_CHECK_EQ(head & 0xFFFu, 0u); // 4096-aligned
        TEST_CHECK(head >= p3p3ds::hle::SysMemManager::kDefaultUserHeapBase);
        TEST_CHECK(head + 0x01000000u <= p3p3ds::hle::SysMemManager::kDefaultUserHeapEnd);

        const auto *blk = sm.find_block(uid);
        TEST_CHECK(blk != nullptr);
        TEST_CHECK_EQ(blk->name, std::string("UserSbrk"));
        TEST_CHECK_EQ(blk->size, 0x01000000u);
        TEST_CHECK_EQ(static_cast<std::uint32_t>(blk->type), 3u);

        // Free block
        TEST_CHECK_EQ(sm.free_partition_memory(uid), 0);
        TEST_CHECK_EQ(sm.block_count(), 0u);
        TEST_CHECK_EQ(sm.get_block_head_addr(uid), 0u);

        std::cout << "  [PASS] Direct SysMemManager LowAligned 16 MiB UserSbrk allocation\n";
    }

    // 7. Runtime HLE dispatch test: sceKernelAllocPartitionMemory + sceKernelGetBlockHeadAddr
    {
        psprecomp::Runtime runtime;
        p3p3ds::KernelState kernel;

        p3p3ds::hle::register_all_hle_modules(runtime, kernel);

        // Store "UserSbrk" in guest RAM
        const std::uint32_t name_addr = 0x08880000u;
        runtime.memory().copy_in(name_addr, std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t *>("UserSbrk\0"), 9u));

        // Setup GPRs: a0=2 (user partition), a1=name_addr, a2=3 (LowAligned), a3=0x1000000 (16 MiB), t0=4096 (align)
        runtime.cpu().set_gpr(4, 2u);
        runtime.cpu().set_gpr(5, name_addr);
        runtime.cpu().set_gpr(6, 3u);
        runtime.cpu().set_gpr(7, 0x01000000u);
        runtime.cpu().set_gpr(8, 4096u); // $t0 / 5th arg
        runtime.cpu().set_gpr(2, 0xDEADBEEFu);

        runtime.invoke_import("SysMemUserForUser", 0x237DBD4Fu, runtime.cpu());
        TEST_CHECK(!runtime.stopped());
        const auto uid = static_cast<std::int32_t>(runtime.cpu().gpr[2]);
        TEST_CHECK(uid > 0);

        // Now call sceKernelGetBlockHeadAddr with a0 = uid
        runtime.cpu().set_gpr(4, static_cast<std::uint32_t>(uid));
        runtime.cpu().set_gpr(2, 0u);

        runtime.invoke_import("SysMemUserForUser", 0x9D9A5BA1u, runtime.cpu());
        TEST_CHECK(!runtime.stopped());
        const std::uint32_t head_addr = runtime.cpu().gpr[2];
        TEST_CHECK(head_addr != 0u);
        TEST_CHECK_EQ(head_addr & 0xFFFu, 0u);

        std::cout << "  [PASS] Runtime HLE dispatch sceKernelAllocPartitionMemory + sceKernelGetBlockHeadAddr\n";
    }

    // 8. Free-list coalescing, High/HighAligned, Addr overlap rejection, and error codes
    {
        p3p3ds::KernelState kernel;
        auto &sm = kernel.sysmem();
        const std::uint32_t total = p3p3ds::hle::SysMemManager::kDefaultUserHeapEnd -
                                    p3p3ds::hle::SysMemManager::kDefaultUserHeapBase;
        TEST_CHECK_EQ(sm.total_free_memory(), total);
        TEST_CHECK_EQ(sm.max_free_memory(), total);

        // Validation errors
        TEST_CHECK_EQ(sm.alloc_partition_memory(2u, "bad_type", 5u, 0x1000u, 0u),
                      p3p3ds::hle::SCE_KERNEL_ERROR_ILLEGAL_MEMBLOCKTYPE);
        TEST_CHECK_EQ(sm.alloc_partition_memory(2u, "bad_align", 3u, 0x1000u, 300u),
                      p3p3ds::hle::SCE_KERNEL_ERROR_ILLEGAL_ALIGNMENT_SIZE);

        // High and HighAligned
        const auto h1 = sm.alloc_partition_memory(2u, "hi1", 1u, 0x1000u, 0u);
        TEST_CHECK(h1 > 0);
        TEST_CHECK_EQ(sm.get_block_head_addr(h1), p3p3ds::hle::SysMemManager::kDefaultUserHeapEnd - 0x1000u);

        const auto h2 = sm.alloc_partition_memory(2u, "hi_aligned", 4u, 0x1000u, 0x10000u);
        TEST_CHECK(h2 > 0);
        TEST_CHECK_EQ(sm.get_block_head_addr(h2) & 0xFFFFu, 0u);
        TEST_CHECK(sm.get_block_head_addr(h2) + 0x1000u <= sm.get_block_head_addr(h1));

        // Coalescing across 3 Low blocks freed out of order
        const auto b1 = sm.alloc_partition_memory(2u, "b1", 0u, 0x4000u, 0u);
        const auto b2 = sm.alloc_partition_memory(2u, "b2", 0u, 0x4000u, 0u);
        const auto b3 = sm.alloc_partition_memory(2u, "b3", 0u, 0x4000u, 0u);
        TEST_CHECK(b1 > 0 && b2 > 0 && b3 > 0);
        const std::uint32_t addr_b2 = sm.get_block_head_addr(b2);

        // Addr overlap rejection while b2 is live, then success after b2 is freed
        TEST_CHECK_EQ(sm.alloc_partition_memory(2u, "overlap", 2u, 0x2000u, addr_b2),
                      p3p3ds::hle::SCE_KERNEL_ERROR_MEMBLOCK_ALLOC_FAILED);
        TEST_CHECK_EQ(sm.free_partition_memory(b2), 0);
        const auto addr_ok = sm.alloc_partition_memory(2u, "exact", 2u, 0x2000u, addr_b2);
        TEST_CHECK(addr_ok > 0);
        TEST_CHECK_EQ(sm.get_block_head_addr(addr_ok), addr_b2);

        TEST_CHECK_EQ(sm.free_partition_memory(h1), 0);
        TEST_CHECK_EQ(sm.free_partition_memory(h2), 0);
        TEST_CHECK_EQ(sm.free_partition_memory(b1), 0);
        TEST_CHECK_EQ(sm.free_partition_memory(addr_ok), 0);
        TEST_CHECK_EQ(sm.free_partition_memory(b3), 0);
        TEST_CHECK_EQ(sm.total_free_memory(), total);
        TEST_CHECK_EQ(sm.max_free_memory(), total);

        std::cout << "  [PASS] SysMem free-list coalescing, High/HighAligned, and Addr overlap checks\n";
    }

    // 9. Heap vs thread stack non-overlap and stack reclamation
    {
        p3p3ds::KernelState kernel;
        psprecomp::GuestMemory memory;
        const std::uint32_t total = p3p3ds::hle::SysMemManager::kDefaultUserHeapEnd -
                                    p3p3ds::hle::SysMemManager::kDefaultUserHeapBase;

        // Fill all but 64 KiB of the user partition from the bottom.
        const std::int32_t big = kernel.sysmem().alloc_partition_memory(2u, "big", 0u, total - 0x10000u, 0u);
        TEST_CHECK(big > 0);
        TEST_CHECK_EQ(kernel.sysmem().total_free_memory(), 0x10000u);

        // One 64 KiB thread fits at the top without overlapping the heap; a second fails cleanly.
        const std::int32_t t1 = kernel.threads().create_thread("fit", 0x08804000u, 0x20, 0x10000u, 0x80000000u, 0u, memory);
        TEST_CHECK(t1 > 0);
        const auto *tcb1 = kernel.threads().get_thread(t1);
        TEST_CHECK(tcb1 != nullptr);
        if (tcb1 != nullptr) {
            TEST_CHECK_EQ(tcb1->stack_address, p3p3ds::hle::SysMemManager::kDefaultUserHeapEnd - 0x10000u);
            TEST_CHECK_EQ(tcb1->stack_top, p3p3ds::hle::SysMemManager::kDefaultUserHeapEnd);
        }
        TEST_CHECK_EQ(kernel.sysmem().total_free_memory(), 0u);

        const std::int32_t t2 = kernel.threads().create_thread("oom", 0x08804000u, 0x20, 0x10000u, 0x80000000u, 0u, memory);
        TEST_CHECK_EQ(t2, p3p3ds::hle::SCE_KERNEL_ERROR_NO_MEMORY);

        TEST_CHECK_EQ(kernel.threads().delete_thread(t1), 0);
        TEST_CHECK_EQ(kernel.sysmem().total_free_memory(), 0x10000u);
        TEST_CHECK_EQ(kernel.sysmem().free_partition_memory(big), 0);
        TEST_CHECK_EQ(kernel.sysmem().total_free_memory(), total);

        // 300 sequential 64 KiB create/delete cycles succeed (previously exhausted at 255).
        for (int i = 0; i < 300; ++i) {
            const std::int32_t tid = kernel.threads().create_thread("cycle", 0x08804000u, 0x20, 0x10000u, 0x80000000u, 0u, memory);
            TEST_CHECK(tid > 0);
            TEST_CHECK_EQ(kernel.threads().delete_thread(tid), 0);
        }
        TEST_CHECK_EQ(kernel.sysmem().total_free_memory(), total);
        TEST_CHECK_EQ(kernel.sysmem().max_free_memory(), total);

        std::cout << "  [PASS] Heap/stack non-overlap and 300-cycle stack reclamation\n";
    }

    if (g_failure_count > 0) {
        std::cerr << "[FAIL] " << g_failure_count << " test check(s) failed.\n";
        return 1;
    }

    std::cout << "[TEST] All SysMem HLE tests passed successfully.\n";
    return 0;
}
