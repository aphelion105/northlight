// Windows rounds every sleep_for up to the system timer tick (15.6 ms by default), so a native test
// that sleeps for microseconds runs ~100x longer than on POSIX. Including this header raises the
// process's timer resolution to 1 ms (timeBeginPeriod) before main and asks Windows to keep honoring
// it while the process is in the background. No-op off Windows.
// winmm is loaded at run time, so test builds need no extra -l flag, and the kernel32 declarations
// below match <windows.h> exactly, so either include order compiles.
#pragma once
#include <chrono>
#include <thread>
#ifdef _WIN32
#include <cstdint>
struct HINSTANCE__;
typedef std::intptr_t(__stdcall* NorthlightFarProc)();
extern "C" __declspec(dllimport) HINSTANCE__* __stdcall LoadLibraryA(const char*);
extern "C" __declspec(dllimport) NorthlightFarProc __stdcall GetProcAddress(HINSTANCE__*, const char*);
namespace NorthlightTestTimer {
template<class F> F proc(const char* dll, const char* name) {
    HINSTANCE__* module = LoadLibraryA(dll);
    return module ? reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(module, name))) : nullptr;
}
[[maybe_unused]] static const bool period = [] {
    // Windows 11 may ignore a background process's timer request; opt out of that (best effort).
    struct { unsigned long version, controlMask, stateMask; } throttling{1, 0x4 /* IGNORE_TIMER_RESOLUTION */, 0};
    if (auto set = proc<int(__stdcall*)(void*, int, void*, unsigned long)>("kernel32.dll", "SetProcessInformation"))
        set(reinterpret_cast<void*>(std::intptr_t(-1)) /* GetCurrentProcess() */, 4 /* ProcessPowerThrottling */,
            &throttling, sizeof throttling);
    auto begin = proc<unsigned(__stdcall*)(unsigned)>("winmm.dll", "timeBeginPeriod");
    return begin && begin(1) == 0;
}();
}
#endif
namespace NorthlightTestTimer {
// A short injected delay (µs): on Windows even a 1 ms timer turns each one into ~1.6 ms, so yield
// until the deadline instead; elsewhere sleep_for is already accurate.
template<class Rep, class Period> void delay(std::chrono::duration<Rep, Period> d) {
#ifdef _WIN32
    for (const auto end = std::chrono::steady_clock::now() + d; std::chrono::steady_clock::now() < end;)
        std::this_thread::yield();
#else
    std::this_thread::sleep_for(d);
#endif
}
}
