#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "../src/vklayer/frame_state.h"
#include "../src/sky/forever_atmosphere.h"
#include "../src/sky/celestial_time_warp.h"

// Supplies the game camera for the offscreen test. Draw rows use the real descriptor path.
namespace nlvk {
// Hold the post at a resolvable size while crossing the map edges. Only
// change the consumer matrices, after ordinary visibility has been drawn.
inline void contactFixtureCoverage(float (*rows)[4],bool primary){
    const auto* value=std::getenv("NORTHLIGHT_TEST_CONTACT_COVERAGE");
    float nearX=0,farX=0;
    if(!value||std::sscanf(value,"%f,%f",&nearX,&farX)!=2)return;
    if(primary){
        std::memset(rows[7],0,8*sizeof rows[0]);
        rows[10][0]=nearX;rows[10][2]=.5f;
        rows[14][0]=farX;rows[14][2]=farX<0?2.f:.5f;
    }else{
        std::memset(rows[7],0,3*sizeof rows[0]);
        std::memset(rows[34],0,3*sizeof rows[0]);
        rows[7][3]=nearX;rows[9][3]=.5f;
        rows[34][3]=farX;rows[36][3]=.5f;
        rows[39][0]=farX<0?0.f:1.f;
    }
}

inline void applyGpuFixture(FrameState& frame) {
    const char* pose = std::getenv("NORTHLIGHT_TEST_HAZE_SCENE");
    if (!pose) return;

    // As in the game: the outdoor fog state is off while the camera is submerged.
    frame.submergedOutdoors = std::getenv("NORTHLIGHT_TEST_CLIENT_RAIN") != nullptr;
    frame.camera = std::strcmp(pose, "no-camera") != 0;
    frame.source = FrameState::Source::Stack;
    frame.sky = std::strcmp(pose, "no-sky") != 0;
    frame.dayFraction = std::strcmp(pose, "haze-solar") == 0 ? .82f : (std::strcmp(pose, "night-day") == 0 ? .5f : 0.f);
    const char* cloud=std::getenv("NORTHLIGHT_TEST_SKYCLOUD_SOURCE");
    if(cloud||std::strncmp(pose,"sky-clouds",10)==0){
        frame.dayFraction=.5f;frame.direct[0]=.8f;frame.direct[1]=.7f;frame.direct[2]=.6f;
        if(!cloud||std::strcmp(cloud,"missing")!=0){
            frame.cloudBands.valid=true;
            frame.cloudBands.density=.55f;
            const bool red=cloud&&std::strcmp(cloud,"red")==0;
            const float blue[]{.16f,.3f,.6f},warm[]{.6f,.3f,.16f};
            std::copy_n(red?warm:blue,3,frame.cloudBands.lit);
            std::copy_n(red?warm:blue,3,frame.cloudBands.shade);
            std::copy_n(red?warm:blue,3,frame.cloudBands.sun);
            if(!cloud||std::strcmp(cloud,"stale")!=0){
                frame.cloudWeather.frameSerial=1;
                frame.cloudWeather.worldFrame=1;
                frame.cloudWeather.updateTick=1;
            }
            if(cloud&&std::strcmp(cloud,"rain")==0){
                frame.cloudWeather.kind=NorthlightWeather::Kind::Rain;
                frame.cloudWeather.rawIntensity=.85f;frame.cloudWeather.intensity=.8f;
                frame.storm=.5f;
            }
        }
    }
    frame.ambient[0] = .25f; frame.ambient[1] = .35f; frame.ambient[2] = .7f;
    if (std::strncmp(pose, "static-sun", 10) == 0) {
        frame.dayFraction = .5f;
        frame.lightDirection[0] = -.6f;
        frame.lightDirection[2] = .8f;
        frame.direct[0] = frame.direct[1] = frame.direct[2] = .8f;
    }
    if (std::strcmp(pose, "tideglass-sun") == 0) {
        // Low ahead of the camera, so the pools mirror it.
        frame.dayFraction = .5f;
        frame.lightDirection[0] = .92f;
        frame.lightDirection[2] = .39f;
        frame.direct[0] = frame.direct[1] = frame.direct[2] = .8f;
    }
    if (std::strcmp(pose, "local-probe-gi") == 0) {
        frame.dayFraction = .84878f; // Both Forever discs below the horizon.
        frame.lightDirection[0] = .8f;
        frame.lightDirection[2] = .6f;
        frame.direct[0] = .8f;
        frame.direct[1] = .3f;
        frame.direct[2] = .15f;
    }
    // One frame's sun, as the exe sets it per recording (NORTHLIGHT_TEST_SUN_STEP).
    if (const char* sun = std::getenv("NORTHLIGHT_TEST_SUN_DIRECTION"))
        std::sscanf(sun, "%f,%f,%f", &frame.lightDirection[0], &frame.lightDirection[1], &frame.lightDirection[2]);
    if (const char* df = std::getenv("NORTHLIGHT_TEST_DAY_FRACTION")) frame.dayFraction = float(std::atof(df));
    frame.outdoorFog = !frame.submergedOutdoors && std::strcmp(pose, "indoors") != 0;
    std::strcpy(frame.map, "Kalimdor");
    if (const char* map = std::getenv("NORTHLIGHT_TEST_CAMERA_MAP")) std::snprintf(frame.map, sizeof frame.map, "%s", map);
    if (const char* at = std::getenv("NORTHLIGHT_TEST_CAMERA_POSITION"))
        std::sscanf(at, "%f,%f,%f", &frame.position[0], &frame.position[1], &frame.position[2]);

    // Face along world X. Roll exchanges screen elevation for screen azimuth.
    const bool rolled = std::strcmp(pose, "roll") == 0;
    const float right[3] = {0, rolled ? 0.f : 1.f, rolled ? 1.f : 0.f};
    const float up[3] = {0, rolled ? -1.f : 0.f, rolled ? 0.f : 1.f};
    std::memset(frame.inverseView, 0, sizeof frame.inverseView);
    std::memcpy(frame.inverseView, right, sizeof right);
    std::memcpy(frame.inverseView + 4, up, sizeof up);
    frame.inverseView[8] = frame.inverseView[15] = 1.f;
    std::memcpy(frame.inverseView + 12, frame.position, sizeof frame.position);
    const bool lunar = std::strncmp(pose, "lunar-", 6) == 0;
    if (lunar || std::strncmp(pose, "solar-", 6) == 0) {
        frame.dayFraction = lunar ? 0.f : .5f;
        const auto orbit = NorthlightCelestialOrbit::evaluateNative(frame.dayFraction);
        const auto& body = lunar ? orbit.moon.direction : orbit.sun.direction;
        const float h = std::hypot(body[0], body[1]);
        const float side[3] = {-body[1] / h, body[0] / h, 0.f};
        const float vertical[3] = {-body[2] * side[1], body[2] * side[0], h};
        // Aim the source at the edge of the clear sky, or behind the centre box.
        const float y = std::strstr(pose, "-occluded") ? .50f : (lunar ? .17f : .226f);
        const float pitch = std::atan((1.f - 2.f * y) / 1.96f);
        for (unsigned i = 0; i < 3; ++i) {
            frame.inverseView[i] = side[i];
            frame.inverseView[4 + i] = body[i] * std::sin(pitch) + vertical[i] * std::cos(pitch);
            frame.inverseView[8 + i] = body[i] * std::cos(pitch) - vertical[i] * std::sin(pitch);
        }
    }
}

// NORTHLIGHT_TEST_WORLD_READY: 1 = a verified world (no bounce), 0 = none (D3D9's .12 bounce); unset = the real result.
inline bool fixtureNoVerifiedWorld(bool real) {
    const char* ready = std::getenv("NORTHLIGHT_TEST_WORLD_READY");
    if (!ready || !*ready) return real;
    return std::atoi(ready) == 0;
}

inline NorthlightForever::Frame gpuAtmosphere(const char* pose) {
    NorthlightForever::Frame profile;
    if (std::strcmp(pose, "no-profile") == 0 || std::strcmp(pose, "regional-no-profile") == 0) return profile;
    profile.valid = true;
    auto& layer = profile.layer[0];
    layer.flag[3] = 1.f;
    layer.p[0] = 8.f;
    layer.p[1] = 35.f;
    layer.color[1][0] = .15f;
    layer.color[1][1] = .35f;
    layer.color[1][2] = .7f;
    if (std::strcmp(pose, "night-ridge") == 0) {
        profile.skyValid = true;
        std::fill_n(profile.sky.color[2], 3, .25f);
        layer.p[1] = .01f;
    }
    if (std::strncmp(pose, "catalogue-fog", 13) == 0) layer.p[1] = 18.f;
    // Dense below the camera and thinning above it, so fog depends on the screen row.
    if (std::strcmp(pose, "spell-fog-height") == 0) {
        layer.p[3] = 100.f;
        layer.p[5] = 0.f;
    }
    if (std::strcmp(pose, "static-sun-fog") == 0) {
        layer.p[1] = .65f;
        // Hold extinction constant while the test changes the light source.
        // An enabled night multiplier of zero removes the entire moon volume.
        layer.p[2] = 1.f;
        layer.flag[0] = 1.f;
        layer.color[2][0] = .02f;
        layer.color[2][1] = .03f;
        layer.color[2][2] = .04f;
    }
    if (std::strncmp(pose, "noise", 5) == 0) {
        layer.p[1] = .7f;
        layer.flag[2] = 1.f;
        layer.p[11] = 3.f;
        layer.p[12] = -2.f;
        layer.p[14] = -2.f;
        layer.p[20] = .55f;
        layer.p[21] = .13f;
        layer.p[22] = .7f;
        layer.p[23] = .3f;
        std::copy_n(layer.color[1], 3, layer.color[3]);
    }
    if (std::strcmp(pose, "terrain") == 0 || std::strcmp(pose, "noise-terrain") == 0) {
        layer.flag[1] = 1.f;
        layer.p[3] = 8.f;
        layer.p[5] = 5.f;
    }
    return profile;
}

inline std::shared_ptr<const NorthlightRegionalFog::Field> gpuAtmosphereTerrain(const char* pose) {
    using namespace NorthlightRegionalFog;
    const bool regional = std::strcmp(pose, "regional") == 0 || std::strcmp(pose, "rain-regional") == 0 || std::strcmp(pose, "regional-no-profile") == 0;
    const bool horizon = std::strcmp(pose, "haze-edge") == 0;
    const bool clouds = std::strncmp(pose, "rain-clouds", 11) == 0;
    const bool lamps = std::strcmp(pose, "catalogue-fog") == 0 || std::strcmp(pose, "catalogue-fog-regional") == 0;
    if (!lamps && !regional && !horizon && !clouds && std::strcmp(pose, "terrain") != 0 && std::strcmp(pose, "noise-terrain") != 0) return {};
    auto field = std::make_shared<Field>();
    field->originX = field->originY = -float(N / 2) * Spacing;
    for (unsigned y = 0; y < N; ++y)
        for (unsigned x = 0; x < N; ++x)
            field->texels[y * N + x] = lamps ? Texel{-6.f,.16f,0.f,12.f} : regional ? Texel{-2.f,.018f,0.f,32.f}
                : Texel{clouds ? -2.f : (horizon || y < N / 2 ? -80.f : 0.f),0.f,0.f,1.f};
    // Goldshire: the camera orbits across an untagged cell beside the inn.
    // The distant ground in front of it still supports drifting banks.
    if (std::strcmp(pose, "rain-clouds-edge") == 0)
        field->texels[(N / 2) * N + N / 2].height = 0.f;
    field->groundCells = N * N;
    return field;
}

inline float gpuAtmosphereSeconds(const char* pose) {
    return std::strcmp(pose, "noise-later") == 0 ? 12.f : 0.f;
}
}
