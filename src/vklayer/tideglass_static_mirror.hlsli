#include "world_effects_transfer.hlsl"
// Header offsets are in words. The arena layout is explicitly shared with the CPU packer.
[[vk::binding(0, 1)]] ByteAddressBuffer reflectionBvh;
[[vk::binding(0, 2)]] ByteAddressBuffer shipModels;
static const int MirrorShipRow=96;
#include "water_mirror_trace.hlsli"
