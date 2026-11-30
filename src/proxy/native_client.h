#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <vector>
#include "../core/diagnostic_capture_request.h"
#include "../../tideglass/src/frame/reflection_object.h"

struct IDirect3D9;
namespace NorthlightCelestial { struct Snapshot; }
namespace NorthlightEffectSwitches { struct Settings; }
namespace NorthlightQuality { struct Settings; }
namespace NorthlightCelestialProfiles { struct Table; }
namespace NorthlightRegionalShadow { struct Table; }

namespace NorthlightNativeClient {
enum class GraphicsApi { GameSetting, Vulkan, D3D9Ex, D3D9 };
GraphicsApi preferredGraphicsApi() noexcept;
unsigned drawDistanceYards() noexcept;
bool d3d9TideglassDaylight() noexcept;
bool d3d9OutlandPlanetScale() noexcept;
bool isAuthoredSkyboxMaterial(const char* texture,unsigned triangles) noexcept;
bool scaleOutlandPlanetBone(const float positions[8][3],unsigned count,float rows[12],
                          const char* d3d9Model=nullptr) noexcept;
std::filesystem::path settingsFile(const wchar_t* name);
struct VulkanExecutionOptions {
    unsigned framesInFlight = 2;
    bool localOcclusion = true;
    bool commandStream = true;
    bool skipDelayedPresents = true;
};
const VulkanExecutionOptions& vulkanExecutionOptions() noexcept;

struct Frame {
    char map[64]{};
    std::int32_t mapId=-1;
    std::uint32_t zoneId=0,modelMilliseconds=0;
    std::uint32_t skyPalette[6]{};
    bool skyPaletteKnown=false;
    float pose[12]{}; // position, forward, right, up
    float view[16]{};
    float lightDirection[3]{};
    float dayFraction=0;
    std::uint32_t direct=0,ambient=0;
    unsigned liquidId=0;
    int liquidBank=-1;
    float liquidDepth=0;
    unsigned weatherType=0;
    float weatherIntensity=0;
    bool attachedCamera=false;
    bool nativeShadowMapsSuppressed=false;
    unsigned transportCount=0;
    ReflectionObject transports[kMaxReflectionObjects]{};
};

struct Ship {
    std::uintptr_t identity=0;
    float position[3]{};
    float speed=0;
    std::int32_t mapId=-1;
};

// Called from the client's graphics and world code on the D3D9 owner thread.
// The factory consumes the client's initial reference, even when it returns the raw object.
IDirect3D9* attachD3D9(IDirect3D9* factory, unsigned sdkVersion, void* d3d9);
bool d3d9ShadowReplacementRequested() noexcept;
void publishFrame(const Frame* frame, const NorthlightCelestial::Snapshot* celestial = nullptr) noexcept;
void publishShip(const Ship& ship) noexcept;
unsigned copyShips(Ship* output, unsigned capacity) noexcept;
unsigned captureTransportReflections(const float* camera, ReflectionObject (&output)[kMaxReflectionObjects]);
void setLiquidDraw(int soundBank, unsigned liquidId) noexcept;
void openSettings() noexcept;
bool vulkanModelReceiverShader(const std::uint8_t* bytecode, unsigned bytes, bool unlit) noexcept;
struct VulkanEmissionShader {
    float rgbScale=0, alphaScale=0;
    unsigned sampler[2]{}, uv[2]{}, samples=0;
    bool textureAlpha=false, secondRGB=false, secondRGBAlpha=false, secondAlpha=false;
};
bool vulkanEmissionShader(const std::uint8_t* vertex, unsigned vertexBytes, const std::uint8_t* pixel,
                          unsigned pixelBytes, VulkanEmissionShader& out) noexcept;
int vulkanModelRoomLevel(const float* bank, const float* ambient, const float* direct) noexcept;
struct VulkanRoomGI {
    float ambientShare[6];
};
VulkanRoomGI vulkanRoomGI() noexcept;
void loadVulkanQuality(NorthlightQuality::Settings& quality,
                       std::shared_ptr<const NorthlightCelestialProfiles::Table>& celestial,
                       NorthlightRegionalShadow::Table& shadowRanges) noexcept;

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
};

bool renderVulkanSettings(void* window, const VulkanSettingsHost& host, unsigned width, unsigned height,
                          float hdrSdrWhite, float displayPeak) noexcept;
void stopVulkanSettings() noexcept;
void setVulkanTideglassFineHighlights(bool available) noexcept;
void setVulkanTideglassExtendedConfig(bool available) noexcept;
enum class VulkanEffectStage : unsigned {
    DirectionalShadows, OpaqueLighting, LocalLighting, ContactAO, Atmosphere,
    LiquidCapture, LiquidSurface, Underwater, WeatherLens, Bloom, HDR, Count
};
struct VulkanEffectTiming {
    double cpuMs = 0.0;
    double gpuMs = 0.0;
    unsigned intervals = 0;
};
struct VulkanEffectsTiming {
    std::uint64_t serial = 0;
    double cpuMs = -1.0;
    double gpuMs = -1.0;
    VulkanEffectTiming stages[static_cast<unsigned>(VulkanEffectStage::Count)] = {};
};
bool vulkanWantsEffectsTiming() noexcept;
bool vulkanWantsRenderProfile() noexcept;
void vulkanPresented(void* window, unsigned width, unsigned height, bool eligible,
                     const VulkanEffectsTiming& effects, double presentCpuMs, std::int64_t presentQpc) noexcept;
void logVulkanSpellDraw(std::uint64_t frame, unsigned draw, unsigned blend, unsigned depthFunc,
                        unsigned indices, const char* shader, const char* result) noexcept;
void logVulkanSpellFrame(std::uint64_t frame, unsigned draws, unsigned remaining) noexcept;
enum class VulkanCaptureFormat { Bgra8, Rgba16Float, R32Float, Rg32Float, Rg16Float };
struct VulkanCaptureImage {
    const char* name = nullptr;
    unsigned width = 0, height = 0;
    VulkanCaptureFormat format = VulkanCaptureFormat::Bgra8;
    std::vector<std::uint8_t> pixels;
    std::optional<NorthlightDiagnosticCapture::ShadowProjection> shadowProjection;
};
unsigned takeVulkanDiagnosticRequest() noexcept;
void saveVulkanDiagnostics(unsigned scopes, std::uint64_t serial, bool failed,
                           std::vector<VulkanCaptureImage> images) noexcept;
bool vulkanEffectsEnabled() noexcept;
const NorthlightEffectSwitches::Settings& vulkanEffectSwitches() noexcept;
unsigned vulkanWorldView() noexcept;
void noteVulkanWorldInspection() noexcept;
bool takeVulkanWorldInspection() noexcept;
bool takeVulkanSettings(NorthlightQuality::Settings& quality,
                        std::shared_ptr<const NorthlightCelestialProfiles::Table>& celestial,
                        float* hdr, unsigned hdrCount, unsigned (&nativeLightLimits)[2], bool& committed) noexcept;

#ifdef NORTHLIGHT_NATIVE_GX
const Frame* currentFrame() noexcept;
const NorthlightCelestial::Snapshot* currentCelestial() noexcept;
int liquidDraw(unsigned& liquidId) noexcept;
#endif
}
