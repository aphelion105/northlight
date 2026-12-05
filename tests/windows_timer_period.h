// Windows rounds every sleep_for up to the system timer tick (15.6 ms by default), so a native test
// that sleeps for microseconds runs ~100x longer than on POSIX. Including this header raises the
// process's timer resolution to 1 ms (timeBeginPeriod) before main. No-op off Windows.
// winmm is loaded at run time, so test builds need no extra -l flag, and the two kernel32
// declarations below match <windows.h> exactly, so either include order compiles.
#pragma once
#ifdef _WIN32
#include <cstdint>
struct HINSTANCE__;
extern "C" __declspec(dllimport) HINSTANCE__* __stdcall LoadLibraryA(const char*);
typedef std::intptr_t(__stdcall* NorthlightFarProc)();
extern "C" __declspec(dllimport) NorthlightFarProc __stdcall GetProcAddress(HINSTANCE__*, const char*);
namespace NorthlightTestTimer {
[[maybe_unused]] static const bool period = [] {
    HINSTANCE__* winmm = LoadLibraryA("winmm.dll");
    void* begin = winmm ? reinterpret_cast<void*>(GetProcAddress(winmm, "timeBeginPeriod")) : nullptr;
    return begin && reinterpret_cast<unsigned(__stdcall*)(unsigned)>(begin)(1) == 0;
}();
}
#endif
