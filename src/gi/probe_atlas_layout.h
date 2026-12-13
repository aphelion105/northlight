#pragma once
#include "world_probe_cache.h"
#include "probe_local_visibility.h"

namespace NorthlightGI {
// Texel sizes of the probe atlas textures for grid atlas edge `n` and `layers` cascades. Shared by the
// D3D9 atlas and the Vulkan layer so both upload the same shapes.
inline constexpr unsigned ProbeAtlasChannels=5;
inline unsigned probeChannelHeight(unsigned n,unsigned channel,unsigned layers){return (channel==3?n*6:n)*layers;}
struct ProbeAtlasSize {unsigned width,height;};
// RGBA32F coefficient and metadata channels.
inline ProbeAtlasSize probeChannelSize(unsigned n,unsigned channel,unsigned layers){return {n*n,probeChannelHeight(n,channel,layers)};}
// RGBA32F previous-blend atlas.
inline ProbeAtlasSize probePreviousSize(unsigned n,unsigned layers){return {n*n*3,n*layers};}
}
