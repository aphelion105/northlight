#include "celestial_visibility.h"
#include "celestial_glare.h"
#include "celestial_veil.h"

HostTexture verifiedLunarAlpha(Device* dev, VkCommandBuffer cb) {
    auto& texture = dev->host.lunarArt;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        if (!texture.tried) {
            texture.tried = true;
            const auto path = std::filesystem::path(layerDir).parent_path() / "world-cache" / "celestial" / "moon.fct";
            std::ifstream file(path, std::ios::binary | std::ios::ate);
            const auto length = file.tellg();
            constexpr size_t header = 16;
            unsigned width = 0;
            uint64_t expected = 0;
            // FCT1 byte identities from textures\moon.blp in common.MPQ and the verified HD archive.
            if (length == header + 128 * 128 * 4) {
                width = 128;
                expected = 0x8eab40c2c2570351ull;
            } else if (length == header + 512 * 512 * 4) {
                width = 512;
                expected = 0xe2ffdadf57cfee85ull;
            }
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
            else if (length == header + 32 * 32 * 4) {
                width = 32;
                expected = 0x32985db605559c4cull;
            }
#endif
            if (width) {
                file.seekg(0);
                std::vector<uint8_t> bytes(header + width * width * 4);
                if (file.read(reinterpret_cast<char*>(bytes.data()), bytes.size()) &&
                    fnv(bytes.data(), bytes.size()) == expected) {
                    std::vector<uint8_t> alpha(width * width);
                    for (size_t i = 0; i < alpha.size(); ++i) alpha[i] = bytes[header + i * 4 + 3];
                    if (hostCreateImmutableR8(dev, texture, alpha.data(), width, width))
                        logf("LUNARGLARE artwork verified size=%u hash=%016llx", width,
                             static_cast<unsigned long long>(expected));
                }
            }
            if (!texture.usable) logf("LUNARGLARE skipped: local stock moon artwork unavailable");
        }
    }
    return hostImmutableTexture(dev, cb, texture, "lunar art upload");
}

bool drawCelestialGlare(Device* dev, VkCommandBuffer cb, HostFrame& frame,
                        const nlvk::FrameState& state, const nlvk::AoSettings& settings,
                        const HostTarget& water, const HostTarget& effect, bool lunar) {
    using namespace NorthlightCelestialGlow;
    NorthlightCelestial::Context orbit;
    if (!NorthlightCelestial::fromWorldClock(state.dayFraction, state.map, orbit)) return false;
    if (!NorthlightCelestial::resolveRendererSky(orbit, state.direct, !lunar && settings.foreverCelestial, state.map).valid)
        return false;

    const auto& body = lunar ? orbit.moon : orbit.sun;
    NorthlightCelestialDisc::Disc disc;
    const float opacity = body.alpha * (1.f - clamp01(state.storm));
    if (body.direction[2] <= -std::sin(body.angularRadius) ||
        !NorthlightCelestialDisc::prepare(body.direction, body.tint, opacity, body.angularRadius, disc)) return false;

    const auto width = frame.world.key.w, height = frame.world.key.h;
    const auto& camera = state.projection;
    const float projection[] = {camera.px, camera.py, 1.f, 0.f};
    const float edge = edgeFade(centreOutside(disc, state.inverseView, projection, width, height));
    if (edge <= 0.f) return false;
    const float supportRadius = lunar ? MoonGlareSupport : SunGlareSupport;
    auto support = disc;
    support.tangentRadius *= supportRadius;
    std::array<int, 4> bounds;
    if (!NorthlightCelestialDisc::screenBounds(support, state.inverseView, camera.px, camera.py,
                                               1.f, width, height, bounds.data())) return false;

    float rows[58][4]{};
    rows[0][0] = 1.f / width;
    rows[0][1] = 1.f / height;
    rows[0][3] = 1.f / settings.depthMax;
    std::copy_n(projection, 4, rows[1]);
    std::memcpy(&rows[2], state.inverseView, sizeof state.inverseView);
    std::copy_n(disc.direction, 3, rows[6]);
    std::copy_n(disc.right, 3, rows[7]);
    std::copy_n(disc.up, 3, rows[8]);
    std::copy_n(disc.tint, 3, rows[9]);
    rows[6][3] = disc.tangentRadius;
    rows[9][3] = disc.opacity * edge;
    rows[10][3] = 1.f; // Require clear native depth for the sky glare.
    rows[11][3] = lunar ? 0.f : 1.f; // Use real lunar coverage or the analytic solar rim.
    rows[12][0] = SunCoreRate;
    rows[12][1] = supportRadius;
    rows[12][2] = lunar ? MoonGlareStrength : SunCoreWeight;
    rows[12][3] = 1.f; // Glare only. The stock client draws the discs.
    rows[46][3] = 2.f; // Use current-frame depth-aware core and tail.
    const auto tail = sunTailWeight(disc.direction[2]);
    glareConstants({}, unsigned(lunar), disc.tint, tail,
                   ringWrap(disc.direction[2], std::sin(body.angularRadius)), rows[47], rows[48]);
    for (unsigned i = 0; i < bounds.size(); ++i)
        rows[57][i] = bounds[i] * rows[0][i % 2];

    if (!sourceTaps(disc, state.inverseView, projection, width, height, supportRadius, false, rows)) return false;
    const auto artwork = lunar ? verifiedLunarAlpha(dev, cb) : HostTexture{};
    if (lunar && !artwork.view) return false;
    const HostTarget *visibility, *ring = nullptr;
    {
        std::lock_guard<std::mutex> guard(hostLock);
        visibility = hostTarget(dev, frame, lunar ? "lunar source visibility" : "solar source visibility",
                                1, 1, VK_FORMAT_R16_SFLOAT);
        if (!lunar) ring = hostTarget(dev, frame, "solar ring visibility", 1, 1, VK_FORMAT_R16_SFLOAT);
    }
    if (!visibility) return false;
    HostPass pass;
    pass.name = lunar ? "lunar visibility" : "solar visibility";
    pass.code = celestial_visibility_spv;
    pass.bytes = sizeof celestial_visibility_spv;
    pass.target = visibility;
    pass.rows = rows;
    pass.rowCount = 58;
    pass.textures[0] = {frame.depth, false, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    pass.textures[8] = {water.view};
    pass.textures[9] = {effect.view};
    if (!hostDraw(dev, cb, frame, pass)) return false;
    if (ring && sourceTaps(disc, state.inverseView, projection, width, height, SunMaskRadius, true, rows)) {
        pass.name = "solar ring";
        pass.target = ring;
        if (hostDraw(dev, cb, frame, pass)) pass.textures[5] = {ring->view};
    }
    if (!pass.textures[5].view) rows[48][3] = 0.f;

    pass.target = nullptr;
    pass.name = lunar ? "lunar glare" : "solar glare";
    pass.code = celestial_glare_spv;
    pass.bytes = sizeof celestial_glare_spv;
    // Analytic solar glare does not need the artwork sampler's contents.
    pass.textures[1] = lunar ? artwork : HostTexture{visibility->view};
    pass.textures[3] = {visibility->view};
    pass.blend = {VK_TRUE, VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD,
                  VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD, 0x7};
    if (!hostDraw(dev, cb, frame, pass)) return false;
    if (lunar) return true;

    pass.name = "solar veil";
    pass.code = celestial_veil_spv;
    pass.bytes = sizeof celestial_veil_spv;
    rows[12][2] = 0.f;
    rows[47][3] = tail * veilStrength(disc.opacity, edge, 0.f);
    return hostDraw(dev, cb, frame, pass);
}
