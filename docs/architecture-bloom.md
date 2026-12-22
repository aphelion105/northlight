All wide bloom paths share `shaders/wide_bloom.hlsl` and the target sizes
and register layout in `src/core/wide_bloom_layout.h`. The HDR paths extract
linear highlights. The stock Vulkan layer uses the SDR bright transfer and
white ceiling. Both extract highlights before reducing each axis by up to 16.
The reduced texture stores a normalized Gaussian blur. The output shader
reconstructs the halo at each screen pixel with a cubic B-spline, then adds it
to the scene before grading. D3D9, D3D11 and both Vulkan paths
pass the actual reduced dimensions in `c2.zw` only after a successful wide
resolve. Compact bloom, including fallback after an allocation or draw failure,
uses zero dimensions and a single linear sample.

The engine uses a floating-point encoded colour target when the Vulkan
device supports HDR scene headroom. After opaque geometry, the world depth
range bounds the native colour to the D3D9 scene range before Northlight's
lighting passes. The sky and horizon keep their floating-point colour.
Transparent world M2 passes use a shared
UNORM colour layer and the existing scene depth. Vulkan applies the original
blend modes in that layer, tracks transmission in alpha and restores the
underlying HDR contribution in linear light. The presentation pass can also convert
an SDR image to scRGB when the frame has no captured HDR world.

[Client interface](../src/proxy/native_client.h) ·
[wowdecomp integration](../scripts/integrations/wowdecomp/northlight-x64.patch)