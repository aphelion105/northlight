// The linked renderer stages the field over many frames and shares the dry
// half of the overlay between its opaque and transparent liquid draws.
#include <algorithm>
#include <cstring>
#include <iterator>
#include "tideglass_shore_limits.h"
#include "vulkan_native_receivers.h"
#include "water_registers.hlsli"

namespace linkedShore {
using uint = unsigned;
float nlRegisters[96][4]{};
struct { float waveStrength = 1, foamStrength = 1, shoreWaves = 1; } waterQuality;
namespace FrameTime { unsigned s_curTimeMs; }
namespace GxEffects {
struct Texture {} textures[9];
struct Program {} shader;
enum class Blend { Opaque, Premultiplied };
struct Binding {
    Texture *texture = nullptr, *engine = nullptr;
    bool linear = false, stencil = false;
};
struct Pass {
    Texture* target = nullptr;
    const Program* program = nullptr;
    const float (*constants)[4] = nullptr;
    unsigned constantRows = 0, writeMask = 15;
    Binding textures[16];
    Blend blend = Blend::Opaque;
};
struct Device {
    bool copy = true, success = true;
    unsigned spreads = 0, resolves = 0, draws = 0, restored = 0;
    bool CopyDepthAndReceiverStencil(Texture*) const { return copy; }
    bool CopyDepth(Texture*) const { return true; }
    bool CopyColor(Texture*) const { return true; }
    bool Draw(const Pass& pass) {
        const auto* rows = pass.constants;
        if (pass.target) {
            assert(pass.target != pass.textures[0].texture && pass.constantRows == 2);
            if (rows[0][0] == 4 && rows[1][0] > 0) assert(pass.textures[3].texture == &textures[5]);
            spreads += rows[0][0] == 6;
            resolves += rows[0][0] == 7;
        } else {
            assert(pass.blend == Blend::Premultiplied && pass.writeMask == 7);
            assert(pass.textures[10].stencil && pass.textures[10].texture == pass.textures[11].texture);
            assert(pass.textures[7].texture == &textures[3] && pass.textures[8].texture == &textures[4]);
            const bool restore = rows[89][1] > 0;
            assert(rows[26][0] == 55 && rows[27][1] == 0.15f && rows[89][0] == (!restore && draws != 0));
            assert(rows[9][0] == 7.0f && rows[9][1] == 1 && rows[9][2] == 1);
            std::memcpy(nlRegisters, rows, sizeof(nlRegisters));
            (restore ? restored : draws) += success;
        }
        return success;
    }
};
bool ShoreTerrainMarked() { return true; }
NorthlightVulkanNativeReceivers::Table receivers;
void CopyNativeReceivers(float (*rows)[4]) { receivers.copy(rows); }
}
struct LiquidCapture { GxEffects::Texture *opaqueDepth, *background, *shoreDepth; };
constexpr int ApplyShoreSwash = 1;
const GxEffects::Program* Program(GxEffects::Device&, int) { return &GxEffects::shader; }
#include "linked_shore_contract.inc"

void build(bool complete, bool water) {
    using GxEffects::textures;
    auto& a = atlas::state;
    a = {};
    a.building = a.wet = true;
    a.staging.waterReady = water;
    a.incomplete = !complete;
    a.seeds[0] = &textures[0];
    a.seeds[1] = &textures[1];
    a.shoreScratch = &textures[2];
    a.staging.heights = &textures[3];
    a.staging.shore = &textures[4];
    a.staging.waterOnly = &textures[5];
    GxEffects::Device device;
    for (a.stage = atlas::tileCount; a.building; ++a.stage) {
        assert(a.stage < atlas::tileCount + 26 && !a.current.shore);
        assert(atlas::BuildStep(device, GxEffects::shader));
    }
    assert(a.current.shore == &textures[4] && a.current.swashReady == (complete && water));
    assert(device.spreads == (a.current.swashReady ? 5 : 0) && device.resolves == a.current.swashReady);
}

void test() {
    build(false, true);
    build(true, false);
    build(true, true);
    GxEffects::Device device;
    state.seabed = atlas::state.current;
    state.seabed.origin[0] = 55;
    state.liquid = {&GxEffects::textures[6], &GxEffects::textures[7], nullptr};
    state.depth = &GxEffects::textures[8];
    state.shoreTime = -1;
    float rows[96][4]{};
    rows[9][0] = 7;
    auto draw = [&] { DrawShoreSwash(device, state.liquid.shoreDepth, {}, rows); };
    device.copy = false;
    assert(capture(&device, true, 1) && !state.liquid.shoreDepth);
    draw();
    assert(!device.draws);
    device.copy = true;
    assert(capture(&device, true, 1) && state.liquid.shoreDepth == state.liquid.opaqueDepth);
    const uint wrapped = GxEffects::receivers.mark(0xa0, 3);
    for (unsigned disabled = 0; disabled < 2; ++disabled) {
        waterQuality.shoreWaves = disabled == 0 ? 0.0f : 1.0f;
        waterQuality.waveStrength = disabled == 1 ? 0.0001f : 1.0f;
        // Simulate a live toggle after the receiver was captured.
        draw();
        DrawShoreSwash(device, state.depth, {}, rows, true);
        assert(!device.draws && !device.restored && !state.shoreDryDrawn);
        assert(capture(&device, true, 1) && !state.liquid.shoreDepth);
        state.shoreReceivers = true;
        assert(capture(&device, false, 1) && !state.liquid.shoreDepth);
        state.shoreReceivers = false;
        waterQuality.shoreWaves = waterQuality.waveStrength = 1.0f;
        assert(capture(&device, true, 1) && state.liquid.shoreDepth == state.liquid.opaqueDepth);
    }
    DrawShoreSwash(device, state.depth, {}, rows, true);
    assert(device.restored == 1 && !state.shoreDryDrawn);
    rows[9][0] = 8;
    device.success = false;
    draw();
    assert(!state.shoreDryDrawn);
    device.success = true;
    draw();
    assert(state.shoreDryDrawn && !rows[26][0]);
    DrawShoreSwash(device, state.depth, {}, rows, true);
    assert(device.restored == 2 && state.shoreDryDrawn);
    assert(capture(&device, false, 2) && !state.liquid.shoreDepth);
    state.shoreReceivers = true;
    assert(capture(&device, false, 2) && state.liquid.shoreDepth == state.depth);
    draw();
    assert(device.draws == 2 && ShoreTerrain(0x80) && ShoreTerrain(0xa0) && ShoreTerrain(wrapped));
    for (uint tag : {0, 1, 2, 3, 0x13, 0x30, 0x40, 0x60, 0xa2}) assert(!ShoreTerrain(tag));
    assert(ShoreExcludesPuddles(0, 1, 0, 0, 1) && ShoreExcludesPuddles(0, 0, 1, 0, 1));
    assert(ShoreExcludesPuddles(0, 0, 0, 1, .5f) && !ShoreExcludesPuddles(0, 0, 0, 0, 1));
    assert(!ShoreExcludesPuddles(.5f, 1, 1, 1, 1) && !ShoreExcludesPuddles(0, 1, 1, 1, 0));
}
}
