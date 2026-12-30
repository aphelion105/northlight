// Only for positively identified emissive sources, in linear scene units.
// Lift a white-hot core to three times diffuse white. Never multiply an
// already overbright source again. Attenuation and opacity stay with the host.
#ifdef NORTHLIGHT_GLSL
#define float3 vec3
#endif
float3 hdrEmitterExcess(float3 linearRgb){
    float peak=max(linearRgb.r,max(linearRgb.g,linearRgb.b));
    return linearRgb*(2.0*smoothstep(.5,1.0,peak)/max(1.0,peak));
}
// Complete source radiance is distinct from the excess used when
// the game has already composited the bounded source into the scene.
float3 hdrEmitterRadiance(float3 linearRgb){
    return linearRgb+hdrEmitterExcess(linearRgb);
}
// TalkToMe materials use the native encoded colour and preserve opacity.
// Only the halo is additive. The grey body retains its highlight shoulder.
float3 questMarkerColour(float3 encoded,float tone){
    if(tone==2.0){
        float3 gray=clamp(encoded,0.0,1.0);
        return .70*gray/(gray+.018);
    }
    return tone==3.0?4.0*encoded:encoded;
}
// Both Vulkan hosts keep encoded art between effects. Accumulate light
// in the linear domain, applying foreground transmission exactly once.
float3 hdrCompositeEmission(float3 encodedScene,float3 radiance,float transmission){
    return hdrEncode(hdrDecode(encodedScene)*transmission+radiance);
}
#ifdef NORTHLIGHT_GLSL
#undef float3
#endif
