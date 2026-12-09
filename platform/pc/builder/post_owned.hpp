#pragma once
// Hands a heap payload from a worker thread to the window (Windows Builder).
// The window procedure takes ownership of the LPARAM (unique_ptr in WndProc).
// PostMessageW fails when the window is gone or its queue is full (10,000
// messages by default, USERPostMessageLimit); the payload is then freed here
// instead of leaking. A message the window must not miss (a worker that
// finished) is retried while the window still exists.
#include <windows.h>

#include <memory>
#include <utility>

namespace p3p3ds::builder {

enum class Delivery { BestEffort, UntilWindowGone };

template <class T>
bool post_owned(HWND wnd, UINT message, std::unique_ptr<T> payload, Delivery delivery = Delivery::BestEffort) {
    for (;;) {
        if (PostMessageW(wnd, message, 0, reinterpret_cast<LPARAM>(payload.get()))) {
            payload.release(); // now owned by the window procedure
            return true;
        }
        if (delivery == Delivery::BestEffort || !IsWindow(wnd)) return false; // payload freed here
        Sleep(10); // queue full: wait for the window to read some of it
    }
}

} // namespace p3p3ds::builder
