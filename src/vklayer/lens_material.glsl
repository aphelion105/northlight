// Packed immutable R8 material. Frost clamps at the edge, storm noise repeats.
layout(std430,set=0,binding=17) readonly buffer WeatherArt {uint words[];} art;
float weatherByte(int offset){
    return float((art.words[offset>>2]>>uint((offset&3)*8))&255u)*(1.0/255.0);
}
float weatherBilinear(vec2 p,bool noise){
    ivec2 at=ivec2(floor(p)),next=at+1;
    vec2 f=fract(p);
    if(noise){at=at&ivec2(127);next=next&ivec2(127);}
    else{at=clamp(at,ivec2(0),ivec2(1023,575));next=clamp(next,ivec2(0),ivec2(1023,575));}
    int stride=noise?128:1024,offset=noise?1024*576:0;
    int a=offset+at.y*stride,b=offset+next.y*stride;
    return mix(mix(weatherByte(a+at.x),weatherByte(a+next.x),f.x),
               mix(weatherByte(b+at.x),weatherByte(b+next.x),f.x),f.y);
}
// The snow atlas follows the R8 frost and noise planes. Tile UVs are
// already inset in the shared shader, so no fetch can cross a cell edge.
float snowSample(vec2 uv) {
    vec2 p=uv*512.0-.5;
    ivec2 at=clamp(ivec2(floor(p)),ivec2(0),ivec2(510));
    vec2 f=fract(p);
    int a=1024*576+128*128+at.y*512+at.x;
    return mix(mix(weatherByte(a),weatherByte(a+1),f.x),
               mix(weatherByte(a+512),weatherByte(a+513),f.x),f.y);
}
float coatingSample(vec2 p){return weatherBilinear(p-.5,true);}
#define float2 vec2
#define float3 vec3
#define float4 vec4
#define frac fract
#define lerp mix
#define rsqrt inversesqrt
#define saturate(x) clamp(x,0.0,1.0)
#include "lens_coatings.hlsli"
