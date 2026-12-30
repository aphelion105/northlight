// Evaluation reads only the verified set-2 and set-3 layouts. For a direct
// sampler or an unknown row keep the original position and fragment relief.
layout(set=2,binding=0) uniform sampler2D textures[];
struct StockDraw {
    mat4 xform;
    vec4 params;
    vec4 tex[3];
    uvec4 indices;
    uint flags, boneBase, rowBase, pad;
};
layout(std430,set=3,binding=0) readonly buffer StockDraws { StockDraw draws[]; };
layout(constant_id=0) const uint diffuseMask=1u;
layout(constant_id=1) const uint layers=1u;
layout(constant_id=2) const uint additiveBank=0u;
layout(constant_id=3) const uint uvRoutes=2u;
layout(constant_id=4) const uint terrain=0u;

vec4 stockVarying(uint location) {
NL_STOCK_UVS
    return vec4(0.0);
}
vec2 stockUv(uint layer) {
    uint route=(uvRoutes>>(4u*layer))&15u;
    vec4 v=stockVarying(route&7u);
    return route>=8u?v.wz:v.xy;
}
#include "stock_texture_record.h"

// NL_STOCK_HEIGHT
    if (nlOut11==0u || nlOut11>=uint(draws.length()) || nl.geometry.x<=0.0) return;
    uvec4 indices=draws[nlOut11].indices;
    uint flags=draws[nlOut11].flags;
    float h[4]=float[4](0.0,0.0,0.0,0.0);
    for (uint i=0u;i<layers;++i) {
        if ((diffuseMask&(1u<<i))==0u) continue;
        uint slot=nlStockTextureIndex(indices[i&3u],flags,i);
        if (slot==0u) return;
        h[i]=nlDisplacementHeight(textures[nonuniformEXT(slot)],stockUv(i),int(i));
    }
    float height=h[0];
    if (terrain!=0u && layers>1u) {
        uint mask=nlStockTextureIndex(indices[layers&3u],flags,layers);
        if (mask==0u) return;
        vec3 blend=clamp(textureLod(textures[nonuniformEXT(mask)],stockUv(layers),0.0).rgb,0.0,1.0);
        if (additiveBank!=0u) {
            float sum=0.0;
            height=0.0;
            for (uint i=1u;i<layers;++i) { sum+=blend[i-1u];height+=h[i]*blend[i-1u]; }
            height+=h[0]*max(0.0,1.0-sum);
        } else {
            for (uint i=1u;i<layers;++i) height=mix(height,h[i],blend[i-1u]);
        }
    } else if (layers==2u) height=mix(h[1],h[0],clamp(NL_MIX_WEIGHT,0.0,1.0));
