// Launch the adjacent Photo Mode client on the larger of two asymmetric L3 caches.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <string>
#include "../src/core/cache_topology_windows.h"

static ULONG_PTR placeClient(HANDLE process) {
    const ULONG_PTR mask = NorthlightCacheTopology::preferred(process);
    if (!mask) return 0;
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (!job) return 0;
    JOBOBJECT_BASIC_LIMIT_INFORMATION limits{};
    limits.LimitFlags = JOB_OBJECT_LIMIT_AFFINITY;
    limits.Affinity = mask;
    const bool assigned = SetInformationJobObject(job, JobObjectBasicLimitInformation, &limits, sizeof(limits))
        && AssignProcessToJobObject(job, process);
    // Without KILL_ON_JOB_CLOSE the kernel retains the job until its last process exits.
    CloseHandle(job);
    return assigned ? mask : 0;
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 2 || (wcscmp(argv[1], L"Wow.exe") && wcscmp(argv[1], L"WowClient64.exe"))) {
        std::fputs("Usage: northlight-photo-launch Wow.exe | WowClient64.exe\n", stderr);
        return 2;
    }
    wchar_t module[32768];
    const DWORD length = GetModuleFileNameW(nullptr, module, DWORD(sizeof(module) / sizeof(*module)));
    if (!length || length >= sizeof(module) / sizeof(*module)) return 1;
    const std::wstring path(module, length);
    const auto slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return 1;
    const std::wstring folder = path.substr(0, slash);
    const std::wstring client = folder + L"\\" + argv[1];
    std::wstring command = L"\"" + client + L"\" -d3d9";
    STARTUPINFOW inherited{}, child{};
    GetStartupInfoW(&inherited);
    child.cb = sizeof(child);
    if ((inherited.dwFlags & STARTF_USESHOWWINDOW) && inherited.wShowWindow == SW_SHOWNOACTIVATE) {
        child.dwFlags = STARTF_USESHOWWINDOW;
        child.wShowWindow = SW_SHOWNOACTIVATE;
    }
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(client.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED,
                        nullptr, folder.c_str(), &child, &process)) {
        std::fprintf(stderr, "Could not start the Photo Mode client (Windows error %lu).\n", GetLastError());
        return 1;
    }
    const ULONG_PTR mask = placeClient(process.hProcess);
    const bool started = ResumeThread(process.hThread) != DWORD(-1);
    if (!started) TerminateProcess(process.hProcess, 1);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    if (!started) { std::fputs("Could not resume the Photo Mode client.\n", stderr); return 1; }
    std::printf("Photo Mode PID=%lu cacheMask=0x%llx\n", process.dwProcessId, static_cast<unsigned long long>(mask));
    return 0;
}
