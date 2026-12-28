// Draw after the native opaque world, before AO's scene copy and the extension
// world/fog composite, so atmosphere layers over the disc; always before UI.
// Core blend SRCALPHA/ONE (added to the sky, like the native billboard under the sky dome); glare (and veil) blend INVDESTCOLOR/ONE:
// a screen blend of 1-exp(-glow), so the glow never clips to a plateau.
// CelestialVeilPS draws later (after the world composite and water, before UI).
// Samples only clear world-depth pixels; native
// opaque geometry and visible water occlude the celestial surface.
sampler2D DiscDepth : register(s0);
sampler2D DiscTexture : register(s1);
sampler2D DiscWater : register(s2);
sampler2D SolarCoverage : register(s3); // current frame, one texel shared by glare and veil
sampler2D DiscTerrain : register(s4); // viewer-ray coverage of already loaded terrain
sampler2D DiscSkyLayers : register(s6); // RGB: attenuated background; A: cloud transmission
float4 DiscSkyComposition : register(c49); // enabled, surface emission, surface opacity, replacement sky
float4 DiscSurfaceTint : register(c50);
float4 SkyGradient[6] : register(c51);
float4 DiscTerrainPolicy : register(c46); // ready, mask extent in body radii, body texture LOD, glare mode (0 late tail, 1 sky-phase compact core, 2 late full glare in a skybox frame)
float4 DiscImage : register(c0); // inv fullWidth/Height, world depthMin, inverse depthRange
float4 DiscProjection : register(c1); // signed X,Y,Zsign, waterReady
row_major float4x4 DiscInverseView : register(c2);
float4 DiscDirection : register(c6); // directionXYZ, tangent angular radius
float4 DiscRight : register(c7);
float4 DiscUp : register(c8);
float4 DiscColor : register(c9); // original encoded texture tint RGB, opacity*horizonfade
float4 DiscPolicy : register(c10); // output: 0 SDR, 1 sRGB-write, 2/3 HDR sun/moon, 4/5 HDR residual; near,far, occlusion
float4 DiscRepair : register(c11); // early raw depth, repair enabled, D24 tolerance, analytic sun alpha
float4 DiscEmission : register(c12); // disc: core gain; glare: hot-core rate; glare radius in disc radii, glare core weight, glare pass
float4 DiscSourceUV[32] : register(c13); // scene UV and terrain UV for sunlight, scene UV for clouds
float4 DiscGlowHue : register(c47); // glow hue RGB (zone/time sun glow colour); disc: hue mix, glare: tail weight
float4 DiscGlowCore : register(c48); // hot-core colour RGB
// Solar emission must retain HDR headroom through daytime -2 EV adaptation
// and atmospheric transmission; the lunar scale and SDR appearance stay fixed.
static const float SunHdrScale=32;
// Preserve texture contrast while giving the lunar surface headroom for bloom.
static const float MoonHdrScale=8;
float3 discRay(float2 uv){
    float2 ndc=(uv-.5*DiscImage.xy)*float2(2,-2)+float2(-1,1);
    float3 view=float3(ndc/DiscProjection.xy,DiscProjection.z);
    return view.x*DiscInverseView[0].xyz+view.y*DiscInverseView[1].xyz+view.z*DiscInverseView[2].xyz;
}
float terrainVisibility(float3 ray){
    if(DiscTerrainPolicy.x<.5)return 1;
    float forward=dot(ray,DiscDirection.xyz);
    if(forward<=0)return 1;
    float2 local=float2(dot(ray,DiscRight.xyz),-dot(ray,DiscUp.xyz))/(forward*DiscDirection.w*DiscTerrainPolicy.y);
    if(max(abs(local.x),abs(local.y))>1)return 1;
    return 1-saturate(tex2Dlod(DiscTerrain,float4(local*.5+.5,0,0)).r);
}
// Glare profile in disc radii. Solar: core, middle glow, atmospheric tail and
// a broad term that carries the glow to ~20R; all decay monotonically and the
// edge fades them to zero at the support. Lunar: exponential skirt from the rim.
// Glare "optical depth" x in disc radii (the output is 1-exp(-x), so no
// plateau or clipping rim). Solar: a small hot core (weight c12.z, rate c12.x,
// ~1-1.5R) plus a long soft tail (weight c47.w) to the 20R support. Lunar: the
// M1 skirt .35*2^(-1.11(r-1)) times c12.z. The edge fades both to 0 at the support.
// The compact core uses per-pixel depth.
#include "celestial_glare_profile.hlsli"
// Evaluate the source once, independently of the size of the glare rectangle.
float4 SolarVisibilityPS(float2 uv:TEXCOORD0):COLOR0 {
    float visible=0;
    [loop]for(int i=0;i<SolarSamples;++i){
        float4 tap=DiscSourceUV[i];
        float raw=tex2Dlod(DiscDepth,float4(tap.xy,0,0)).r;
        float open=solarTapVisibility(tap.xy,raw);
        if(DiscTerrainPolicy.x>.5)
            open*=1-saturate(tex2Dlod(DiscTerrain,float4(tap.zw,0,0)).r);
#ifdef NORTHLIGHT_SOLAR_WATER_MASK
        if(tex2Dlod(DiscWater,float4(tap.xy,0,0)).r>0)open=0;
#else
        if(DiscProjection.w>.5){
            float2 water=tex2Dlod(DiscWater,float4(tap.xy,0,0)).rg;
            if(water.x>DiscPolicy.y&&water.x<=DiscPolicy.z&&water.y>.003)open=0;
        }
#endif
        visible+=open;
    }
    return solarVisibility(visible).xxxx;
}
float glareProfile(float radius){
    // Mode 2 is late solar glare. Early sky draws precede world depth.
    float visible=DiscEmission.w>1.5?tex2Dlod(SolarCoverage,float4(.5,.5,0,0)).r:1;
    return visible*celestialGlare(radius,DiscRepair.w>.5,DiscEmission,DiscGlowHue.w);
}
// Tinted by the glow hue; inside the hot core it goes to the core colour, so a
// saturated sunset hue turns warm white instead of a red core. Mirrors
// NorthlightSunHue::glowColour (lerp(sun,core,smoothstep(inner))) with inner the
// core's own falloff; the hue mix with today's tint is folded in on the CPU.
float3 glowColor(float radius){
    return saturate(lerp(DiscGlowHue.rgb,DiscGlowCore.rgb,smoothstep(0,1,exp2(-DiscEmission.x*radius*radius))));
}
// Soft shoulder: 1-exp(-x*colour), written for the INVDESTCOLOR/ONE screen
// blend: dst' = 1-(1-dst)*exp(-x*colour). Monotonic and smooth; never clips.
float3 glowShoulder(float x,float3 color){return 1-exp2(-1.442695*x*color);}
float3 discDecode(float3 color){return color<=.04045?color/12.92:pow((color+.055)/1.055,2.4);}
float3 outputColor(float3 encoded){
    // Texture sampling is raw (sRGB sampler OFF). The current renderer normally
    // writes encoded framebuffer values directly; if caller enables SRGBWRITE,
    // explicitly decode exactly once before the hardware encoder.
    float3 linearColor=encoded<=.04045?encoded/12.92:pow((encoded+.055)/1.055,2.4);
    return DiscPolicy.x>1.5?encoded:DiscPolicy.x>.5?linearColor:encoded;
}
float4 MoonSkyboxTransmissionPS(float2 uv:TEXCOORD0):COLOR0 {
    float transmission=0;
    [loop]for(int i=0;i<32;++i)
        transmission+=saturate(tex2Dlod(DiscSkyLayers,float4(DiscSourceUV[i].xy,0,0)).a);
    return (transmission*(1./32)).xxxx;
}
float3 skyGradient(float h){
    float3 sky=lerp(SkyGradient[5].rgb,SkyGradient[4].rgb,saturate((h+.1)*10));
    sky=lerp(sky,SkyGradient[3].rgb,saturate(h/.087156));
    sky=lerp(sky,SkyGradient[2].rgb,saturate((h-.087156)/.171663));
    sky=lerp(sky,SkyGradient[1].rgb,saturate((h-.258819)/.241181));
    return lerp(sky,SkyGradient[0].rgb,saturate((h-.5)/.366025));
}
float4 CelestialDiscPS(float2 uv:TEXCOORD0):COLOR0 {
    float2 dimensions=floor(1/DiscImage.xy+.5);
    float2 depthUV=(clamp(floor(uv*dimensions),0,dimensions-1)+.5)*DiscImage.xy;
    float rawDepth=tex2Dlod(DiscDepth,float4(depthUV,0,0)).r;
    float depth=saturate((rawDepth-DiscImage.z)*DiscImage.w);
    clip((1-DiscRepair.y)+DiscRepair.y*(rawDepth-DiscRepair.x+DiscRepair.z));
    // One normalized 24-bit depth quantization step. Do not draw over nearby
    // roofs, terrain silhouettes or actors merely because sky color is similar.
    // Strict depth occlusion, like the native billboard: every surface in the
    // depth buffer, fogged or not, hides the disc. (A fog-based exception was
    // tried in 0.3.25 and drew the moon over distant fogged trees.)
    if(DiscPolicy.w>.5&&rawDepth<1.0-1.0/16777216.0)return 0;
    if(DiscPolicy.w>.5&&DiscProjection.w>.5){float2 water=tex2Dlod(DiscWater,float4(depthUV,0,0)).rg;
        if(water.x>DiscPolicy.y&&water.x<=DiscPolicy.z&&water.y>.003)return 0;}
    float3 ray=discRay(uv);
    float terrainVisible=terrainVisibility(ray);
    // Apply to the ORIGINAL sky-phase draw too: a late-only mask cannot erase
    // a disc already painted over a fogged/WDL silhouette without native depth.
    if(DiscPolicy.w<.5)clip(terrainVisible-.99999);
    clip(terrainVisible-.001);
    float forward=dot(ray,DiscDirection.xyz);clip(forward-.000001);
    float2 local=float2(dot(ray,DiscRight.xyz),-dot(ray,DiscUp.xyz))/(forward*DiscDirection.w);
    float4 texel=tex2Dlod(DiscTexture,float4(local*.5+.5,0,DiscTerrainPolicy.z)); // LOD from the disc size (c46.z)
    // suncenter.blp has only 16 alpha levels. Its magnified rim and the
    // complementary glare mask showed those steps as sharp concentric edges.
    // r43: a soft edge (opaque core ~0.44 radius) that fades continuously to 1,
    // so the glare washes the disc out when facing the sun.
    // The moon retains its authored silhouette and surface detail.
    if(DiscRepair.w>.5){float a=saturate((1-length(local))/.56);texel.a=a*a*(3-2*a);}
    // The sky-phase disc draws its full soft rim without writing depth, so
    // later cloud layers blend over it without a late surface repaint.
    float3 encoded;float alpha;
    if(DiscEmission.w>.5){
        float radius=length(local);
        clip(DiscEmission.y-radius);
        // The output pixel already passed its own strict depth test above.
        // The late atmospheric tail carries no compact white colour core.
        encoded=DiscTerrainPolicy.w>.5?glowColor(radius):DiscGlowHue.rgb;
        alpha=saturate(DiscColor.w)*glareProfile(radius);
        // Preserve lunar craters/tint; solar glare also fills its center. Only where the disc is drawn: under the
        // horizon fade below the disc leaves its place, and a full hole showed as a dark disc in the glare.
        if(DiscRepair.w<.5)alpha*=1-texel.a*saturate(30*ray.z/forward);
    }else{
    clip(1-max(abs(local.x),abs(local.y)));
    // Explicit LOD is valid after divergent silhouette/depth branches; the CPU
    // picks it from the disc's size on screen (assets are decoded at <=512 pixels).
    // Limit brightness before tinting so bright cores retain the regional hue.
    encoded=saturate(texel.rgb*DiscEmission.x)*lerp(saturate(DiscColor.rgb),DiscGlowCore.rgb,.5*DiscGlowHue.w);
    float3 nativeSurface=encoded;
    bool moon=abs(DiscPolicy.x-3)<.5||DiscPolicy.x>4.5;
    // The linear solar core owns HDR emission. The half-strength tint mix is
    // the SDR surface look; decoding it here squared the loss of headroom.
    if(DiscPolicy.x>1.5)encoded=discDecode(texel.rgb)*DiscEmission.x*discDecode(lerp(saturate(DiscColor.rgb),DiscGlowCore.rgb,(moon?.5:1)*DiscGlowHue.w))*(moon?MoonHdrScale:SunHdrScale);
    if(DiscPolicy.x>3.5)encoded=max(encoded-discDecode(nativeSurface),0);
    alpha=texel.a*saturate(DiscColor.w);
    // The native billboard's horizon fade (DNPlanet::ClipGeometry): on its plane 12 away, opaque from 0.4 over the
    // camera's height down to 0 there (1.9 deg), nothing below.
    alpha*=saturate(30*ray.z/forward);
    }
    alpha*=terrainVisible;
    // In the early sky pass an invisible quad pixel must not write sky depth.
    if(DiscSkyComposition.x<.5)clip(alpha-.001);
    // The authored shoulder produces encoded SDR colour. Decode its RESULT
    // once for additive HDR; decoding the tint before the nonlinear shoulder
    // lifts faint broad tails by up to 12.92x. Only the disc owns HDR headroom.
    if(DiscEmission.w>.5){encoded=glowShoulder(alpha,encoded);if(DiscPolicy.x>1.5)encoded=discDecode(encoded);}
    if(DiscSkyComposition.x>.5&&DiscEmission.w>.5){
        float4 layers=tex2Dlod(DiscSkyLayers,float4(depthUV,0,0));
        float surfaceAlpha=texel.a*saturate(DiscSkyComposition.z)*saturate(30*ray.z/forward)*terrainVisible;
        if(max(abs(local.x),abs(local.y))>1||surfaceAlpha<.001)surfaceAlpha=0;
        float3 surface=saturate(texel.rgb*DiscSkyComposition.y)*DiscSurfaceTint.rgb;
        if(DiscPolicy.x>1.5)surface=discDecode(texel.rgb)*DiscSkyComposition.y*discDecode(DiscSurfaceTint.rgb)*(DiscPolicy.x>2.5?MoonHdrScale:SunHdrScale);
        if(DiscPolicy.x>.5&&DiscPolicy.x<1.5)surface=discDecode(surface);
        surface*=surfaceAlpha;
        float3 halo=alpha<.001?0:outputColor(encoded);
        // Equivalent to inserting the surface and screen-blended halo behind
        // the native foreground layers. Their colour is already in the scene.
        // HDR uses additive emission and needs only the transmission channel.
        float3 background=layers.rgb;
        if(DiscSkyComposition.w>.5){
            float3 palette=skyGradient(normalize(ray).z);
            if(DiscPolicy.x>.5)palette=discDecode(palette);
            background=layers.a*palette;
        }
        float3 contribution=DiscPolicy.x>1.5?layers.a*(surface+halo):
            layers.a*surface*(1-halo)+halo*(layers.a-min(background,layers.aaa));
        return float4(contribution,1);
    }
    return float4(outputColor(encoded),alpha);
}
// Diffuse bloom crosses silhouettes; the compact source core stays occluded.
// Draw into the target water just used. Geometry is classified by RAW depth
// against the sky-band sprite depth, so WDL and beyond-far silhouettes, which
// the glare's repair test removes from the sky, are veiled too; visible water
// and loaded terrain behind the sky likewise; visible water takes none. Blend INVDESTCOLOR/ONE like the glare,
// so the colour continues across silhouettes. c12.z and c47.w already hold the
// glare weights x veil strength x (1 - horizon haze at the sun) x fades.
float4 CelestialVeilPS(float2 uv:TEXCOORD0):COLOR0 {
    float2 dimensions=floor(1/DiscImage.xy+.5);
    float2 depthUV=(clamp(floor(uv*dimensions),0,dimensions-1)+.5)*DiscImage.xy;
    float rawDepth=tex2Dlod(DiscDepth,float4(depthUV,0,0)).r;
    float depth=saturate((rawDepth-DiscImage.z)*DiscImage.w);
    float sky=(rawDepth>=1.0-1.0/16777216.0&&rawDepth>=DiscRepair.x-DiscRepair.z)?1:0;
    // Visible water takes no veil: the sea in front of a low sun is where it sets, and a glow on it showed a bright
    // strip under the sea's edge (the water's own sun glint lights it).
    float sea=0;
    if(DiscProjection.w>.5){float2 water=tex2Dlod(DiscWater,float4(depthUV,0,0)).rg;
        if(water.x>DiscPolicy.y&&water.x<=DiscPolicy.z&&water.y>.003)sea=1;}
    float3 ray=discRay(uv);
    float forward=dot(ray,DiscDirection.xyz);clip(forward-.000001);
    float geometry=(1-sky*terrainVisibility(ray))*(1-sea);
    float2 local=float2(dot(ray,DiscRight.xyz),-dot(ray,DiscUp.xyz))/(forward*DiscDirection.w);
    float radius=length(local);
    // No cut at the camera's far edge: it drew a sharp line across a near hill. The sea under the edge takes no veil (above).
    float alpha=geometry*glareProfile(radius);
    clip(alpha-.001);
    // Match the sky halo: decode the authored shoulder's result, not its tint.
    float3 encoded=glowShoulder(alpha,DiscGlowHue.rgb);if(DiscPolicy.x>1.5)encoded=discDecode(encoded);
    return float4(outputColor(encoded),alpha);
}

row_major float4x4 TerrainMaskMatrix : register(c0);
float4 CelestialTerrainVS(float3 position:POSITION0):POSITION0 {
    return mul(float4(position,1),TerrainMaskMatrix);
}
float4 CelestialTerrainPS():COLOR0 {return 1;}

// Replace the captured background, preserving native cloud colour/transmission.
// Add a signed linear delta to HDR so existing celestial residual is untouched.
float4 CelestialSkyPS(float2 uv:TEXCOORD0):COLOR0 {
    if(DiscPolicy.w>.5&&tex2Dlod(DiscDepth,float4(uv,0,0)).r<1.0-1.0/16777216.0)clip(-1);
    float3 sky=skyGradient(normalize(discRay(uv)).z);
    float3 native=tex2Dlod(DiscTexture,float4(uv,0,0)).rgb;
    float4 layers=tex2Dlod(DiscSkyLayers,float4(uv,0,0));
    // Seed menus before their native backdrop draws; hardware depth protects
    // earlier geometry, including individual MSAA samples at its silhouette.
    if(DiscPolicy.z>.5)layers=float4(native,1);
    float transmission=saturate(layers.a);
    // The procedural legacy sky can already contain its gradient in the
    // blended native colour, leaving only transmission in the layer capture.
    // Cross-fade that sky to the authored palette where there is no captured
    // background colour to subtract. Opaque clouds retain their native colour.
    float3 replacement=any(layers.rgb>0)
        ? max(native-layers.rgb,0)+sky*transmission
        : lerp(native,sky,transmission);
#ifdef NORTHLIGHT_LATE_SDR_SKY
    // A late UNORM resolve can only recover the lower bound of a clipped
    // additive channel. Subtracting the old gradient from a saturated green
    // channel turns the ribbon magenta. Retain the highlight at the limit,
    // tapering the correction below saturation and excluding the dome itself.
    if(DiscSkyComposition.x>.5){
        float3 added=saturate(native-layers.rgb);
        // Use the other two components as evidence for the missing light.
        // A flat saturated channel alone carries no ribbon detail.
        float3 support=added.yzx+added.zxy;
        float3 clipped=smoothstep(.80,1.0,native)*smoothstep(.0,1.0,support);
        replacement+=max(native-replacement,0)*clipped;
    }
#endif
    // A menu sky is an early background fill. Write absolute linear colour in
    // HDR: subtracting resolved native colour would mix covered MSAA samples
    // into the uncovered samples at an existing silhouette.
    return float4(DiscPolicy.x>1.5?discDecode(replacement)-(DiscPolicy.z>.5?0:discDecode(native)):replacement,0);
}
