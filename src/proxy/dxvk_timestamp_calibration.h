#pragma once

#include <cstdint>
#include <d3d9.h>
#include <windows.h>

namespace NorthlightDxvk {

// The DXVK interop interface exposes its Vulkan device without draining work.
// Only its first method is needed. The GUID and ABI match DXVK 3.2.
class TimestampCalibration {
    struct Interop : IUnknown {
        virtual void STDMETHODCALLTYPE GetVulkanHandles(void**, void**, void**) = 0;
    };
    struct TimestampInfo {
        std::uint32_t type;
        const void* next;
        std::int32_t domain;
    };
    using Function = void (WINAPI*)();
    using GetProc = Function (WINAPI*)(void*, const char*);
    using GetDomains = std::int32_t (WINAPI*)(void*, std::uint32_t*, std::int32_t*);
    using GetTimestamps = std::int32_t (WINAPI*)(void*, std::uint32_t, const TimestampInfo*,
                                                std::uint64_t*, std::uint64_t*);
    static constexpr std::int32_t Device = 0, Qpc = 3;
    static constexpr std::uint32_t TimestampInfoType = 1000184000;
    void* device = nullptr;
    GetTimestamps timestamps = nullptr;

public:
    struct Sample {
        std::uint64_t gpuTicks = 0, qpcTicks = 0, maxDeviationNs = 0;
    };

    bool initialize(IDirect3DDevice9* d) {
        constexpr GUID iid{0x2eaa4b89, 0x0107, 0x4bdb, {0x87,0xf7,0x0f,0x54,0x1c,0x49,0x3c,0xe0}};
        Interop* interop = nullptr;
        if (FAILED(d->QueryInterface(iid, reinterpret_cast<void**>(&interop))) || !interop) return false;
        void* instance = nullptr;
        void* physical = nullptr;
        interop->GetVulkanHandles(&instance, &physical, &device);
        interop->Release();
        // The live DXVK device owns this loader for the lifetime of the probe.
        const auto loader = GetModuleHandleW(L"vulkan-1.dll");
        if (!loader || !instance || !physical || !device) return false;
        const auto getInstance = reinterpret_cast<GetProc>(GetProcAddress(loader, "vkGetInstanceProcAddr"));
        const auto getDevice = reinterpret_cast<GetProc>(GetProcAddress(loader, "vkGetDeviceProcAddr"));
        if (!getInstance || !getDevice) return false;
        auto domains = reinterpret_cast<GetDomains>(getInstance(instance, "vkGetPhysicalDeviceCalibrateableTimeDomainsKHR"));
        if (!domains) domains = reinterpret_cast<GetDomains>(getInstance(instance, "vkGetPhysicalDeviceCalibrateableTimeDomainsEXT"));
        if (!domains) return false;
        std::int32_t supported[16]{};
        std::uint32_t count = 16;
        if (domains(physical, &count, supported) != 0 || count > 16) return false;
        bool haveGpu = false, haveQpc = false;
        for (std::uint32_t i = 0; i < count; ++i) {
            haveGpu |= supported[i] == Device;
            haveQpc |= supported[i] == Qpc;
        }
        if (!haveGpu || !haveQpc) return false;
        timestamps = reinterpret_cast<GetTimestamps>(getDevice(device, "vkGetCalibratedTimestampsKHR"));
        if (!timestamps) timestamps = reinterpret_cast<GetTimestamps>(getDevice(device, "vkGetCalibratedTimestampsEXT"));
        return timestamps != nullptr;
    }

    bool read(Sample& sample) const {
        if (!timestamps) return false;
        const TimestampInfo inputs[]{{TimestampInfoType, nullptr, Device}, {TimestampInfoType, nullptr, Qpc}};
        std::uint64_t values[2]{}, deviation = 0;
        if (timestamps(device, 2, inputs, values, &deviation) != 0) return false;
        sample = {values[0], values[1], deviation};
        return true;
    }
};

}
