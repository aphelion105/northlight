#version 450
#extension GL_GOOGLE_include_directive : require
#define NORTHLIGHT_LAYER_RELIEF
#define NORTHLIGHT_MATERIAL_GLSL
#include "material_highlights.hlsli"
vec3 nlLayerNormal;
#include "LayerMaterialRelief.glsl"

// MaterialFrame::weather also serves the legacy Terrain3:18 variant.
// A zeroed row is safe until the secondary belongs to a verified world pass.
layout(std140,set=4,binding=0) uniform StockMaterialFrame {
    vec4 weather;
    MaterialRelief materials[4];
    vec4 axes[3];
    vec4 worldEye;
    vec4 light;
    vec4 radiance;
    vec4 finish;
    vec4 lamp;
    vec4 lampColor;
    vec4 leafLight;
    vec4 leafColor;
    uvec4 canopy[512];
} frame;
#include "LayerMaterialCanopy.glsl"

vec3 stockHighlight(ReliefFragment surface, bool terrain) {
    mat3 toWorld = mat3(frame.axes[0].xyz,frame.axes[1].xyz,frame.axes[2].xyz);
    vec3 p = toWorld * surface.position;
    vec3 eye = -normalize(p);
    vec3 normal = toWorld * surface.normal;
    vec3 detail = toWorld * nlLayerNormal;
    vec3 light = frame.light.xyz;
    float z = surface.position.z;
    float farZ = frame.radiance.w;
    float gain = frame.light.w;
    float lobe = 0.0;
    if (gain > 0.0 && z < farZ)
        lobe = surfaceWeatherPositiveLobe(eye,normal,detail,light,z,farZ,terrain,frame.finish.x,frame.finish.y,frame.finish.z);
    if (gain < 0.0 && terrain && z < farZ)
        lobe = surfaceMoonLobe(eye,normal,detail,light,z,farZ,frame.worldEye.xy+p.xy,frame.worldEye.w);
    vec3 shine = frame.radiance.rgb * (abs(gain)*lobe);
    // Terrain3:18 keeps the submit-verified weather sheen even on maps
    // without an authored celestial lobe. The native combiner applies
    // its own layer weight, visibility and fog after this sample.
    if (terrain && frame.weather.y>0.0 && z<112.0) {
        float snow = frame.weather.x==2.0 ? 1.0 : 0.0;
        float wet = surfaceWeatherPositiveLobe(-normalize(surface.position),surface.normal,nlLayerNormal,
            nl.light.xyz,z,112.0,true,1.0,0.0,snow);
        shine = max(shine,surfaceWeatherTint(frame.weather.y,snow)*wet);
    }
    vec3 toLamp = frame.lamp.xyz-p;
    float d2 = dot(toLamp,toLamp);
    float radius = frame.lamp.w;
    if (radius>0.0 && d2>1e-8 && d2<radius*radius) {
        float fade = 1.0-sqrt(d2)/radius;
        float gleam = surfaceLampLobe(z,nl.bump.y,eye,detail,toLamp*inversesqrt(d2),frame.lampColor.w<0.0);
        shine += frame.lampColor.rgb * (gleam*fade*fade*abs(frame.lampColor.w)*frame.finish.w);
    }
    return shine;
}

// The linker supplies the loaded sampler pointer and the original UV from
// either branch of the client's translated sample routine. Keep stock alpha.
vec4 nlStockSurface(uint layer,vec2 uv,sampler2D source,const uint kind,const uint mask,const uint slot) {
    nl = frame.materials[kind];
    bool diffuse = (mask & (1u<<layer)) != 0u;
    if (!diffuse || nl.viewport.z == 0.0) return texture(source,uv);
    bool leaf = false;
#ifdef NORTHLIGHT_MODEL_RELIEF
    if (layer==0u && slot<65536u && (nl.shadow.z>0.0 || frame.leafLight.w>0.0 || frame.leafColor.w>0.0)) {
        uint tags = frame.canopy[slot>>7u][(slot>>5u)&3u];
        leaf = (tags & (1u<<(slot&31u))) != 0u;
    }
#endif
    ReliefFragment surface = nlPrepare();
    nlLayerNormal = surface.normal;
    vec4 colour = nlSurface(source,uv,int(layer),surface);
    if (!(surface.position.z > 0.0 && dot(surface.normal,surface.normal)>0.5)) return colour;
    if (leaf) colour.rgb = nlCanopy(colour,surface.position,surface.dx,surface.dy);
    if (kind<=1u && (frame.light.w!=0.0 || frame.lamp.w>0.0 || (kind==0u && frame.weather.y>0.0))) {
        vec3 highlight = stockHighlight(surface,kind==0u);
        if (any(greaterThan(highlight,vec3(0.0)))) colour.rgb = hdrEncode(hdrDecode(colour.rgb)+highlight);
    }
    return colour;
}

layout(set=0,binding=0) uniform sampler2D diffuseTexture;
layout(location=0) out vec4 result;
void main() { result=nlStockSurface(0u,gl_FragCoord.xy,diffuseTexture,0u,1u,0u); }
