#pragma once
// Directional shadow refresh decision, shared by the D3D9 renderer and the Vulkan layer.
// Per slot (source*2+cascade): the refresh interval, whether the near cascade splits its
// environment from the actor map, the far pull/boundary, and the Render/Defer/Reuse action.
// Pure: no device calls; the caller computes its own reasons (placement, static signature,
// local content, direction) and owns the ShadowMapReuse state and the slice cycle.
#include "static_cache_slices.h"
#include "frame_parity_clock.h"
#include "quality_settings.h"
namespace NorthlightDirectionalRefresh {
struct Input {
    bool farCascade=false;                 // cascade==1
    bool actorShadows=false;
    unsigned nearInterval=1,farInterval=1;
    bool alignFarShadows=false;     // NorthlightFrameParityClock::alignFarShadowPresents()
    unsigned presentFrame=0;        // rendererFrame
    unsigned shadowPasses=0;
    bool nearRenderedFresh=false;   // this source's near map was redrawn with fresh replays
    bool reasonPending=false;       // a cache re-render reason is set for this slot
    bool keyValid=false;
    bool actorSkipLost=false;       // near map drawn with the actor-map skip whose actor map is gone
    bool fading=false;              // a direction crossfade is running
    bool diagnostic=false;
    bool replaysComplete=true;
};
struct Decision {
    bool splitNear=false;
    unsigned interval=1;
    bool pull=false;
    NorthlightQuality::CascadeAction action=NorthlightQuality::CascadeAction::Render;
    bool environmentReuse=false;    // split near environment kept while its actor map still draws
};
// nearEnvironment is evaluated only when the near cascade could split, as before the extraction.
template<class NearEnvironment>
inline Decision decide(const Input& in,const NorthlightQuality::ShadowMapReuse& reuse,NearEnvironment nearEnvironment){
    Decision d;
    d.splitNear=!in.farCascade&&in.actorShadows&&in.nearInterval>1&&nearEnvironment();
    d.interval=in.farCascade?in.farInterval:(in.actorShadows&&!d.splitNear?1:in.nearInterval);
    // An absolute Present boundary brings independent runs back onto the same cadence.
    const bool aligned=in.farCascade&&in.alignFarShadows&&NorthlightFrameParityClock::farShadowBoundary(in.presentFrame,d.interval);
    d.pull=in.farCascade&&(aligned||NorthlightQuality::pullFar(in.nearInterval,d.interval,in.shadowPasses,reuse,in.nearRenderedFresh));
    const bool actorLost=!in.farCascade&&!d.splitNear&&in.actorSkipLost;
    d.action=NorthlightQuality::cascadeAction(reuse,d.interval,in.shadowPasses,!in.reasonPending&&in.keyValid&&!d.pull&&!actorLost&&!in.fading,in.diagnostic,in.replaysComplete);
    // A cut can skip the model capture. Keep the entire last union and its
    // paired actor map until there are poses to draw over the environment.
    d.environmentReuse=d.splitNear&&in.replaysComplete&&d.action!=NorthlightQuality::CascadeAction::Render;
    return d;
}
// A static dirty set may be spread over StaticCacheSlices bands only on the single-frame-safe path.
inline bool sliceBanded(unsigned slices,bool partialStatic,bool diagnostic,bool verify){
    return NorthlightStaticSlices::sliceable(slices,partialStatic,diagnostic,verify);
}
} // namespace NorthlightDirectionalRefresh
