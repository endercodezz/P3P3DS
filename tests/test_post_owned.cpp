// post_owned (platform/pc/builder/post_owned.hpp, #134): a payload posted to a
// window is freed exactly once whether the post succeeds (by the window
// procedure), fails because the queue is full, or fails because the window is
// gone; a completion message is retried until the window has room again.
#include "../platform/pc/builder/post_owned.hpp"

#include <atomic>
#include <iostream>
#include <thread>

namespace {
int failures = 0;
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " << #x << "\n"; ++failures; } } while (0)

std::atomic<int> alive{0}, received{0};
struct Payload {
    Payload() { ++alive; }
    ~Payload() { --alive; }
};

constexpr UINT kPayload = WM_APP + 1, kFiller = WM_APP + 2;

LRESULT CALLBACK proc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == kPayload) {
        std::unique_ptr<Payload> p(reinterpret_cast<Payload *>(lp));
        ++received;
        return 0;
    }
    return DefWindowProcW(wnd, msg, wp, lp);
}

HWND make_window() {
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"p3p_post_owned_test";
        registered = RegisterClassW(&wc) != 0;
    }
    return CreateWindowExW(0, L"p3p_post_owned_test", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
}

void pump() {
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
}

// Fills the window's queue until PostMessageW refuses; returns how many fit.
int fill(HWND wnd) {
    int n = 0;
    while (PostMessageW(wnd, kFiller, 0, 0)) ++n;
    return n;
}
} // namespace

int main() {
    using p3p3ds::builder::Delivery;
    using p3p3ds::builder::post_owned;

    HWND wnd = make_window();
    CHECK(wnd != nullptr);

    // Delivered: the window procedure owns and frees it.
    CHECK(post_owned(wnd, kPayload, std::make_unique<Payload>()));
    CHECK(alive == 1);
    pump();
    CHECK(received == 1 && alive == 0);

    // Queue full: refused and freed here (the old code leaked it).
    const int queued = fill(wnd);
    CHECK(queued > 0);
    CHECK(!post_owned(wnd, kPayload, std::make_unique<Payload>()));
    CHECK(alive == 0);

    // Completion message: retried until the window reads its queue.
    std::atomic<bool> done{false}, delivered{false};
    std::thread worker([&] {
        delivered = post_owned(wnd, kPayload, std::make_unique<Payload>(), Delivery::UntilWindowGone);
        done = true;
    });
    Sleep(100);
    CHECK(!done); // still waiting: the queue is full
    while (!done) { pump(); Sleep(1); }
    worker.join();
    pump();
    CHECK(delivered && received == 2 && alive == 0);

    // Window gone: refused and freed, also for a completion message.
    DestroyWindow(wnd);
    CHECK(!post_owned(wnd, kPayload, std::make_unique<Payload>()));
    CHECK(!post_owned(wnd, kPayload, std::make_unique<Payload>(), Delivery::UntilWindowGone));
    CHECK(alive == 0);

    if (failures == 0) std::cout << "test_post_owned: all checks passed (queue held " << queued << " messages)\n";
    return failures == 0 ? 0 : 1;
}
