// Launch the adjacent Photo Mode client on the larger of two asymmetric L3 caches.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

static unsigned population(ULONG_PTR bits) {
    unsigned count = 0;
    while (bits) {
        bits &= bits - 1;
        ++count;
    }
    return count;
}

static ULONG_PTR photoCacheMask(HANDLE process) {
    DWORD_PTR allowed = 0, system = 0;
    if (GetActiveProcessorGroupCount() != 1 ||
        GetActiveProcessorCount(0) > sizeof(ULONG_PTR) * 8 ||
        !GetProcessAffinityMask(process, &allowed, &system) || allowed != system)
        return 0;

    DWORD bytes = 0;
    if (GetLogicalProcessorInformation(nullptr, &bytes) || GetLastError() != ERROR_INSUFFICIENT_BUFFER ||
        !bytes || bytes % sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION))
        return 0;
    std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> records(bytes / sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION));
    if (!GetLogicalProcessorInformation(records.data(), &bytes)) return 0;
    ULONG_PTR masks[2]{};
    DWORD sizes[2]{};
    unsigned caches = 0;
    for (const auto& entry : records) {
        if (entry.Relationship != RelationCache || entry.Cache.Level != 3 || entry.Cache.Type != CacheUnified) continue;
        if (caches == 2) return 0;
        masks[caches] = entry.ProcessorMask;
        sizes[caches++] = entry.Cache.Size;
    }
    if (caches != 2 || !masks[0] || !masks[1] || !sizes[0] || !sizes[1] ||
        (masks[0] & masks[1]) || (masks[0] | masks[1]) != system ||
        population(masks[0]) != population(masks[1])) return 0;
    const unsigned large = sizes[1] > sizes[0] ? 1 : 0;
    return sizes[large] / sizes[1 - large] >= 2 ? masks[large] : 0;
}

static ULONG_PTR placeClient(HANDLE process) {
    const ULONG_PTR mask = photoCacheMask(process);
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
