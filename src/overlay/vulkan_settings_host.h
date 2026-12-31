#pragma once
// The settings panel's Vulkan host interface, shared by Native Vulkan and the stock-client Vulkan layer.
#include <cstdint>

namespace NorthlightNativeClient {
struct SettingsVertex {
    float x, y, u, v;
    std::uint32_t rgba;
};

struct SettingsDraw {
    int clip[4];
    unsigned firstIndex, indexCount, baseVertex;
};

// Native Vulkan records the same settings panel using its own window and graphics device.
struct VulkanSettingsHost {
    void* (*createFont)(unsigned width, unsigned height, const void* rgba);
    void (*destroyFont)(void* font);
    void (*drawList)(unsigned width, unsigned height, void* font, const SettingsVertex* vertices, unsigned vertexCount,
                     const std::uint16_t* indices, unsigned indexCount, const SettingsDraw* draws, unsigned drawCount);
    bool (*canCalibrate)();
    void (*calibration)(const float* rectangle, const float* linearColour);
    bool wallRelief = false;
    bool terrainRelief = false;
    bool grassRelief = false;
    bool modelRelief = false;
    bool wallDisplacement = false;
    bool terrainDisplacement = false;
    bool modelDisplacement = false;
    bool grassDisplacement = false;
    bool spellFog = false;
    bool canopy = false;
    bool nativeModelLights = false;
    bool nativeTerrainLights = false;
    bool tideglassFineHighlights = false;
    bool tideglassExtendedConfig = false;
    std::uint64_t adapterLuid = 0;
    unsigned adapterVendor = 0;
    unsigned adapterDevice = 0;
    char adapterName[160] = {};
    // Optional, appended last so positional initializers keep compiling (layer host).
    const char* unavailableReason = nullptr;
    void (*diagnostics)(float scale) = nullptr;
    void (*lightEmitters)(float scale) = nullptr;
    bool hdr10Supported = false;
    bool hdr10Active = false;
    bool (*debugHudWanted)() = nullptr;
    void (*debugHud)(float scale) = nullptr;
};
} // namespace NorthlightNativeClient
