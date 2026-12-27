#pragma once

// These are Northlight-owned threads. Older Windows versions and portable
// stubs can run the same scheduling code without thread descriptions.
#include "windows_worker_policy.h"
#if defined(NORTHLIGHT_WINDOWS_CPU) && !defined(NL_STUB)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace NorthlightWorker {
inline void describe([[maybe_unused]] const wchar_t* name) noexcept{
#if defined(NORTHLIGHT_WINDOWS_CPU) && !defined(NL_STUB)
    using SetName=HRESULT(WINAPI*)(HANDLE,PCWSTR);
    const auto setName=reinterpret_cast<SetName>(reinterpret_cast<void*>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"SetThreadDescription")));
    if(setName)setName(GetCurrentThread(),name);
#endif
}
}
