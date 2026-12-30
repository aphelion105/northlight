#pragma once
#include "frame_values.h"
#include "host_ground.h"
#include "surface_fog.h"
#include <cstddef>

// Local integration ABI. The module owns no D3D device or render hooks. Explicit
// visual-time testing may intercept two validated native clock reads and pin the
// core for process lifetime; disabling restores native time without clock writes.
// Create/destroy contexts and all GPU calls on the host's device thread. Capture
// client inputs on the game thread, before queuing the returned immutable handle.
// Retain frame handles until replay retires them. All allocations are released by
// their creating module. Borrowed textures remain alive through end_frame/lost.
constexpr uint32_t kWaterHostABI = 1;
struct WaterHostContext;
struct WaterHostFrame;
struct WaterHostStamp { uint64_t session, generation, frame; };
struct WaterHostCamera
{
    uint32_t size;
    float view[16], projection[16];
    D3DVIEWPORT9 viewport;
    uint32_t nativeFogRangeKnown;
    float nativeFogStart, nativeFogEnd;
};
// A rigid transport for owned-world reflections: its GameObject display and
// complete world pose in row vectors, scale included.
struct WaterHostReflectionObject
{
    uint64_t identity;
    uint32_t display;
    float transform[16];
};
constexpr uint32_t kWaterHostMaxReflectionObjects = 16;
// Optional copy_frame record for hosts with verified world context. Its first
// member is the original ABI-1 record; older cores accept the original size.
struct WaterHostWorldFrame
{
    WaterFrameValues values{};
    int32_t mapId = -1;
    uint32_t zoneId = 0;
    uint32_t modelMilliseconds = 0;
    uint32_t skyPaletteKnown = 0;
    uint32_t skyPalette[6] = {};
    // Optional tail: transports near the camera. Cores also accept the record
    // without it (kWaterHostWorldFrameBaseSize), and older cores accept only that.
    uint32_t reflectionObjectCount = 0;
    WaterHostReflectionObject reflectionObjects[kWaterHostMaxReflectionObjects] = {};
    WaterHostGround ground{};
    // Optional side*side byte mask, borrowed for copy_frame just like ground.bed.
    // Revisions cover the mask too. Older hosts supplied only the ground record.
    const uint8_t* nonWater = nullptr;
    // Optional side*side RGBA field, borrowed only during copy_frame. Keep
    // the previous record's trailing padding in its accepted byte count.
    alignas(uint64_t) const float* swash = nullptr;
};
constexpr uint32_t kWaterHostClassifiedSize = offsetof(WaterHostWorldFrame, swash);
constexpr uint32_t kWaterHostGroundSize = offsetof(WaterHostWorldFrame, nonWater);
constexpr uint32_t kWaterHostTransportSize = offsetof(WaterHostWorldFrame, ground);
constexpr uint32_t kWaterHostWorldFrameBaseSize = offsetof(WaterHostWorldFrame, reflectionObjectCount);
struct WaterHostReflection
{
    uint32_t size;
    IDirect3DTexture9* colour;
    IDirect3DTexture9* depth;
    float height;
    float projection[16];
};
enum WaterHostPass : uint32_t
{
    WaterHostBeforeModels = 1,
    WaterHostAmbientOcclusion,
    WaterHostRainRings,
    WaterHostPuddles,
    WaterHostBeforeLiquid,
    WaterHostCompositeWater,
    WaterHostWorldDone,
    WaterHostCausticBounce,
    WaterHostCausticLight,
    WaterHostWantsUnderwaterShadows, // Optional query before supplying maps to WorldDone.
    WaterHostHasCausticDetail, // Accepts the fine-map tail and shadowed surface input.
    WaterHostHasShoreMasks, // Accepts draw-local foreground masks for the shore extension.
};
// Native is the default each frame. Enhanced coverage must be confirmed by the
// host for this exact frame; DLL presence is never a readiness signal.
enum WaterHostFog : uint32_t {
    WaterHostNativeFog = 0, WaterHostFogCoversWater = 1,
    // Native mirror fog is retained. The host also lights the world with spatial fog this frame.
    WaterHostSpatialFog = 2
};
struct WaterHostResources
{
    uint32_t size;
    IDirect3DTexture9* depth;
    IDirect3DSurface9* boundDepth;
    // Optional tail (legacy size remains accepted): native water positive view distance / coverage.
    // It identifies water independently of later characters/models. Borrowed through end_frame/lost.
    IDirect3DTexture9* nativeWater = nullptr;
    // Optional lit copy of scene_before (liquid ABI 7), same pixels/format/size.
    // Consumed synchronously by CompositeWater only; never retained or released.
    // Other passes and older resource sizes keep the core's original snapshot.
    IDirect3DTexture9* refractionScene = nullptr;
    // Optional liquid ABI 8 input: full-target G16R16F sun/moon visibility at
    // the native liquid surface, in [0,1]. Point sampled; 1 is unshadowed.
    // Includes host shadow-strength/weather policy, excludes light intensity.
    // Consumed synchronously by CompositeWater; null keeps native lighting.
    // The host owns allocation/contents through the call, including failure.
    IDirect3DTexture9* surfaceVisibility = nullptr;
};
// Optional liquid ABI 12 tail. Keep the original resources size for older
// cores and for passes that do not consume the terrain fog measurement.
struct WaterHostFogResources
{
    WaterHostResources base;
    water::SurfaceFog fog;
};
// Optional liquid ABI 13 tail for CompositeWater. The host built base.depth
// from nativeWater and this exact opaque depth. Both are read-only and
// borrowed through the call. Other hosts retain the pre-liquid comparison.
struct WaterHostSurfaceResources
{
    WaterHostFogResources terrain;
    IDirect3DTexture9* opaqueDepth;
};
// Liquid ABI 14. The host can request the encoded diffuse contribution
// from this draw. The returned texture is borrowed until end_frame/lost.
struct WaterHostLightingResources
{
    WaterHostSurfaceResources surface;
    IDirect3DTexture9** diffuse;
};
// WaterHostPuddles only. All textures are borrowed for this synchronous draw.
// A null bed selects the ground captured by the native client reader.
struct WaterHostPuddleResources
{
    WaterHostResources base;
    IDirect3DTexture9 *bed, *actors, *effects, *rainMask;
    float origin[2], wetness, rain;
    uint32_t nameStencil, emission;
};
// Optional frame input. Earlier hosts and cores keep full transmission.
struct WaterHostCausticLightResources
{
    WaterHostResources base;
    float sun, moon;
};
// Borrowed only for the current draw, after the host has built its shadow maps.
struct WaterHostCausticResources
{
    WaterHostResources base;
    IDirect3DSurface9* target;
    IDirect3DTexture9 *nearMap, *farMap, *effects, *rainMask;
    float projection[6][4];
    uint32_t nameStencil, emission;
    // Optional tail, queried before submitting to an older core.
    IDirect3DTexture9* actorMap;
    float actorProjection[3][4];
};
struct WaterHostShadowedSurface
{
    WaterHostLightingResources lighting;
    const WaterHostCausticResources* shadows;
};
struct WaterHostShoreMasks
{
    IDirect3DTexture9 *actors, *effects, *rainMask;
    uint32_t emission;
};
struct WaterHostShoreSurface
{
    WaterHostShadowedSurface receiver;
    WaterHostShoreMasks masks;
};
struct WaterHostAPI
{
    uint32_t abi, size;
    WaterHostContext* (__cdecl* create)(IDirect3DDevice9*, const char* settingsPath);
    int (__cdecl* destroy)(WaterHostContext*);
    WaterHostFrame* (__cdecl* copy_frame)(const WaterFrameValues*, uint32_t size);
    WaterHostFrame* (__cdecl* capture_client)(const WaterHostCamera*);
    void (__cdecl* retain_frame)(WaterHostFrame*);
    void (__cdecl* release_frame)(WaterHostFrame*);
    int (__cdecl* begin_frame)(WaterHostContext*, WaterHostFrame*, WaterHostStamp*);
    int (__cdecl* set_reflection)(WaterHostContext*, WaterHostStamp, const WaterHostReflection*);
    int (__cdecl* set_fog)(WaterHostContext*, WaterHostStamp, WaterHostFog);
    int (__cdecl* draw)(WaterHostContext*, WaterHostStamp, WaterHostPass, const WaterHostResources*, int shadeSurface);
    int (__cdecl* end_frame)(WaterHostContext*);
    int (__cdecl* lost)(WaterHostContext*);
    int (__cdecl* restored)(WaterHostContext*);
    int (__cdecl* can_unload)();
};
using WaterHostGetAPIFn = const WaterHostAPI* (__cdecl*)(uint32_t abi, uint32_t size);
