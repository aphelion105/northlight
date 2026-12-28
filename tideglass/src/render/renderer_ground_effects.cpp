// What is drawn on the ground rather than on a liquid: ambient occlusion, rain rings and puddles.
#include "render/renderer_internal.h"
#include "vs_ring.h"
#include "host_api.h"
#include "render/splash_pick.h"

using namespace render_detail;

bool Renderer::EnsureOcclusionTargets(IDirect3DDevice9* dev, const D3DSURFACE_DESC& depth)
{
    if (m_occlusion[0] && m_occlusionWidth == depth.Width && m_occlusionHeight == depth.Height)
        return true;
    SafeRelease(m_occlusion[0]);
    SafeRelease(m_occlusion[1]);
    for (auto*& target : m_occlusion)
        if (FAILED(dev->CreateTexture(depth.Width, depth.Height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_R16F,
                                      D3DPOOL_DEFAULT, &target, nullptr)))
        {
            SafeRelease(m_occlusion[0]);
            SafeRelease(m_occlusion[1]);
            m_occlusionWidth = 0;
            m_occlusionHeight = 0;
            return Skip("ambient occlusion targets could not be created");
        }
    m_occlusionWidth = depth.Width;
    m_occlusionHeight = depth.Height;
    return true;
}

bool Renderer::AmbientOcclusion(IDirect3DDevice9* dev, IDirect3DTexture9* depthTexture, IDirect3DSurface9* boundDepth,
                                const FrameInputs& in, const Config& cfg)
{
    if (cfg.ambientOcclusion <= 0.0f)
        return false;
    D3DSURFACE_DESC desc = {};
    float frame[9][4];
    if (FAILED(boundDepth->GetDesc(&desc)) || !BuildFrameConstants(in, cfg, desc, frame) ||
        !EnsureOcclusionTargets(dev, desc))
        return false;
    SavedTargets saved(m_passRestoreFailed);
    if (!BeginPass(dev, boundDepth, saved))
        return false;
    const D3DVIEWPORT9 vp = FullDepth(in.viewport);
    const float pixelsPerYard = 0.5f * vp.Height * in.glProjection[5];
    const float occlusion[2][4] = {
        {cfg.ambientOcclusionRadius, cfg.ambientOcclusionDistance * kOcclusionFadeStart, cfg.ambientOcclusionDistance,
         pixelsPerYard},
        {in.fogStart, in.fogEnd, cfg.ambientOcclusion, 0.0f},
    };
    dev->SetPixelShaderConstantF(0, &frame[0][0], kFrameConstants);
    dev->SetPixelShaderConstantF(kOcclusionRegister, &occlusion[0][0], 2);
    BindPointTexture(dev, 0, depthTexture);
    if(!SetTarget(dev, m_occlusion[0]))return false;
    dev->SetViewport(&vp);
    if (FAILED(BindPixelShader(dev, m_aoPs))) return false;
    DrawScreenTriangle(dev);

    const float across[4] = {1.0f, 0.0f, kOcclusionBlurDepthTolerance, 0.0f};
    const float down[4] = {0.0f, 1.0f, kOcclusionBlurDepthTolerance, 1.0f};
    if (FAILED(BindPixelShader(dev, m_aoBlurPs))) return false;
    if(!SetTarget(dev, m_occlusion[1]))return false;
    dev->SetViewport(&vp);
    dev->SetPixelShaderConstantF(kOcclusionRegister, across, 1);
    BindPointTexture(dev, 2, m_occlusion[0]);
    DrawScreenTriangle(dev);

    // The last run shades a copy of the scene (the scratch copy, taken afresh wherever else it is used) back onto it.
    D3DSURFACE_DESC colorDesc = {};
    if (FAILED(saved.color[0]->GetDesc(&colorDesc)) || !EnsureSceneTargets(dev, colorDesc) ||
        !CopyToTexture(dev, saved.color[0], m_sceneWithWater))
    {
        saved.Restore();
        return Skip("scene copy for the ambient occlusion failed");
    }
    const float shade[4] = {cfg.ambientOcclusionColor[0], cfg.ambientOcclusionColor[1], cfg.ambientOcclusionColor[2],
                            0.0f};
    dev->SetRenderTarget(0, saved.color[0]);
    dev->SetViewport(&vp);
    dev->SetPixelShaderConstantF(kOcclusionRegister, down, 1);
    dev->SetPixelShaderConstantF(kOcclusionRegister + 1, shade, 1);
    BindPointTexture(dev, 2, m_occlusion[1]);
    BindPointTexture(dev, 3, m_sceneWithWater);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, kColorOnly);
    const bool drawn=SUCCEEDED(DrawScreenTriangle(dev));
    if (!saved.Restore() || !drawn) return false;
    ++m_groundEffects.occlusion;
    return true;
}

bool Renderer::EnsureRingMap(IDirect3DDevice9* dev)
{
    if (m_ringShaderFailed) return false;
    if ((!m_ringVs && FAILED(p_vs_ring.Create(dev, &m_ringVs))) ||
        (!m_ringDecl && FAILED(dev->CreateVertexDeclaration(kRingVertex, &m_ringDecl)))) {
        m_ringShaderFailed = true;
        return false;
    }

    if (m_ringMap)
        return true;
    if (FAILED(dev->CreateTexture(kRingMapCells, kRingMapCells, 1, D3DUSAGE_RENDERTARGET, D3DFMT_G16R16F,
                                  D3DPOOL_DEFAULT, &m_ringMap, nullptr)))
        return Skip("ring map could not be created");
    return true;
}

namespace
{
// Whether a splash lands on water or ground there (by the ground map), rather than on something standing above it.
bool LandsOnSurface(const GroundMap* ground, const Splash& splash)
{
    if (!ground)
        return true;
    const int x = static_cast<int>((splash.x - ground->Origin()[0]) / GroundMap::kCellSize);
    const int y = static_cast<int>((splash.y - ground->Origin()[1]) / GroundMap::kCellSize);
    if (x < 0 || y < 0 || x >= GroundMap::kCells || y >= GroundMap::kCells)
        return true;
    const float land = ground->Heights()[y * GroundMap::kCells + x];
    const float water = ground->LiquidHeights()[y * GroundMap::kCells + x];
    if (land <= GroundMap::kUnknown && water <= GroundMap::kUnknown)
        return true;
    return std::fabs(splash.z - land) < kRingSurfaceHeight || std::fabs(splash.z - water) < kRingSurfaceHeight;
}

}

bool Renderer::DrawRainRings(IDirect3DDevice9* dev, IDirect3DSurface9* boundDepth, const FrameInputs& in,
                             const Config& cfg)
{
    m_ringFrame = m_worldFrame;
    m_ringMapReach = 0.0f;
    if (in.splashCount <= 0 || !in.splashes || cfg.rainRings <= 0.0f || !EnsureRingMap(dev))
        return false;
    const float cell = kRingMapArea / kRingMapCells;
    m_ringMapOrigin[0] = std::floor((in.cameraPosition[0] - kRingMapArea * 0.5f) / cell) * cell;
    m_ringMapOrigin[1] = std::floor((in.cameraPosition[1] - kRingMapArea * 0.5f) / cell) * cell;
    struct RingVertex
    {
        float position[4];
        float ring[4];
    };
    static std::vector<RingVertex> vertices;
    static water::SplashPicks picks;
    const bool cached = in.cacheRainPicks && in.splashCount >= 256 && picks.prepare();
    vertices.clear();
    const float corners[6][2] = {{-1, -1}, {1, -1}, {-1, 1}, {-1, 1}, {1, -1}, {1, 1}};
    for (int i = 0; i < in.splashCount; ++i)
    {
        const Splash& splash = in.splashes[i];
        if (picks.pick(splash.x, splash.y, cached) >= cfg.rainRings || !LandsOnSurface(in.ground, splash))
            continue;
        const float phase = std::clamp(splash.age / kSplashRingSeconds, 0.0f, 1.0f);
        for (const auto& corner : corners)
        {
            const float x = splash.x + corner[0] * kRingExtent;
            const float y = splash.y + corner[1] * kRingExtent;
            vertices.push_back({{(x - m_ringMapOrigin[0]) / kRingMapArea * 2.0f - 1.0f,
                                 1.0f - (y - m_ringMapOrigin[1]) / kRingMapArea * 2.0f, 0.0f, 1.0f},
                                {corner[0] * kRingExtent, corner[1] * kRingExtent, phase, 0.0f}});
        }
    }
    SavedTargets saved(m_passRestoreFailed);
    if (!BeginPass(dev, boundDepth, saved))
        return false;
    if(!SetTarget(dev, m_ringMap))return false;
    D3DVIEWPORT9 vp = {0, 0, kRingMapCells, kRingMapCells, 0.0f, 1.0f};
    dev->SetViewport(&vp);
    dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0);
    if (!vertices.empty())
    {
        dev->SetVertexShader(m_ringVs);
        dev->SetVertexDeclaration(m_ringDecl);
        if (FAILED(BindPixelShader(dev, m_ringPs))) return false;
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
        dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
        if (FAILED(dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(vertices.size() / 3), vertices.data(),
                                        sizeof(RingVertex)))) return false;
    }
    if (!saved.Restore()) return false;
    m_ringMapReach = in.splashReach;
    m_ringCount = static_cast<unsigned>(vertices.size() / 6);
    return true;
}

// The ring map for the rain rings on the puddles and the water (see water_common.hlsli); its reach is 0 when it has
// no rings this frame.
void Renderer::PrepareRainRings(IDirect3DDevice9* dev, IDirect3DSurface9* boundDepth, const FrameInputs& in, const Config& cfg)
{
    if (m_ringFrame == m_worldFrame)
        return;
    TimeBegin(GpuTimer::RainRings);
    DrawRainRings(dev, boundDepth, in, cfg);
    TimeEnd(GpuTimer::RainRings);
}

bool Renderer::BindRingMap(IDirect3DDevice9* dev)
{
    const float ringMap[4]={m_ringMapOrigin[0],m_ringMapOrigin[1],1.f/kRingMapArea,m_ringMapReach};
    const bool constants=SUCCEEDED(dev->SetPixelShaderConstantF(kRingMapRegister,ringMap,1));
    return BindLinearTexture(dev,kRingMapStage,m_ringMapReach>0?m_ringMap:nullptr)&&constants;
}

// How hard it rains now (0..1): the game's weather, or the test rain when one is set.
float Renderer::RainNow(const FrameInputs& in, const Config& cfg)
{
    return cfg.testRain >= 0.0f ? cfg.testRain : std::clamp(in.rain, 0.0f, 1.0f);
}

static bool BindCausticMaps(IDirect3DDevice9* dev, const WaterHostCausticResources& maps)
{
    auto* actor = maps.base.size == sizeof(maps) ? maps.actorMap : nullptr;
    const float options[] = {actor ? -1.f : 0.f, 0.f, 0.f, 0.f};
    return SUCCEEDED(dev->SetPixelShaderConstantF(58, maps.projection[0], 6)) &&
           (!actor || SUCCEEDED(dev->SetPixelShaderConstantF(66, maps.actorProjection[0], 3))) &&
           SUCCEEDED(dev->SetPixelShaderConstantF(69, options, 1)) &&
           BindPointTexture(dev, 3, maps.nearMap) && BindPointTexture(dev, 4, maps.farMap) &&
           BindPointTexture(dev, 5, actor);
}

// Called inside the surface or underwater pass immediately before it rebinds
// its final target. Never return the previous frame's result on failure.
IDirect3DTexture9* Renderer::ResolveCausticVisibility(IDirect3DDevice9* dev, IDirect3DTexture9* depth,
    const FrameInputs& in, const float (&frame)[9][4])
{
    const auto* maps = in.caustics;
    D3DSURFACE_DESC desc{}, have{};
    if (!maps || !maps->nearMap || !depth || FAILED(depth->GetLevelDesc(0, &desc))) return nullptr;
    if (m_causticVisibility && (FAILED(m_causticVisibility->GetLevelDesc(0, &have)) ||
        have.Width != desc.Width || have.Height != desc.Height)) SafeRelease(m_causticVisibility);
    if (!m_causticVisibility && FAILED(dev->CreateTexture(desc.Width, desc.Height, 1, D3DUSAGE_RENDERTARGET,
        D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &m_causticVisibility, nullptr))) return nullptr;
    const auto vp = FullDepth(in.viewport);
    const float controls[] = {-1.f, maps->farMap ? 1.f : 0.f, 1.f, 0.f};
    if (!SetTarget(dev, m_causticVisibility) || FAILED(dev->SetViewport(&vp)) ||
        FAILED(dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xf)) ||
        FAILED(dev->SetPixelShaderConstantF(0, frame[0], kFrameConstants)) ||
        FAILED(dev->SetPixelShaderConstantF(64, controls, 1)) ||
        FAILED(BindPixelShader(dev, m_causticVisibilityPs)) || !BindPointTexture(dev, 1, depth) ||
        !BindCausticMaps(dev, *maps) || FAILED(DrawScreenTriangle(dev))) return nullptr;
    return m_causticVisibility;
}

bool Renderer::CausticBounce(IDirect3DDevice9* dev, IDirect3DTexture9* depthTexture, IDirect3DSurface9* boundDepth,
                             const FrameInputs& in, const Config& cfg)
{
    const auto* host = in.caustics;
    if (!host || !host->target || !host->nearMap || !cfg.surface || cfg.caustics <= 0 ||
        in.cameraInWater || in.cameraInSlime || !in.ground || !in.ground->NearbyWaterKnown())
        return false;
    D3DSURFACE_DESC desc = {};
    float frame[9][4], constants[kWaterConstants][4];
    m_usingEnvironment = cfg.waterAtmosphere && m_environment && m_environment->Available();
    struct Restore { bool& active; ~Restore() { active = false; } } reset{m_usingEnvironment};
    if (FAILED(boundDepth->GetDesc(&desc)) || !BuildFrameConstants(in, cfg, desc, frame) ||
        !BuildWaterConstants(in, cfg, ConfigFile::WaterStyle(cfg), m_waterSurface, frame, constants))
        return false;
    auto* ground = GroundTexture(dev, in.ground, true);
    if (!ground) return false;
    const auto* origin = in.ground->Origin();
    const float field[] = {origin[0], origin[1], 1.f / GroundMap::kArea, 0.f};
    const float controls[][4] = {
        {-1.f, host->farMap ? 1.f : 0.f, 1.f, OvercastAmount(in, cfg)},
        {host->base.nativeWater ? 1.f : 0.f, host->effects ? (host->emission ? 2.f : 1.f) : 0.f,
         host->rainMask ? 1.f : 0.f, 0.f}
    };
    SavedTargets saved(m_passRestoreFailed);
    if (!BeginPass(dev, boundDepth, saved)) return false;
    const D3DVIEWPORT9 vp = FullDepth(in.viewport);
    if (FAILED(dev->SetRenderTarget(0, host->target)) || FAILED(dev->SetViewport(&vp)) ||
        FAILED(dev->SetRenderState(D3DRS_COLORWRITEENABLE, kColorOnly)) ||
        FAILED(dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE)) ||
        FAILED(dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD)) ||
        FAILED(dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_DESTCOLOR)) ||
        FAILED(dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE)) ||
        (host->nameStencil && !BindForegroundStencil(dev, boundDepth, host->nameStencil)) ||
        FAILED(dev->SetPixelShaderConstantF(0, &frame[0][0], kFrameConstants)) ||
        FAILED(dev->SetPixelShaderConstantF(kFrameConstants, &constants[0][0], kWaterConstants)) ||
        FAILED(dev->SetPixelShaderConstantF(57, field, 1)) ||
        !BindCausticMaps(dev, *host) ||
        FAILED(dev->SetPixelShaderConstantF(64, controls[0], 2)) ||
        FAILED(BindPixelShader(dev, m_causticPs)) || !BindPointTexture(dev, 1, depthTexture) ||
        !BindPointTexture(dev, 7, ground) ||
        !BindPointTexture(dev, 12, host->base.nativeWater) || !BindPointTexture(dev, 13, host->effects) ||
        !BindPointTexture(dev, 15, host->rainMask)) return false;
    const bool drawn = SUCCEEDED(DrawScreenTriangle(dev));
    return saved.Restore() && drawn;
}

bool Renderer::Puddles(IDirect3DDevice9* dev, IDirect3DTexture9* depthTexture, IDirect3DSurface9* boundDepth,
                       const FrameInputs& in, const Config& cfg)
{
    const auto* host = in.puddles;
    if (cfg.puddles <= 0 || in.cameraInWater || in.cameraInSlime || (!in.ground && !(host && host->bed)))
        return false;
    const float rain = host ? host->rain : RainNow(in, cfg);
    if (host) {
        m_wetness = host->wetness;
    } else {
        m_localWetness.advanceOnce(m_worldFrame, std::to_string(in.mapId), GetTickCount64(), rain,
                                    cfg.puddleFillSeconds, cfg.puddleDrySeconds);
        m_wetness = m_localWetness.value();
    }
    if (!(m_wetness > 0)) return false;
    PrepareRainRings(dev, boundDepth, in, cfg);
    m_usingEnvironment = cfg.waterAtmosphere && m_environment && m_environment->Available();
    struct RestoreEnvironment { bool& active; ~RestoreEnvironment() { active = false; } } reset{m_usingEnvironment};
    D3DSURFACE_DESC desc = {};
    float frame[9][4];
    float constants[kWaterConstants][4];
    if (FAILED(boundDepth->GetDesc(&desc)) || !BuildFrameConstants(in, cfg, desc, frame) ||
        !BuildWaterConstants(in, cfg, ConfigFile::WaterStyle(cfg), m_waterSurface, frame, constants))
        return false;
    const bool external = host && host->bed;
    const auto* origin = external ? host->origin : in.ground->Origin();
    IDirect3DTexture9* ground = external ? host->bed : GroundTexture(dev, in.ground);
    if (!ground)
        return false;
    SavedTargets saved(m_passRestoreFailed);
    if (!BeginPass(dev, boundDepth, saved))
        return false;
    D3DSURFACE_DESC colorDesc = {};
    if (FAILED(saved.color[0]->GetDesc(&colorDesc)) || !EnsureSceneTargets(dev, colorDesc) ||
        !CopyToTexture(dev, saved.color[0], m_sceneWithWater))
    {
        saved.Restore();
        return Skip("scene copy for the puddles failed");
    }
    const float puddles[kPuddleConstants][4] = {
        {m_wetness, rain, cfg.puddles, cfg.rainRingStrength},
        {origin[0], origin[1], 1.0f / GroundMap::kArea, GroundMap::kCellSize},
    };
    const D3DVIEWPORT9 vp = FullDepth(in.viewport);
    const float masks[] = {host && host->actors ? 1.f : 0.f, host && host->base.nativeWater ? 1.f : 0.f,
                           host && host->effects ? (host->emission ? 2.f : 1.f) : 0.f, host && host->rainMask ? 1.f : 0.f};
    if (FAILED(dev->SetRenderTarget(0, saved.color[0])) || FAILED(dev->SetViewport(&vp)) ||
        FAILED(dev->SetRenderState(D3DRS_COLORWRITEENABLE, kColorOnly)) ||
        (host && host->nameStencil && !BindForegroundStencil(dev, boundDepth, host->nameStencil)) ||
        FAILED(dev->SetPixelShaderConstantF(0, &frame[0][0], kFrameConstants)) ||
        FAILED(dev->SetPixelShaderConstantF(kFrameConstants, &constants[0][0], kWaterConstants)) ||
        FAILED(dev->SetPixelShaderConstantF(kPuddleRegister, &puddles[0][0], kPuddleConstants)) ||
        FAILED(dev->SetPixelShaderConstantF(91, masks, 1)) || !BindRingMap(dev) ||
        FAILED(BindPixelShader(dev, m_puddlePs)) || !BindPointTexture(dev, 0, depthTexture) ||
        !BindPointTexture(dev, 1, depthTexture) || !BindLinearTexture(dev, 2, m_sceneWithWater) ||
        !BindSky(dev, 5, cfg) || !BindLinearTexture(dev, 7, ground) ||
        !BindPointTexture(dev, 12, host ? host->actors : nullptr) ||
        !BindPointTexture(dev, 13, host ? host->base.nativeWater : nullptr) ||
        !BindPointTexture(dev, 14, host ? host->effects : nullptr) ||
        !BindPointTexture(dev, 15, host ? host->rainMask : nullptr)) return false;
    const bool drawn = SUCCEEDED(DrawScreenTriangle(dev));
    if (!saved.Restore() || !drawn) return false;
    ++m_groundEffects.puddles;
    return true;
}
