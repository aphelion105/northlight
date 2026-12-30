#include "celestial_glare.h"
#include "celestial_veil.h"
#include "solar_visibility.h"

HostTexture loadCelestialArt(Device* dev, VkCommandBuffer cb, unsigned body, unsigned& outWidth) {
    outWidth = 0;
    if (body >= 2) return {};
    auto& texture = dev->host.celestialArt[body];
    {
        std::lock_guard<std::mutex> guard(hostLock);
        if (!texture.usable) {
            auto& retry = dev->host.celestialRetry[body];
            auto& job = dev->host.celestialLevels[body];
            // Missing or invalid artwork stays cached. Only transient preparation failures retry.
            if ((texture.tried && !retry.delay) || retry.waiting(GetTickCount64())) return {};
            bool prepared = false;
            try {
                if (!job.valid()) {
                    // The device owns the future. The worker only needs an immutable path and body.
                    job = std::async(std::launch::async, [directory = layerDir, body] {
                        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                        const auto path = std::filesystem::path(directory).parent_path() / "world-cache" /
                                          "celestial" / (body ? "moon.fct" : "sun.fct");
                        std::vector<NorthlightCelestialDisc::Texture> levels;
                        NorthlightCelestialDisc::Texture source;
                        if (!NorthlightCelestialDisc::loadTexture(NorthlightFiles::pathUtf8(path), source)) return levels;
                        if (body == 1) NorthlightCelestialDisc::softenMoonRim(source);
                        levels.push_back(std::move(source));
                        while (levels.back().width > 1 || levels.back().height > 1)
                            levels.push_back(NorthlightCelestialDisc::halve(levels.back()));
                        return levels;
                    }).share();
                }
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
                job.wait();
#endif
                if (job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return {};
                const auto& mips = job.get();
                const uint8_t* levels[10]{}; // loadTexture accepts at most 512x512, through the 1x1 level.
                if (mips.empty() || mips.size() > std::size(levels)) {
                    job = {};
                    texture.tried = true;
                    retry = {};
                    logf("CELESTIAL artwork unavailable body=%s", body ? "moon" : "sun");
                    return {};
                }
                prepared = true;
                for (size_t i = 0; i < mips.size(); ++i) levels[i] = mips[i].rgba.data();
                if (hostCreateImmutable(dev, texture, levels, uint32_t(mips.size()),
                                        mips[0].width, mips[0].height, 1,
                                        VK_FORMAT_R8G8B8A8_UNORM, 4, false)) {
                    dev->host.celestialArtWidth[body] = mips[0].width;
                    retry = {};
                    logf("CELESTIAL artwork loaded body=%s size=%ux%u mips=%zu",
                         body ? "moon" : "sun", mips[0].width, mips[0].height, mips.size());
                    job = {};
                }
            } catch (const std::exception&) {
                if (prepared) hostFreeImmutable(dev, texture); // Keep the CPU levels for upload retry.
                else job = {};
            }
            if (!texture.usable) {
                if (!retry.delay) logf("CELESTIAL artwork preparation failed body=%s", body ? "moon" : "sun");
                retry.fail(GetTickCount64());
                return {};
            }
        }
        outWidth = dev->host.celestialArtWidth[body];
    }
    return hostImmutableTexture(dev, cb, texture, nlvk::Family::Sky,body ? "moon art upload" : "sun art upload");
}

struct CelestialBodiesResult {
    uint32_t drawnBodiesMask = 0;
    uint32_t attemptedDiscs = 0, drawnDiscs = 0;
    float sunRows[58][4]{};
    bool sunVeilValid = false;
    VkImageView solarCoverage = VK_NULL_HANDLE;
};

// These samplers are statically used even when a uniform skips the texture read.
// The water mask is already readable. Reuse its view for disabled coverage and
// terrain (the layer leaves DiscTerrainPolicy.x at zero).
void celestialOcclusionTextures(HostPass& pass, const HostTarget& water, VkImageView coverage = VK_NULL_HANDLE) {
    pass.textures[2] = {water.view};
    pass.textures[3] = {coverage ? coverage : water.view};
    pass.textures[4] = {water.view};
}

VkImageView measureSolarCoverage(Device* dev, VkCommandBuffer cb, HostFrame& frame,
                                 const HostTarget& water, const float (*rows)[4]) {
    HostPass pass;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        pass.target = hostTarget(dev, frame, "solar coverage", 1, 1, VK_FORMAT_R8_UNORM);
    }
    if (!pass.target) return VK_NULL_HANDLE;
    pass.name = "solar visibility";
    pass.code = solar_visibility_spv;
    pass.bytes = sizeof solar_visibility_spv;
    pass.rows = rows;
    pass.rowCount = 47;
    pass.textures[0] = {frame.depth, false, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    celestialOcclusionTextures(pass, water);
    return hostDraw(dev, cb, frame, pass,nlvk::Family::Sky) ? pass.target->view : VK_NULL_HANDLE;
}

// Keep the full viewport for ray reconstruction. The shader clips to the
// same bounds before sampling this scratch image, so only the halo needs
// copying. Both the disc and its glare read the scene once.
bool drawCelestialPass(Device* dev, VkCommandBuffer cb, HostFrame& frame, HostPass& pass,
                       const float (&rows)[58][4]) {
    pass.textures[7] = pass.textures[9];
    if (rows[10][0] > 1.5f) {
        const auto limit = [&](int i) {
            const unsigned size = i % 2 ? frame.world.key.h : frame.world.key.w;
            return int(std::clamp(std::round(rows[57][i] * float(size)), 0.f, float(size)));
        };
        const int x = limit(0), y = limit(1), right = limit(2), bottom = limit(3);
        if (right <= x || bottom <= y) return false;
        const VkRect2D bounds{{x, y}, {unsigned(right - x), unsigned(bottom - y)}};
        auto* scene = hostSceneCopy(dev, cb, frame, nlvk::Family::Sky, "scene",
                                    "celestial scene copy", nullptr, bounds);
        if (!scene) return false;
        pass.textures[7] = {scene->view};
        pass.blend.blendEnable = VK_FALSE;
    }
    return hostDraw(dev, cb, frame, pass, nlvk::Family::Sky);
}

CelestialBodiesResult drawCelestialBodies(
    Device* dev, VkCommandBuffer cb, HostFrame& frame,
    const nlvk::FrameState& state, const nlvk::AoSettings& s, const nlvk::SkyFrame& sky,
    const NorthlightWeatherEffects::Frame& climate, float underwaterScale,
    const HostTarget& water, const HostTarget& effect,
    const HostTarget* skyLayers, bool foreverSkyReplaced, uint32_t suppressedMask) {
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    using namespace NorthlightCelestialGlow;
    CelestialBodiesResult res;
    if (!s.skyParity || !sky.valid) return res;

    const float weatherGain = climate.discGain() * underwaterScale;
    const bool hdr = hostFloatScene(frame);
    const auto width = frame.world.key.w, height = frame.world.key.h;
    const auto& camera = state.projection;
    const float projection[] = {camera.px, camera.py, 1.f, 0.f};

    // Diagnostic: why each body was (not) drawn, logged when the outcome changes (first 200 changes per body). Kept apart
    // for passes with and without sky layers: the client draws both kinds each present.
    static const char* lastOutcome[2][2] = {};
    static unsigned outcomeChanges[2] = {};
    const auto note = [&](unsigned body, const char* outcome) {
        const char*& last = lastOutcome[body][skyLayers ? 1 : 0];
        if (outcome == last) return;
        last = outcome;
        if (++outcomeChanges[body] <= 200)
            logf("CELESTIAL body=%s outcome=%s skyLayers=%d foreverReplaced=%d suppressed=%u", body ? "moon" : "sun", outcome,
                 int(skyLayers != nullptr), int(foreverSkyReplaced), suppressedMask);
    };

    for (unsigned body = 0; body < 2; ++body) {
        const auto& celBody = body == 0 ? sky.orbit.sun : sky.orbit.moon;
        if (celBody.alpha <= 0.f || celBody.direction[2] <= -std::sin(celBody.angularRadius)) {
            note(body, "inactive or below horizon");
            continue;
        }

        NorthlightCelestialDisc::Disc disc;
        if (!NorthlightCelestialDisc::prepare(celBody.direction, celBody.tint, celBody.alpha,
                                              celBody.angularRadius, disc)) {
            note(body, "disc prepare failed");
            continue;
        }

        const float edge = edgeFade(centreOutside(disc, state.inverseView, projection, width, height));
        if (edge <= 0.f) {
            note(body, "centre off screen (edge fade 0)");
            continue;
        }

        auto halo = disc;
        halo.tangentRadius *= supportRadius(body != 0);
        std::array<int, 4> bounds;
        if (!NorthlightCelestialDisc::screenBounds(halo, state.inverseView, camera.px, camera.py,
                                                   1.f, width, height, bounds.data())) {
            note(body, "halo screen bounds empty");
            continue;
        }

        res.attemptedDiscs |= 1u << body;
        unsigned artWidth = 0;
        const auto artwork = loadCelestialArt(dev, cb, body, artWidth);
        if (!artwork.view || !artWidth) {
            note(body, "artwork not loaded");
            continue;
        }

        float rows[58][4]{};
        rows[0][0] = 1.f / float(width);
        rows[0][1] = 1.f / float(height);
        rows[0][3] = 1.f / s.depthMax;
        std::copy_n(projection, 4, rows[1]);
        std::memcpy(&rows[2], state.inverseView, sizeof state.inverseView);
        NorthlightCelestialDisc::discRows(rows, disc);
        rows[9][3] *= edge;
        if (hdr) rows[10][0] = body ? 3.f : 2.f;
        rows[10][3] = 1.f; // Require clear native depth for the sky glare.
        rows[11][3] = (body == 0) ? 1.f : 0.f;
        NorthlightCelestialGlow::emissionRow(rows[12], body != 0, true, celBody.emission, false);
        rows[46][2] = NorthlightCelestialDisc::discLod(
            artWidth, disc.tangentRadius * std::fabs(camera.py) * 0.5f * float(height));
        rows[46][3] = 2.f;

        auto glareHue = sky.glareHue;
        if (sky.orbit.clockOnly) {
            glareHue.strength = 0.f;
            glareHue.moonStrength = 0.f;
        }
        const float tail = sunTailWeight(disc.direction[2]);
        glareConstants(glareHue, body, disc.tint, tail, 0.f, rows[47], rows[48],
                       celBody.glareTint, celBody.glareTintMix);
        const float glareGain = edge * celBody.glareGain * weatherGain;
        rows[12][2] *= glareGain;
        rows[47][3] *= glareGain;
        if (!body) {
            if (glareGain > 0 && solarTaps(disc, state.inverseView, projection, rows))
                res.solarCoverage = measureSolarCoverage(dev, cb, frame, water, rows);
            NorthlightCelestialGlow::solarCoverage(rows, res.solarCoverage != VK_NULL_HANDLE);
        }
        for (unsigned i = 0; i < bounds.size(); ++i)
            rows[57][i] = float(bounds[i]) * rows[0][i % 2];

        // The glare shader (CelestialDiscPS behind applyLayerCelestial, scripts/build_vulkan_layer.py) outputs nothing at
        // a pixel when any of these hold: outside the halo bounds (rows[57]); the water mask's r or any effect-mask channel
        // is set (protectedCelestialPixel: discard); the raw depth is below 1 - 2^-24 (rows[10].w, strict sky depth:
        // returns 0); terrain coverage (DiscTerrain, when rows[46].x); and over sky layers, the layers' alpha
        // (transmission). hostDraw succeeding, the CELESTIAL "drawn" outcome and LUNARGLARE recorded say only that the
        // draw was recorded. A moon that is drawn but not seen: read the masks back at its pixel first.
        if (skyLayers || hdr) {
            rows[49][0] = skyLayers ? 1.f : (suppressedMask & (1u << body)) ? 2.f : 3.f;
            rows[49][1] = celBody.emission;
            rows[49][2] = disc.opacity * weatherGain;
            rows[49][3] = foreverSkyReplaced ? 1.f : 0.f;
            surfaceTint(glareHue, body, disc.tint, hdr, rows[50]);
            if (foreverSkyReplaced) {
                for (unsigned i = 0; i < 6; ++i) {
                    rows[51 + i][0] = sky.environment.sky.color[i][0];
                    rows[51 + i][1] = sky.environment.sky.color[i][1];
                    rows[51 + i][2] = sky.environment.sky.color[i][2];
                    rows[51 + i][3] = 1.f;
                }
            }
            HostPass pass;
            pass.rows = rows;
            pass.rowCount = 58;
            pass.textures[0] = {frame.depth, false, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
            pass.textures[1] = artwork;
            celestialOcclusionTextures(pass, water, body ? VK_NULL_HANDLE : res.solarCoverage);
            pass.textures[6] = {skyLayers ? skyLayers->view : effect.view, false};
            pass.textures[8] = {water.view};
            pass.textures[9] = {effect.view};
            pass.name = body ? "lunar glare" : "solar glare";
            pass.code = celestial_glare_spv;
            pass.bytes = sizeof celestial_glare_spv;
            pass.blend = {VK_TRUE, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD,
                          VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD, 0x7};
            const bool drawn = drawCelestialPass(dev, cb, frame, pass, rows);
            note(body, drawn ? (skyLayers ? "drawn over sky layers" : "drawn in HDR") : "celestial composition failed");
            if (drawn) {
                res.drawnDiscs |= 1u << body;
                res.drawnBodiesMask |= (1u << body);
                if (body == 0) {
                    std::memcpy(res.sunRows, rows, sizeof rows);
                    res.sunVeilValid = true;
                }
            }
        } else {
            float discRows[58][4];
            std::memcpy(discRows, rows, sizeof rows);
            NorthlightCelestialGlow::emissionRow(discRows[12], body != 0, false, celBody.emission, false);
            constants(glareHue, body, 0.f, discRows[47], discRows[48]);
            discRows[9][3] *= weatherGain;
            discRows[46][3] = 0.f;
            std::fill_n(discRows[49], 4, 0.f);

            HostPass discPass;
            discPass.rows = discRows;
            discPass.rowCount = 58;
            discPass.textures[0] = {frame.depth, false, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
            discPass.textures[1] = artwork;
            celestialOcclusionTextures(discPass, water, body ? VK_NULL_HANDLE : res.solarCoverage);
            discPass.textures[6] = {effect.view};
            discPass.textures[7] = {effect.view};
            discPass.textures[8] = {water.view};
            discPass.textures[9] = {effect.view};
            discPass.name = body ? "lunar disc" : "solar disc";
            discPass.code = celestial_glare_spv;
            discPass.bytes = sizeof celestial_glare_spv;
            const VkBlendFactor dstBlend = (suppressedMask & (1u << body))
                                               ? VK_BLEND_FACTOR_ONE
                                               : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            discPass.blend = {VK_TRUE, VK_BLEND_FACTOR_SRC_ALPHA, dstBlend, VK_BLEND_OP_ADD,
                              VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD, 0x7};
            const bool discOk = hostDraw(dev, cb, frame, discPass,nlvk::Family::Sky);
            if (discOk) res.drawnDiscs |= 1u << body;

            HostPass glarePass = discPass;
            glarePass.rows = rows;
            glarePass.name = body ? "lunar glare" : "solar glare";
            glarePass.blend = {VK_TRUE, VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD,
                               VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD, 0x7};
            const bool glareOk = hostDraw(dev, cb, frame, glarePass,nlvk::Family::Sky);
            note(body, discOk || glareOk ? "drawn as disc" : "disc and glare draws failed");
            if (glareOk || discOk) {
                res.drawnBodiesMask |= (1u << body);
                if (body == 0) {
                    std::memcpy(res.sunRows, rows, sizeof rows);
                    res.sunVeilValid = true;
                }
            }
        }
    }
    return res;
}

bool drawSolarVeil(Device* dev, VkCommandBuffer cb, HostFrame& frame,
                   const CelestialBodiesResult& celestialRes, const nlvk::SkyFrame& sky,
                   const HostTarget& water, const HostTarget& effect, bool hasSkyLayers) {
    const nlvk::CpuFamilyScope cpuFamily(nlvk::Family::Sky);
    if (!celestialRes.sunVeilValid || hasSkyLayers) return false;
    const float hazeAtSun = NorthlightCelestialGlow::hazeAtSun(
        sky.hazeConstants.haze[3], sky.hazeConstants.shape[2],
        sky.orbit.sun.direction[2] - sky.horizonSine);
    const float veil = NorthlightCelestialGlow::veilStrength(
        celestialRes.sunRows[9][3], 1.f, hazeAtSun, 1.f);
    if (!(veil > 0.f)) return false;

    float rows[58][4];
    std::memcpy(rows, celestialRes.sunRows, sizeof rows);
    rows[12][2] = 0.f;
    rows[47][3] *= veil;
    if (!(rows[47][3] > 0.f)) return false;

    HostPass pass;
    pass.name = "solar veil";
    pass.code = celestial_veil_spv;
    pass.bytes = sizeof celestial_veil_spv;
    pass.rows = rows;
    pass.rowCount = 58;
    pass.textures[0] = {frame.depth, false, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[1] = pass.textures[0];
    celestialOcclusionTextures(pass, water, celestialRes.solarCoverage);
    pass.textures[6] = {effect.view};
    pass.textures[8] = {water.view};
    pass.textures[9] = {effect.view};
    pass.blend = {VK_TRUE, VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD,
                  VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD, 0x7};
    return drawCelestialPass(dev, cb, frame, pass, rows);
}
