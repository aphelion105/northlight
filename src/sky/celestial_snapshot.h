#pragma once
#include <cstdint>

// Client sky values shared by the reader and the command stream.
namespace NorthlightCelestial {
struct BodyRecord {
    float center[3];
    uint32_t color;       // D3DCOLOR used by the actual sky billboard.
    uint32_t texture;     // Opaque client handle: never dereferenced here.
    float size, baseSize, period;
};
static_assert(sizeof(BodyRecord)==32,"Client sky record layout");
struct Snapshot {
    float dayFraction=0, skyCamera[3]={};
    BodyRecord bodies[3]={}; // sunCenter.blp, moon.blp, moon02.blp, in that order.
    // DayNight::RenderSky's zone skybox state (m_skybox/m_skyboxWeight, m_blendSkybox[3]/weight/flags). Pointers are never dereferenced.
    uint32_t skybox=0,blendSkybox[3]={};float skyboxWeight=0,blendWeight[3]={};uint32_t blendFlags[3]={};
};
} // namespace NorthlightCelestial
