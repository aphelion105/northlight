#pragma once
// Reference-look glow: hue, broad solar glare, lunar skirt, wrap ring and
// the veil's gating. Portable CPU policy (no D3D object or game address): host
// constants for CelestialDiscPS/CelestialVeilPS and exact mirrors of their
// profile maths for the tests. No user-facing key; these are the defaults.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "celestial_halo_visibility.h"
#include "celestial_disc.h"

namespace NorthlightCelestialGlow {
// Terrain-mask extent (prepare gate, mask matrix, c46.y) and glare support
// (scissor, c12.y). terrainVisibility() returns 1 outside the mask, and loaded
// terrain past the game's far clip is not in the depth buffer at all. A mask
// narrower than the glare (10R/2.5R before 0.3.217) let the glow wash distant
// mountains outside it and not inside: a sharp square edge, seen as a diamond
// when the world-aligned mask basis lies diagonally on screen (a radial fade
// of that mask left a dark blot round the body instead). The mask therefore
// spans the whole glare support; it holds only terrain past the far clip and
// is redrawn when the eye has moved enough to shift it (celestial_terrain.h).
constexpr float SunGlareSupport=20.f,MoonGlareSupport=6.f;
constexpr float SunMaskRadius=SunGlareSupport,MoonMaskRadius=MoonGlareSupport;
// Glare profile (0.3.164; user: 0.3.163 "like a football with sharp edges").
// The shader outputs 1-exp(-x*colour) through a screen blend, so nothing clips
// to a plateau: x = core weight*2^(-rate r²) (the small hot core, ~1-1.5R)
// + tail weight*T(r) (the long soft tinted tail to the 20R support). The core
// colour follows the same core falloff. Toward a low sun (15 -> 3 deg) only
// the tail grows (a broader wash at sunset), still smooth. The lunar profile
// carries its own .35 peak: strength 1 is the agreed M1 skirt
// .35*2^(-1.11(r-1)) (.27 at 1.33R, .17 at 1.9R), now also through the shoulder.
constexpr float SunCoreWeight=2.4f,SunCoreRate=1.1f,SunTailWeight=.9f,SunTailWeightLow=1.8f,MoonGlareStrength=1.f;
constexpr float supportRadius(bool lunar){return lunar?MoonGlareSupport:SunGlareSupport;}
inline void glareProfileRow(float (&row)[4],bool lunar,bool suppressCore=false){
    row[0]=SunCoreRate;
    row[1]=supportRadius(lunar);
    row[2]=lunar?MoonGlareStrength:(suppressCore?0.f:SunCoreWeight);
}
inline void emissionRow(float (&row)[4],bool lunar,bool glare=true,float emission=0.f,bool suppressCore=false){
    glareProfileRow(row,lunar,suppressCore);
    if(!glare)row[0]=emission;
    row[3]=glare?1.f:0.f;
}
constexpr float LowSunStart=.2588f,LowSunEnd=.0523f; // sin 15 deg, sin 3 deg
// Veil over geometry relative to the sky glare, and ring wrap.
constexpr float VeilStrength=.75f,Wrap=.6f;
// Ring taps (disc radii) for the wrap visibility; inside the 20R sun mask.
constexpr float RingInner=2.f,RingOuter=4.f;

// Per-frame glow colours in encoded 0..1 (from the renderer's GlowHue).
// strength 0 = the profile disc tint, today's colour.
struct Hue {
    float sun[3]={1,.96f,.88f},sunCore[3]={1,.96f,.88f},moon[3]={.94f,.97f,1};
    bool nativeSun=false;
    float strength=0,moonStrength=0; // sun and moon hue mix
};
inline float clamp01(float x){return std::isfinite(x)?std::clamp(x,0.f,1.f):0.f;}
inline void surfaceTint(const Hue& hue,unsigned body,const float* tint,bool hdr,float* out){
    const float mix=clamp01(body?hue.moonStrength:hue.strength)*(hdr&&!body?1.f:.5f);
    for(unsigned k=0;k<3;++k){const float base=clamp01(tint[k]);out[k]=base+(clamp01(body?hue.moon[k]:hue.sunCore[k])-base)*mix;}
}
// c47 (hue, mix) and c48 (hot core, wrap) for one body.
inline void constants(const Hue& hue,unsigned body,float wrap,float* c47,float* c48){
    for(unsigned k=0;k<3;++k){
        c47[k]=clamp01(body?hue.moon[k]:hue.sun[k]);
        c48[k]=clamp01(body?hue.moon[k]:hue.sunCore[k]);
    }
    c47[3]=clamp01(body?hue.moonStrength:hue.strength);c48[3]=body?0.f:clamp01(wrap);
}

// 0 with the sun above 15 deg, 1 below 3 deg (sine of the elevation).
inline float lowSun(float sunElevationSine){
    if(!std::isfinite(sunElevationSine))return 0;
    const float t=std::clamp((LowSunStart-sunElevationSine)/(LowSunStart-LowSunEnd),0.f,1.f);return t*t*(3-2*t);
}
inline float sunTailWeight(float sunElevationSine){return SunTailWeight+(SunTailWeightLow-SunTailWeight)*lowSun(sunElevationSine);}
// GLARE (and veil) colour constants: the hue mix is folded in on the CPU
// (hue' = lerp(tint,hue,mix), core' = lerp(tint,core,mix)); the shader then
// computes saturate(lerp(hue', core', w(r))), equal to lerp(tint, lerp(hue,
// core, w), mix). c47.w = the tail weight (sun), c48.w = the ring wrap.
// Disc draws keep constants() (core tint by mix).
inline void glareConstants(const Hue& hue,unsigned body,const float* tint,float tail,float wrap,float* c47,float* c48,
                           const float* profileTint=nullptr,float profileMix=0.f){
    const float mix=profileTint?clamp01(profileMix):0.f;
    const float m=clamp01(body?hue.moonStrength:hue.strength);
    for(unsigned k=0;k<3;++k){
        if(!body&&hue.nativeSun)c47[k]=c48[k]=clamp01(hue.sun[k]);
        else{const float t=clamp01(tint[k]);
            c47[k]=t+(clamp01(body?hue.moon[k]:hue.sun[k])-t)*m;c48[k]=t+(clamp01(body?hue.moon[k]:hue.sunCore[k])-t)*m;}
        if(mix>0){const float t=clamp01(profileTint[k]);c47[k]+=(t-c47[k])*mix;c48[k]+=(t-c48[k])*mix;}
    }
    c47[3]=body?0.f:std::max(tail,0.f);c48[3]=body?0.f:clamp01(wrap);
}
// Mirrors of the shader (float maths, same constants).
inline float smoothstep(float a,float b,float x){const float t=std::clamp((x-a)/(b-a),0.f,1.f);return t*t*(3-2*t);}
inline float sunTail(float radius){const float r2=radius*radius;return .25f*std::exp2(-.12f*r2)+.35f*std::exp2(-.025f*r2)+.40f*std::exp2(-.008f*r2);}
inline float sunProfile(float radius,float tail=SunTailWeight,float core=SunCoreWeight,float support=SunGlareSupport){
    return (core*std::exp2(-SunCoreRate*radius*radius)+tail*sunTail(radius))*(1-smoothstep(.35f*support,support,radius));
}
// With occlusion: the core uses the disc taps' visibility only; the ring
// (x wrap) carries only the core-free tail shifted out by 3R,
// sunTail(sqrt(r^2+9)). Both parts are non-increasing in r, so the profile is
// monotonic for every (disc, ring) pair: no dark ring around a barely hidden sun.
inline float sunGlare(float radius,float disc,float ring,float wrap,float tail=SunTailWeight,float core=SunCoreWeight,float support=SunGlareSupport){
    if(!(disc>0))return 0; // Current full occlusion overrides a previously visible ring.
    const float d=clamp01(disc),w=clamp01(wrap)*clamp01(ring);
    const float tailed=std::max(d*sunTail(radius),w*sunTail(std::sqrt(radius*radius+9)));
    return (core*std::exp2(-SunCoreRate*radius*radius)*d+tail*tailed)*(1-smoothstep(.35f*support,support,radius));
}
// Soft shoulder of the screen blend: final = 1-(1-dst)*exp(-x*colour).
inline float shoulder(float destination,float x,float colour){return 1-(1-destination)*std::exp2(-1.442695f*x*colour);}
inline float moonProfile(float radius,float support=MoonGlareSupport){
    return .35f*std::exp2(-1.11f*std::max(radius-1,0.f))*(1-smoothstep(.35f*support,support,radius));
}
// Hot-core weight: smoothstep(inner) with inner = 2^(-SunCoreRate r²) (the core
// term's own falloff), 1 at the disc centre (.45 at 1R, .09 at 1.5R, .007 at 2R).
// Colour = lerp(tint, lerp(hue, core, weight), strength): the shader's
// glowColor() (mix folded on the CPU) and NorthlightSunHue::glowColour().
inline float coreWeight(float radius){return smoothstep(0,1,std::exp2(-SunCoreRate*radius*radius));}
inline void glowColour(const float* tint,const float* hue,const float* core,float strength,float radius,float* out){
    const float w=coreWeight(radius),m=clamp01(strength);
    for(unsigned k=0;k<3;++k){const float t=clamp01(tint[k]),g=clamp01(hue[k]+(core[k]-hue[k])*w);out[k]=t+(g-t)*m;}
}
inline float sunDiscAlpha(float radius){const float a=std::clamp((1-radius)/.56f,0.f,1.f);return a*a*(3-2*a);}
// The TAIL's visibility beyond ~3R (the core uses the disc only; see sunGlare).
inline float occlusion(float disc,float ring,float wrap){return disc>0?std::max(clamp01(disc),clamp01(wrap)*clamp01(ring)):0;}

// Keep the diffuse halo when a small foreground silhouette hides the disc.
// Fade as the disc crosses the true horizon, from its top to its bottom limb.
// The disc/core and water retain their own strict per-pixel occlusion.
inline float ringWrap(float elevationSine,float sinRadius){
    if(!std::isfinite(elevationSine)||!(sinRadius>0))return 0;
    return Wrap*smoothstep(-sinRadius,sinRadius,elevationSine);
}
// Equal-area annulus RingInner..RingOuter, golden-angle order like the disc taps.
inline void ringOffset(unsigned i,float& x,float& y){
    const float a=RingInner*RingInner,b=RingOuter*RingOuter;
    const float radius=std::sqrt(a+(b-a)*(float(i)+.5f)/NorthlightCelestialHalo::Samples);
    const float angle=float(i)*2.39996322972865332f;
    x=radius*std::cos(angle);y=radius*std::sin(angle);
}
// Spread the on-screen cloud transmission taps across the fixed sample count.
// Returns the on-screen fraction and preserves invalid slots when none are visible.
inline float normalizeOnScreen(float (*taps)[4],unsigned count){
    unsigned valid[64],n=0;count=std::min(count,64u);
    for(unsigned i=0;i<count;++i)if(taps[i][0]>=0)valid[n++]=i;
    if(!n||n==count)return count?float(n)/float(count):0.f;
    float copy[64][4];
    for(unsigned i=0;i<count;++i)for(unsigned k=0;k<4;++k)copy[i][k]=taps[i][k];
    for(unsigned s=0;s<count;++s){const unsigned from=valid[s*n/count];for(unsigned k=0;k<4;++k)taps[s][k]=copy[from][k];}
    return float(n)/float(count);
}
// Screen-edge fade of the glare and veil: by how far the disc CENTRE lies
// outside the screen, in disc radii (continuous, not the 1/32 tap count).
// The solar visibility pass also clips samples beyond the viewport.
constexpr float EdgeFadeStart=1.f,EdgeFadeEnd=6.f;
inline float edgeFade(float outsideRadii){return 1-smoothstep(EdgeFadeStart,EdgeFadeEnd,outsideRadii);}
// Distance of the projected centre (x,y pixels) outside a width x height
// screen, in projected disc radii; 0 on screen, a large value behind the camera.
inline float outsideRadii(bool inFront,float x,float y,float radiusPixels,float width,float height){
    if(!inFront||!std::isfinite(x)||!std::isfinite(y)||!(radiusPixels>0))return 1e9f;
    const float dx=std::max(std::max(-x,x-width),0.f),dy=std::max(std::max(-y,y-height),0.f);
    return std::sqrt(dx*dx+dy*dy)/radiusPixels;
}
// Disc centre outside the screen, in projected disc radii (0 on screen).
inline float centreOutside(const NorthlightCelestialDisc::Disc& disc,const float* inverseView,const float* projection,unsigned width,unsigned height){
    float centre[2],rim[2];bool front=true;
    for(unsigned tap=0;tap<2;++tap){
        float v[3]={};for(unsigned row=0;row<3;++row)for(unsigned k=0;k<3;++k)v[row]+=(disc.direction[k]+(tap?disc.tangentRadius*disc.right[k]:0.f))*inverseView[row*4+k];
        const float forward=v[2]*projection[2];if(forward<=.000001f){front=false;break;}
        float* out=tap?rim:centre;out[0]=(v[0]*projection[0]/forward*.5f+.5f)*width;out[1]=(.5f-v[1]*projection[1]/forward*.5f)*height;
    }
    if(!front)return 1e9f;
    return NorthlightCelestialGlow::outsideRadii(true,centre[0],centre[1],std::hypot(rim[0]-centre[0],rim[1]-centre[1]),float(width),float(height));
}
// xy scene UV (-1 outside the viewport), zw terrain-mask UV.
inline bool projectTap(const NorthlightCelestialDisc::Disc& disc,const float* inverseView,const float* projection,
                       float ox,float oy,float maskRadius,bool clipHorizon,float (&tap)[4]){
    float ray[3],v[3]={};
    tap[0]=tap[1]=-1;
    tap[2]=.5f+.5f*ox/maskRadius;tap[3]=.5f-.5f*oy/maskRadius;
    for(unsigned k=0;k<3;++k)ray[k]=disc.direction[k]+disc.tangentRadius*(disc.right[k]*ox+disc.up[k]*oy);
    if(clipHorizon&&ray[2]<=0)return false;
    for(unsigned row=0;row<3;++row)for(unsigned k=0;k<3;++k)v[row]+=ray[k]*inverseView[row*4+k];
    const float forward=v[2]*projection[2];if(!(forward>.000001f))return false;
    const float u=v[0]*projection[0]/forward*.5f+.5f,vv=.5f-v[1]*projection[1]/forward*.5f;
    if(!(u>=0&&u<1&&vv>=0&&vv<1))return false;
    tap[0]=u;tap[1]=vv;return true;
}
// Solar glare needs a visible source this frame. Offscreen samples carry no
// energy, so a hidden disc cannot illuminate a wall at the screen edge.
inline bool solarTaps(const NorthlightCelestialDisc::Disc& disc,const float* view,const float* projection,float (*rows)[4]){
    const auto& pattern=NorthlightCelestialHalo::solarPattern();
    bool any=false;
    for(unsigned i=0;i<pattern.size();++i)
        any|=projectTap(disc,view,projection,pattern[i][0],pattern[i][1],SunMaskRadius,true,rows[13+i]);
    return any;
}
// A missing measurement must not expose stale light. Preserve the disc
// opacity for hosts that composite the sky and the glare in the same pass.
inline void solarCoverage(float (*rows)[4],bool ready){
    if(ready)rows[12][3]=2.f;
    else rows[12][2]=rows[47][3]=0.f;
}
// The cloud transmission estimate averages only the visible part of the footprint.
inline float sourceTaps(const NorthlightCelestialDisc::Disc& disc,const float* inverseView,const float* projection,unsigned width,unsigned height,
                        float maskRadius,bool ring,float (*c)[4]){
    if(!width||!height)return 0;
    for(unsigned sample=0;sample<NorthlightCelestialHalo::Samples;++sample){
        float ox,oy;
        if(ring)NorthlightCelestialGlow::ringOffset(sample,ox,oy);else NorthlightCelestialHalo::offset(sample,ox,oy);
        projectTap(disc,inverseView,projection,ox,oy,maskRadius,false,c[13+sample]);
    }
    return NorthlightCelestialGlow::normalizeOnScreen(c+13,NorthlightCelestialHalo::Samples);
}

// Screen-edge fade (fall 60 ms, rise 140 ms, FPS
// independent; a skipped frame or stale state starts at the target).
struct Fade {
    bool valid=false;std::uint32_t tick=0,frame=0;float value=0;
    float update(std::uint32_t now,std::uint32_t nextFrame,float target){
        const std::uint32_t elapsed=now-tick;target=clamp01(target);
        if(!valid||nextFrame!=frame+1||elapsed>250)value=target;
        else value+=(target-value)*(1-std::exp(-float(elapsed)*.001f/(target<value?.060f:.140f)));
        valid=true;tick=now;frame=nextFrame;return value;
    }
    // No visibility is known (never measured on screen): start the fade-in from 0.
    void zero(std::uint32_t now,std::uint32_t nextFrame){valid=true;tick=now;frame=nextFrame;value=0;}
};

// Horizon haze amount (WorldComposite horizonHaze(), sky pixel, range 1) at
// the sun's elevation. The glare is drawn before the composite and hazed per
// pixel there; the veil is drawn after it, so it is scaled by 1 - this.
// opticalDepth = c34.w (tau*log2 e), band = c57.w (log2 e / sin band).
inline float hazeAtSun(float opticalDepth,float band,float sunElevationSine){
    if(!std::isfinite(opticalDepth)||!(opticalDepth>0)||!std::isfinite(band)||!std::isfinite(sunElevationSine))return 0;
    return 1-std::exp2(-opticalDepth*std::exp2(-std::max(sunElevationSine,0.f)*band));
}
// Veil scale of the glare weights (CelestialVeilPS c12.z, c47.w); 0 = skip the
// draw. skyTransmittance: the sky glare is dimmed by the composite's fog
// transmittance, the veil drawn after it is not; scaling by it keeps geometry
// from outshining the sky beside it.
inline float veilStrength(float opacity,float edge,float haze,float skyTransmittance=1){
    const float v=VeilStrength*clamp01(opacity)*clamp01(edge)*(1-clamp01(haze))*clamp01(skyTransmittance);
    return v>=1.f/512?v:0.f;
}
} // namespace NorthlightCelestialGlow
