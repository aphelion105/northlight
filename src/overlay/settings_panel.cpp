// The settings window's contents. See settings_panel.h; the draft rules are in settings_draft.h.
#include "settings_panel.h"
#include <cctype>
#include <deque>
#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "imgui.h"
#include "imgui_internal.h"
#include "settings_service.h"
#include "diagnostic_capture_request.h"
#include "qa_scene_capture.h"
#include "settings_draft.h"
#include "settings_index_ui.h"
#include "settings_index_catalog.h"
#include "memory_profile_snapshot.h"
#include "performance_hardware.h"
#include "build_identity.h"

namespace NorthlightOverlay {
namespace {
using NorthlightSettings::ApplyMode;
using NorthlightSettings::Field;
namespace D=NorthlightSettingsDraft;
namespace Index=NorthlightIndex;
using Index::Page;
using Index::Pages;
using Index::Group;
using Index::Section;
using Index::Labels;
using Index::QuickKeys;
using Index::QualitySections;
using Index::qualitySection;
using Index::sectionKeys;
using Index::words;
using Index::searchWords;
using Index::folded;

namespace Color {
const ImVec4 Accent=Index::Ice,Edited=Index::Amber,Muted=Index::Muted,Good{0.48f,0.84f,0.54f,1.f},
    Bad{1.00f,0.48f,0.43f,1.f},Restart{1.00f,0.60f,0.26f,1.f},Heading=Index::Text;
}

namespace W {
void hint(const char* text){
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(Color::Muted,"%s",text);
    ImGui::PopTextWrapPos();
}

bool beginCard(const char* id){
    return ImGui::BeginChild(id,ImVec2(0,0),ImGuiChildFlags_AutoResizeY|ImGuiChildFlags_AlwaysUseWindowPadding,
                             ImGuiWindowFlags_NoScrollbar|ImGuiWindowFlags_NoScrollWithMouse);
}

void endCard(){ImGui::EndChild();}

void cardTitle(const char* title){
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(Color::Heading,"%s",title);
}
}

// ---- Words (from the retired Lua menu) ----
// Shorter row labels where the group title already gives the context.
const std::map<std::string,const char*> ShortLabels={
    {"CelestialStyle","Sky style"},{"ReflectionDistance","Reflection distance"},{"ReflectionResolution","Reflection resolution"},
    {"FineHighlights","Fine highlights"},{"SurfaceBlur","Reflection blur"},
    {"GIStrength","GI influence"},{"GIBrightness","Brightness adjustment (%)"},{"GIPrelitMix","Baked lighting blend (%)"},{"AuroraStrength","Northrend aurora (%)"},{"GIDistance","GI distance (yd)"},{"GIBounces","Light bounces"},{"AOStrength","Strength (%)"},{"AORadius","Radius (0.01 yd)"},
    {"ActorShadowRadius","Character shadow distance (yd)"},{"ContactShadows","Contact Shadows"},{"ActorShadowDetail","Detailed character shadows"},{"EquipmentLights","Equipment lights"},{"FogCloudDensity","Fog bank density (%)"},
    {"HDRMaxNits","Manual peak (nits)"},{"AutoBumpDistance","Relief distance (yd)"},
};
const std::map<std::string,const char*> CelestialLabels={
    {"disc","Disc tint"},{"disc_size","Disc size"},{"disc_gain","Disc brightness"},{"light","Light tint"},{"light_mix","Light tint mix"},{"light_strength","Light strength"},{"fog_gain","Fog illumination"},
    {"fog_height_scale","Fog height"},{"fog_density","Air density"},{"horizon_haze","Horizon haze"},{"glow_strength","Glow strength"},{"glow","Glow tint"},{"glow_mix","Glow tint mix"},
    {"surface_specular","Sunlight highlights"},{"wet_stone_specular","Wet stone highlights"},{"terrain_ice","Ice response"},
    {"terrain_snow","Snow response"},{"terrain_specular","Moonlight on terrain"},{"foliage_transmission","Leaf transmission"},
};
const std::map<std::string,std::vector<const char*>> Help={
    {"CelestialEffects",{"Replaces the sun, moon, glare and sky background independently of AO, shadows and other effects. Off preserves the native sky and skips Northlight sky capture and composition. HDR output remains separate."}},
    {"SkyClouds",{"Draws the procedural cloud layer in the sky. Native skybox clouds and cloud shadows still work when this is off."}},
#ifdef _WIN64
    {"TreeCanopy",{"Angle-dependent highlights and transmission on tree leaves. Works with both sky styles."}},
    {"TreeCrown",{"Broad transmission when the sun or moon is behind a tree crown. Works with both sky styles."}},
#else
    {"TreeCanopy",{"Angle-dependent highlights and transmission on tree leaves. Requires the Forever sky style."}},
    {"TreeCrown",{"Broad transmission when the sun or moon is behind a tree crown. Requires the Forever sky style."}},
#endif
    {"PointLightFogScatter",{"Adjusts how brightly fog glows around torches, lanterns and other local lights. 100% is normal. 0% removes the glow while keeping surfaces lit."}},
    {"Godrays",{"Directional sunlight and moonlight scattered through atmospheric fog. Off skips directional fog shading, shadow sampling and extra source passes while retaining fog density, ambient scattering and local lights. Requires Atmospheric fog."}},
    {"CelestialStyle",{"Default uses the game's sky colors and celestial placement. Forever uses imported colors in Eastern Kingdoms and Kalimdor and approximated regional sky colors in Northrend and Outland. Northrend shares the Forever sun and moon curves. Outland keeps its native sun visibility and skybox planets."}},
    {"ReflectionScenery",{"Reflect scenery as well as the sky. When off, only the sky is reflected."}},
    {"Ripples",{"Show ripples from swimmers and moving objects. Turning this off keeps the configured ripple strength."}},
    {"RainRivulets",{"Falling drops and their wet trails collect nearby beads into longer curved streams, conserving water. Off keeps drops independent."}},
    {"SnowFrost",{"Crystalline ice grows from the screen edges with accumulated snow and storm intensity. Nearby fire melts it. Independent of Snow on camera; requires Enhanced weather."}},
    {"SandLens",{"Dust grains and sparse deposits on the camera lens. They stay in glass coordinates, ignore scene geometry and receive optional inertial forces during camera turns. Shelter hides the effect."}},
    {"RainDropSize",{"Size of Northlight's supplemental rain particles; 100% keeps the original look. Native game particles are unchanged."}},
    {"SnowFlakeSize",{"Size of Northlight's supplemental snowflakes; 100% keeps the original look. Native game particles are unchanged."}},
    {"RainLensSize",{"Scales the camera droplets, including their collision and merging radius."}},
    {"SnowLensSize",{"Scales the camera snow masses, including their collision and merging radius."}},
    {"Effects",{"Stops scene effects, capture and background world/GI work together. Keeps your individual settings for reactivation. Uses the same bypass as Ctrl+Shift+F10. HDR output and this menu remain available."}},
    {"WorldShadows",{"Enables Northlight world and character shadows. Ctrl+Shift+F9 remains an independent temporary switch."}},
    {"WorldFog",{"Enables Northlight regional fog, atmospheric scattering, fog banks and horizon haze. Native game fog is preserved. Ctrl+Shift+F7 remains independent."}},
#ifdef NORTHLIGHT_OVERLAY_VULKAN
    {"HeatShimmerCampfires",{"Distorts the air above campfires. Requires local lights and a nonzero light limit."}},
    {"HeatShimmerForges",{"Distorts the air above forges. Requires local lights and a nonzero light limit."}},
    {"HeatShimmerBonfires",{"Distorts the air above bonfires. Requires local lights and a nonzero light limit."}},
    {"HeatShimmerBurningScenery",{"Distorts the air above burning scenery. Fixed heat sources such as Ironforge Hot Coals also work with local lights off."}},
    {"HeatShimmerVolcanic",{"Distorts the air above volcanic effects. Requires local lights and a nonzero light limit."}},
    {"HeatShimmerBraziers",{"Distorts the air above braziers. Requires local lights and a nonzero light limit."}},
    {"HeatShimmerLava",{"Distorts the air above visible Tideglass lava. Turning this off keeps lava shading and glow."}},
    {"Caustics",{"Moving lines of sunlight that the waves gather on everything under water, and faintly on walls, docks and bridges beside it. World shadows and storms hide them, and passing sky clouds dim them. 0 turns them off."}},
#endif
    {"LocalLights",{"Enables direct lighting and fog scattering from lamps, torches and equipment. Off skips their capture and selection without changing your saved light limit."}},
    {"AutoBump",{"Generates and caches normal maps from installed textures. Directional detail is applied at full screen resolution. MPQs remain unchanged. Supports MSAA."}},
    {"AutoBumpStrength",{"Higher values make details more pronounced and can exaggerate painted shadows. Start at 75%."}},
    {"AutoBumpTerrain",{"Includes grass, dirt and stone painted on the ground.","Off: original material. Normal maps: detailed light response. Normal maps + POM: shifts the original diffuse lookup to show depth at an angle. Displacement + normals: changes nearby geometry and keeps surface normal detail."}},
    {"AutoBumpWalls",{"Off: original material. Normal maps: detailed light response. Normal maps + POM: shifts the original diffuse lookup to show depth at an angle. Displacement + normals: changes nearby geometry and keeps surface normal detail."}},
    {"AutoBumpGrass",{"Applies to separate native grass tufts and respects their fade."}},
    {"AutoParallaxSteps",{"More steps improve grazing angles and cost more GPU time. POM fades out at its distance limit; grass tufts use normals only."}},
    {"AutoParallaxShadows",{"Relief blocks the dominant sunlight or moonlight. Requires Normal maps + POM for the material. Cavity and self-shadowing share the near material shading distance. More shadow steps cost more GPU time. Local lights retain their existing shadows."}},
    {"AutoCavity",{"Reduces ambient light inside small cracks inferred from the texture. Works with normal maps and POM; fog and direct light are preserved. Painted shadows can become too dark at high strength."}},
    {"PointShadows",{"Torches, candles, lamps and compact fires cast shadows. Diffuse glows and short-lived effects do not.","Only nearby eligible sources allocate maps (about 3.5 MiB each). More sources increase rendering cost."}},
    {"ShadowStrength",{"Controls sun and moon shadow contrast. 100% keeps physical visibility; higher values darken partial coverage and allow deeper shadow removal. GI and local lights retain their illumination."}},
    {"ShadowSoftness",{"Scales contact-hardening penumbrae for directional and character shadows. Zero keeps the contact filter. Distant cascades use a compact fixed filter."}},
    {"ContactShadows",{"Trace short sun and moon shadows against visible surfaces near feet and props. Objects outside the view cannot cast these shadows."}},
    {"ShadowContactRadius",{"Minimum directional filter radius in hundredths of a shadow texel. Lower values preserve leaves and thin branches; higher values reduce shimmer."}},
    {"SoftShadows",{"Softens sun, moon and local-light shadow edges with distance from the caster. Covers captured characters, grass and world geometry. Off keeps ordinary filtered shadows and their existing range."}},
    {"BlobShadows",{"Shows the game's round shadow directly below characters, creatures and mounts. Off removes only this decal; detailed sun, moon and local light shadows remain enabled. Takes effect immediately while Northlight effects are on."}},
    {"BlobShadowStrength",{"Adjusts the native round shadow when detailed character shadows are composited. Turning Round ground shadows off hides it independently and preserves this strength for later."}},
    {"DisableOriginalTerrainShadows",{"In Northlight shadow mode, removes the original terrain shadow layer, including shadows baked into the map that remain at the game's lowest Shadow Quality. Works while Northlight scene effects are active, independently of World shadows. Applies immediately without restarting the game. Northlight sun, moon, character and local-light shadows keep their own controls. Baked lighting or darkness painted into textures and vertex colors remains. Turning all Northlight effects off restores the original game shading."}},
    {"RainLens",{"Moving refractive droplets; Merge drops into rivulets lets them collect water along their wet paths. Heavier rain increases their speed. Requires Enhanced weather; the effect disappears under shelter."}},
    {"SnowLens",{"Crystalline snowflakes adhere and collect into clumps. Nearby classified flames melt them into moving droplets; walls block this heat. Requires Enhanced weather; the effect disappears under shelter."}},
    {"PointShadowLimit",{"Of the total local lights, how many eligible lamps may cast shadows. The smaller of this value and Total local lights is used; this never adds more lights. Higher limits increase shadow rendering and map memory. Extra static maps can be retained in unused slots of this same budget."}},
    {"PointShadowAdaptiveRefresh",{"Alternate whole-cube updates for small lamps when the light stays still or moves slightly. Shadows can briefly lag."}},
    {"AttachedLightShadows",{"Torches and other lights held by characters cast shadows, sharing the shadowed-light budget with lamps."}},
    {"AttachedShadowInner",{"Casters closer than this to a held light (hundredths of a yard) are skipped, so the holder's hand does not shadow the scene."}},
    {"PointShadowDistance",{"How far from the camera local lights can cast shadows: 8 to 192 yards; 48 by default. Measured to the edge of each light's influence, so large lights can cast shadows from farther away.",
        "Higher distances can increase rendering cost; Of these, shadowed lights still limits how many lights cast shadows."}},
    {"HDRContrast",{"1.00 is neutral. Adjusts world contrast around middle grey; UI brightness is unchanged."}},
    {"HDRExposure",{"0 EV is neutral. +1 EV doubles world light; -1 EV halves it. UI brightness is unchanged."}},
    {"HDRMaxNits",{"Limits world HDR output. UI brightness remains independent; this does not raise SDR highlights to the chosen peak."}},
    {"ExperimentalHDR",{"HDR requires a windowed game and Windows HDR on this display. Turning it off uses the game's SDR sRGB / Rec.709 output."}},
    {"HDRColorSpace",{"scRGB uses linear Rec.709 primaries in a floating-point swapchain. HDR10 converts the final frame to Rec.2020 primaries with PQ in a 10-bit swapchain. The renderer uses scRGB when HDR10 presentation is unavailable."}},
    {"HDRLegacyExpansion",{"Up to +2 EV lifts legacy highlights and native aurora emission. At 0, auroras keep their base HDR emission and other legacy details stay unexpanded. UI and Northlight's added twilight emission are excluded. Clipped SDR detail cannot be restored."}},
    {"HDRExposureMode",{"Auto meters the world before bloom and UI. Exposure becomes compensation. Manual uses only the selected EV."}},
    {"HDRPeakMode",{"Auto follows Windows calibration / display metadata, with a 1000 nit fallback. Manual uses your saved per-display peak."}},
    {"HDRWideBloom",{"Adds a wider, softer glow around bright world light. Uses more GPU arithmetic and extra memory. Falls back to compact bloom if resources are unavailable. UI brightness is unchanged."}},
    {"HDRBloomStrength",{"Bloom reads unclipped HDR radiance. Setting 0 removes its halo while preserving the source's brightness."}},
    {"Backend",{"Which Direct3D 9 implementation the renderer runs on. Takes effect after a game restart."}},
    {"NativeGraphicsApi",{"Selects the game's built-in graphics backend after restart. Launch arguments override this setting."}},
    {"NativeFarClipOverride",{"Choose Game default or set the world draw distance in 250-yard steps up to 10,000 yards. Increasing draw distance can increase terrain streaming and rendering work."}},
    {"EngineMode",{"Standard keeps the usual optimizations. Accelerated can also prepare particles in parallel and reuse model data on supported DXVK clients. Off skips engine patches and native shadow and distance overrides. Save and restart the game to apply."}},
    {"NativeLightStay",{"Keeps nearby torch and lamp lighting when their models leave the view. Takes effect after a game restart."}},
    {"NativeMoreLights",{"Raises supported native shaders to eight point-light slots. Takes effect after a game restart."}},
    {"NativeModelLightLimit",{"Maximum native point lights affecting each model or building. Applies live. Separate from Northlight's total light and shadow budgets."}},
    {"NativeTerrainLightLimit",{"Maximum native point lights affecting each terrain chunk. Applies live. More slots improve coverage near groups of lamps. The minimum limit can use the original shader; partial limits retain eight-light arithmetic."}},
    {"terrain_radius",{"How far terrain casts shadows in this region. Larger values cost more GPU time."}},
    {"GI",{"Adds indirect sky light, bounced colors and occlusion from surrounding geometry. Turning it off stops the background lighting solver and leaves the game's ambient lighting."}},
    {"GIStrength",{"Influence of measured sky light, bounced color and occlusion on terrain and objects. 120 fully replaces native ambient; 60 restores the old half blend; up to 240 strengthens the contrast. 0 suspends GI work."}},
    {"GIBrightness",{"Adjusts measured indirect light: negative values darken, positive values brighten. -100 removes it, 0 keeps it unchanged, +100 doubles it. Missing probes keep native lighting; direct sun and lamps are unchanged."}},
    {"GIPrelitMix",{"Scale GI bounce and occlusion on baked surfaces and the visible bottom under water. 0% keeps the original lighting. 100% uses the full probe response. The static prop checkbox controls which props allow occlusion. Direct lamps are independent."}},
    {"GIRoomLightRetention",{"Minimum baked fill kept in fully occluded rooms and under water at full baked lighting blend. At 20%, GI can remove up to 80% of that fill. This leaves GI bounce, direct lamps and water reflections unchanged."}},
    {"GIPreserveRigidRoomLight",{"Protect the distinct baked lighting of rigid props from probe occlusion. Clear this to blend that lighting with probes. Props carrying the room's own lightmap always follow the room light retention setting."}},
    {"AuroraStrength",{"Scales all native Northrend aurora emission and its light: 0 turns it off, 100 is normal, 200 doubles it. Extra green/purple emission strengthens it between sunset and moonrise. Surface illumination requires GI and resident probes; roofs and walls occlude it. Independent of enhanced rain/snow and fog."}},
    {"GIRays",{"Samples the surroundings in more directions for each lighting probe. More rays improve indirect lighting stability and detail, but increase background CPU work."}},
    {"GIBounces",{"How many times indirect light can reflect between surfaces. More bounces carry light farther into enclosed spaces and cost more background CPU time."}},
    {"GIProbeMoveStep",{"Camera movement in yards before the lighting grid moves. Smaller steps follow movement sooner but trigger more frequent background updates."}},
    {"GIDynamicProbes",{"Lets captured characters and other animated geometry affect indirect lighting. Turning it off reduces capture and lighting work; direct character shadows have a separate switch."}},
    {"GIThreads",{"CPU threads available to the background lighting solver. More threads can update lighting sooner, but compete with the game for CPU time. The solver also limits itself to available cores."}},
    {"GIFastBVH",{"Uses the faster geometry traversal path for indirect lighting rays. Leave enabled for normal play; disable to compare against the older tracing path when troubleshooting."}},
    {"GIChunkRadius",{"Geometry tile rings loaded for GI: 1 = 3 x 3 tiles (9), 2 = 5 x 5 (25), 3 = 7 x 7 (49). More tiles let distant probes trace real walls and blockers, at a higher background CPU and memory cost. Save and restart to apply."}},
    {"GIDistance",{"Size of the area covered by indirect lighting around the camera. A larger distance covers more scenery, but needs more memory and background CPU work and takes longer to populate."}},
    {"GIProbeAhead",{"Shifts the indirect lighting grid toward the camera's horizontal viewing direction. Helps prepare lighting ahead of you without enlarging the grid. 0 keeps it centered on the camera."}},
    {"NightBrightness",{"Restores some of the game's ambient light during outdoor nights. 0 keeps Northlight's darker night; 100 restores the native ambient level. Does not brighten daytime, interiors, the sky or water."}},
    {"ContactAO",{"Adds contact shading around corners, creases and overlapping surfaces using the visible scene depth. Turn off if this shading is too heavy or to save its GPU work."}},
    {"AOMethod",{"Chooses how contact shading is calculated. Methods differ in fine detail, halos and GPU cost. Compare them in the same scene; use Strength and Radius to adjust the chosen method's appearance."}},
    {"AOQuality",{"Controls the detail and sampling cost of ambient occlusion. Lower settings reduce GPU work but can lose fine contacts or appear noisier. The difference depends on the AO method."}},
    {"AOStrength",{"Darkness of ambient occlusion: 100 is the normal strength, 0 hides it. Lower this if creases look too dark. Disable Ambient occlusion to skip the effect's processing."}},
    {"AORadius",{"Size of the neighborhood used for contact shading, in hundredths of a yard: 200 means 2 yards. Larger values produce broader shading and can create halos around objects."}},
    {"LocalLightLimit",{"Total budget for nearby lights illuminating the scene and fog, including shadowed lights and equipment. Shadow settings cannot increase this value. Higher values increase rendering work. Outgoing lights can briefly remain while fading out. 0 disables local illumination and its capture."}},
    {"EquipmentLights",{"Adds local lighting from supported equipped items, mounts and effects. Uses their light records and supported particle emitters; a glowing texture alone does not guarantee a light. Shares the local light limit."}},
    {"AutoBumpDistance",{"How far generated surface normals remain visible. Larger distances add detail to more surfaces and increase the number of pixels that need material shading."}},
    {"AutoNormalFilter",{"Selects how normals are generated from diffuse textures on terrain, walls, grass and models. Both choices work with the selected material modes."}},
    {"AutoBumpModels",{"Applies material detail to model objects, including characters, creatures and props. Normal maps change lighting; POM adds apparent texture depth; displacement changes nearby geometry. Higher modes can exaggerate painted texture details."}},
    {"AutoParallaxDepth",{"Apparent depth of texture relief when using Normal maps + POM. 0 looks flat; high values can stretch or distort textures at shallow viewing angles. Does not change the object's silhouette."}},
    {"AutoParallaxDistance",{"How far POM texture relief remains visible before fading out. Larger distances shade more pixels with POM and cost more GPU time. Normal map distance is controlled separately."}},
    {"AutoDisplacementStrength",{"Height of generated relief on terrain and object geometry in displacement mode. Larger values make silhouettes more pronounced, but can distort surfaces whose textures contain painted shadows."}},
    {"AutoDisplacementDistance",{"Distance within which terrain and object geometry receives displacement. Larger distances process more geometry and increase CPU, GPU and memory costs."}},
    {"AutoDisplacementDetail",{"Subdivides terrain and object surfaces to resolve smaller displaced details. Higher levels add many more triangles and can substantially increase geometry work and memory use."}},
    {"AutoModelDisplacementStrength",{"Height of generated relief on model objects in displacement mode. Lower values keep characters and props closer to their original shape; high values can distort thin or painted details."}},
    {"AutoModelDisplacementDistance",{"Distance within which model geometry receives displacement. A larger distance includes more characters and props, increasing geometry work and memory use."}},
    {"AutoModelDisplacementDetail",{"Subdivides model geometry for finer displacement. Higher levels add more triangles, increasing CPU, GPU and memory costs, especially around many characters."}},
    {"AutoHeightPolarity",{"How texture brightness becomes height: 0 uses automatic interpretation, 1 raises bright areas, 2 raises dark areas. Try the opposite polarity if relief looks inverted; this also changes the polarity of model relief."}},
    {"AutoHeightDetails",{"Contribution of colored texture accents to automatic height interpretation. 0 uses brightness alone; higher values include more accent detail. Only applies with Height interpretation set to 0; does not change model displacement."}},
    {"AutoHeightBalance",{"Offsets the generated height profile: 50 is neutral, higher values raise it and lower values recess it. Does not change model displacement."}},
    {"AutoParallaxShadowStrength",{"Darkness of shadows cast by POM relief onto itself. Lower values soften the effect if painted textures look too dark. Requires POM self-shadowing and a material using POM."}},
    {"AutoParallaxShadowSteps",{"Samples used to trace sunlight or moonlight across texture relief. More steps improve self-shadow detail and reduce missed blockers, at a higher GPU cost."}},
    {"AutoCavityStrength",{"Amount of ambient darkening inside texture cracks. Higher values emphasize small recesses, but can double-darken details already painted into the texture. 0 hides cavity shading."}},
    {"AutoMaterialOcclusionDistance",{"Shared range for cavity shading and POM self-shadowing. Larger distances show these details farther away but increase GPU work. Normal maps and POM relief have their own distance settings."}},
    {"ActorShadows",{"Captures characters and other animated objects for detailed shadows, including your own character. Turning it off reduces capture and shadow rendering work; static world shadows remain controlled separately."}},
    {"ActorShadowDetail",{"Adds a dedicated nearby shadow map for finer character detail. Costs extra GPU time and memory. Turning it off keeps the ordinary character shadows."}},
    {"GrassShadows",{"Lets nearby native grass tufts cast shadows. Adds geometry capture and shadow rendering work, most noticeable in dense grass. Requires character shadow capture."}},
    {"ActorShadowRadius",{"Distance from the player focus within which animated objects are selected for shadows. Lower values reduce crowd-related work. 0 removes this distance cap; capture and memory budgets still apply."}},
    {"ActorShadowBudgetMiB",{"Memory budget for selecting character shadow geometry, prioritizing nearby objects. Lower values can omit distant or less important casters. 0 removes this selection cap; the overall capture budget still applies."}},
    {"CaptureBudgetMiB",{"Per-frame limit for captured animated geometry. Lower values reduce capture memory but can omit geometry used by effects. This is not a limit on the game's total RAM usage."}},
    {"MinSkinnedTriangles",{"Ignores animated draws smaller than this triangle count when capturing geometry. Higher values reduce work but can omit small weapons or attachments from effects. 0 keeps small draws eligible."}},
    {"FarShadowInterval",{"Frames between updates of distant world shadows. Higher values save GPU work but make changes in distant shadows take longer to appear."}},
    {"NearShadowInterval",{"Frames between updates of nearby environment shadows. Character shadows still refresh each frame, and camera changes can force an environment refresh. Values above 1 reuse cached results and need extra scratch memory."}},
    {"ShadowDirectionSteps",{"Precision of cached sun and moon directions. Higher values follow the moving light more smoothly but refresh cached shadows more often. Lower values can make shadow direction changes more noticeable."}},
    {"StaticCacheSlices",{"Spreads static shadow cache updates across this many frames. More slices reduce work per update frame but take longer to finish a changed cache. 1 updates it together."}},
    {"ShadowPivotCorrection",{"Keeps nearby shadows aligned when camera zoom or collision moves the view. Leave enabled for normal play; disable only to compare the older shadow positioning."}},
    {"ShadowProvider",{"Northlight uses its own directional cascades and suspends the game's shadow-map preparation and rendering while they are available. Game uses the client's directional shadows and skips Northlight directional passes. AO, GI and local-light shadows keep their own controls. The game's saved Shadow Quality is restored on switching, reset, or leaving the world."}},
    {"ShadowRefreshCpuMs",{"CPU time target shared by directional and lamp shadow maps. When exceeded, a stationary lamp can keep its previous complete shadow for one extra update. 0 disables this scheduling."}},
    {"PointShadowRefreshMs",{"Minimum interval between ordinary local-light shadow updates. Higher values save rendering work but can make moving shadows lag. 0 allows updates every frame; moved or replaced lights can force a refresh."}},
    {"PointShadowFacesPerFrame",{"Directions updated per local-light shadow cube, out of six. Fewer faces spread the work over more frames but can briefly show different shadow ages across directions. Moved or replaced lights require a full refresh."}},
    {"Weather",{"Enhances the game's current rain, snow and sand weather with Northlight effects. Does not force a storm. Turning it off leaves native game weather and disables the related Northlight enhancements."}},
    {"WeatherMemory",{"Reads the game's weather state directly for more reliable intensity and shelter transitions. Off uses texture-based detection as a fallback. Leave enabled unless troubleshooting weather detection."}},
    {"RainFog",{"Strength of the weather-driven atmosphere and lighting response, including fog and storm dimming. 1 is the tuned amount; 0 removes this response and 2 intensifies it. Lens effects have separate controls."}},
    {"FogClouds",{"Adds drifting, low fog banks where the region and weather support them. Uses an additional GPU effect; turn off to reduce its rendering cost."}},
    {"FogCloudDensity",{"Density of drifting fog banks: 100 is normal, 0 makes them invisible. Higher values hide more scenery. Use the Drifting fog banks switch to disable the effect."}},
    {"RainLensStrength",{"Visibility of rain droplets on the camera: 100 is normal, 0 hides them. Actual rain and shelter still determine when droplets appear."}},
    {"SnowLensStrength",{"Visibility of snow clumps on the camera: 100 is normal, 0 hides them. Does not change native world snow particles or the separate edge frost strength."}},
    {"SnowFrostStrength",{"Visibility of accumulated frost around the screen edges: 100 is normal, 0 hides it. Higher values make the edge frost more prominent during snow."}},
    {"SandLensStrength",{"Visibility of sand deposits on the camera: 100 is normal, 0 hides them. Sand weather and shelter still control when the effect appears."}},
    {"SandLensSize",{"Size of sand grains on the camera: 100 keeps the normal size. Larger values make individual grains coarser without changing the weather intensity."}},
    {"WeatherWindDirection",{"360 follows native precipitation. Values 0 to 359 select a world heading in degrees. Changes the direction of supported weather motion; turning the camera does not rotate the wind itself."}},
    {"WeatherWindStrength",{"Strength of wind applied to supported weather motion: 100 is normal, 0 removes this wind force. Does not turn off rain, snow or their gravity."}},
    {"WeatherCameraMotion",{"Makes droplets, snow and sand react when the camera turns or moves. Turn off to keep only wind and natural settling."}},
    {"HorizonHaze",{"Blends distant terrain and the low sky toward the region's fog color. Higher values make the horizon softer; 0 disables this haze. Requires Atmospheric fog."}},
    {"HorizonHazeStart",{"Distance where terrain haze begins, as a percentage of the region's fog end distance. Higher values keep more of the landscape clear before the haze starts."}},
    {"HorizonHazeBand",{"Height of the sky haze band above the horizon, in degrees. Higher values extend the haze farther up the sky."}},
    {"HorizonHazeTerrain",{"Applies horizon haze to distant terrain as well as the sky. Turn off to keep the landscape clearer while retaining the sky's horizon band."}},
    {"CommandStream",{"Records rendering commands on the game thread and executes them on a separate thread. Can help when CPU work limits performance, but needs spare CPU capacity. Required for HDR output."}},
    {"StreamFramesAhead",{"Number of buffered frames allowed ahead of rendering. More buffering can smooth uneven CPU work, but adds input latency and queue memory. Does not set an FPS limit."}},
    {"StreamFrameSkip",{"Drops outdated draws when the render thread falls behind, while retaining state changes and uploads. Can reduce accumulated delay, but skipped frames can make motion less smooth."}},
    {"ColdLampBounds",{"Allows more caster geometry to be scanned within the existing frame budget when a crowded view first needs lamp shadows."}},
    {"ModelNormalSampleGrid",{"Experimental on native D3D9 and packaged DXVK. Skips writes to model-normal pixels that world lighting never samples. The performance effect depends on the GPU and scene."}},
    {"StreamOcclusionLocal",{"Uses the latest completed visibility result instead of waiting for a fresh GPU query. Reduces stalls, but some visibility-dependent effects can react later. Disable when troubleshooting those effects."}},
    {"ReplayJobs",{"Prepares effect work on helper CPU threads. Can help with CPU-heavy scenes when spare cores are available; the intended image is unchanged."}},
    {"FrameDrawGates",{"Skips per-draw checks for effects that are inactive in the current frame. Reduces CPU work without changing enabled effects. Leave on unless troubleshooting."}},
    {"GpuBudgetMs",{"Target GPU time for adaptive effect quality, including fog. A lower budget reduces supported effect detail under load. 0 disables this adaptation. This is not an FPS limiter or a guaranteed cap on total frame time."}},
    {"ActorShadowCpuMs",{"Target CPU time for character shadow work. When exceeded, the adaptive budget reduces the character shadow radius. 0 disables adaptation. Does not cap the game's total CPU time."}},
    {"SpellLayer",{"Preserves supported particles, ribbons and projected spell effects when Northlight shades the world. Keeps casts from being darkened by world lighting. Requires extra draw tracking; disable only to compare or troubleshoot."}},
    {"SpellLayerClasses",{"Which blend types receive spell protection: 1 additive, 2 alpha, 4 multiply, 8 other. Add values to combine them; 15 includes all. Keep 15 for normal play; narrower masks are for troubleshooting."}},
    {"SpellFog",{"Applies Northlight distance fog to supported spell shaders so effects blend with the scene. Coverage depends on the spell shader. Off leaves their native fog behavior."}},
    {"NameMask",{"Protects floating unit names from Northlight world lighting and fog. Does not control HUD brightness. Leave enabled to keep names readable while scene effects are active."}},
    {"DepthFuncAware",{"Respects draw depth-test behavior when deciding which draws receive scene effects. Helps preserve overlays and effects that intentionally ignore depth. Leave enabled unless troubleshooting draw classification."}},
    {"QaSceneCapture",{"Restart to keep the last 15 seconds of D3D9 calls and game snapshots. Ctrl+Alt+F12 saves one replay per session in the background. Requires the x86 QA helper and Command stream. Uses temporary memory and disk space."}},
    {"Diagnostics",{"Writes periodic renderer diagnostics to the log for troubleshooting. Adds logging overhead; normally leave off unless collecting a report."}},
    {"RenderProfile",{"Collects per-pass CPU and GPU timings for the diagnostic log. Requires Diagnostic logging and adds measurement overhead. Enable while investigating performance, then turn off."}},
    {"DiagReplayProbe",{"Repeats nearby character shadow draws on a hidden target to measure their cost. Does not change the scene, but adds GPU work. Use only for a requested diagnostic run."}},
    {"ShadowFateDiagnostics",{"Logs why captured shadow geometry is kept or discarded during budget selection. Useful for missing character shadows; leave off for normal play to avoid extra diagnostic work."}},
    {"SpellTrace",{"Number of frames of detailed spell-draw logging to collect. 0 disables the trace. Use a short trace while reproducing a spell issue; verbose logging adds CPU and disk work."}},
    {"NameMaskDebug",{"Displays the protected unit-name area in magenta. Diagnostic visualization only; turn off for normal play."}},
    {"MemMap",{"Logs snapshots of the game's virtual address space to investigate allocation failures. Adds diagnostic overhead."}},
    {"HDRPaperWhite",{"Brightness of ordinary white world surfaces, in nits. Raise it for a brighter HDR baseline; peak highlights and UI brightness have separate controls. Saved for the current display."}},
    {"HDRUIWhite",{"Brightness of HUD elements and text in HDR, in nits. Independent of world exposure and contrast. Saved for the current display."}},
    {"HDRAutoMinEV",{"Lowest exposure the automatic meter may choose before compensation. A lower value lets bright scenes darken further. Only used in Auto exposure mode."}},
    {"HDRAutoMaxEV",{"Highest exposure the automatic meter may choose before compensation. A higher value lets dark scenes brighten further. Only used in Auto exposure mode."}},
    {"HDRLightAdaptation",{"Seconds to complete 90% of an exposure change when entering brighter scenery. Lower values react faster but can make brightness changes more noticeable. Only used in Auto exposure mode."}},
    {"HDRDarkAdaptation",{"Seconds to complete 90% of an exposure change when entering darker scenery. Lower values reveal dark areas sooner; higher values give a slower eye-adaptation effect. Only used in Auto exposure mode."}},
    // Sun and moon share these controls; their saved values remain independent.
    {"disc",{"Color of the visible sun or moon disc. Changes its appearance in the sky; surface lighting has a separate tint."}},
    {"disc_size",{"Scale of the visible disc and its glow. 1 uses the size from Sky style."}},
    {"disc_gain",{"Brightness multiplier for the visible disc: 1 is unscaled, 0 hides it. Does not change the strength of light falling on surfaces."}},
    {"light",{"Tint for sunlight or moonlight on surfaces. Light tint mix controls how much of this color replaces the region's authored hue while preserving its brightness."}},
    {"light_mix",{"Blends surface light color from the region's authored hue at 0 to the chosen Light tint at 1. Use Light strength to change brightness."}},
    {"light_strength",{"Strength multiplier for sunlight or moonlight on surfaces: 1 is normal. Lower values weaken this lighting; higher values intensify it. Disc brightness and fog illumination are separate."}},
    {"fog_gain",{"Amount of sunlight or moonlight scattered through atmospheric fog. Higher values make illuminated air more prominent without increasing surface light or disc brightness."}},
    {"fog_height_scale",{"Vertical reach of this body's fog illumination. Higher values extend the illuminated atmosphere farther upward. Requires Atmospheric fog."}},
    {"fog_strength",{"Density of this region's fog: 1 is normal, 0 removes it, higher values hide more scenery. Scales ground fog and air together. Air density, rain, fog banks and horizon haze keep their own controls."}},
    {"fog_density",{"Density of atmospheric air: higher values obscure distant scenery and strengthen scattered light together. Blends between the sun and moon profiles over the day. Ground fog and rain keep their own density."}},
    {"horizon_haze",{"Multiplier for horizon haze under this sun or moon profile: 1 uses the global haze strength, 0 removes this contribution. Requires Atmospheric fog and a nonzero global Horizon haze setting."}},
    {"glow_strength",{"Strength of the atmospheric glow around the sun or moon direction. 0 removes this glow. Surface lighting and disc brightness remain separately controlled."}},
    {"glow",{"Custom tint for the atmospheric glow. Glow tint mix controls how much of this color replaces the light's hue."}},
    {"glow_mix",{"Blends glow color from the light's tint at 0 to the chosen Glow tint at 1, preserving brightness. Use Glow strength to change its intensity."}},
};

using Index::RendererGroups;
using Index::CelestialGroups;

inline bool fogKey(const std::string& key,const std::string& name){return key=="day_"+name||key=="dusk_"+name||key=="night_"+name;}
constexpr std::array<NorthlightTone::HueBand,NorthlightTone::HueBandCount> HueBands={NorthlightTone::HueBand::Red,NorthlightTone::HueBand::Orange,NorthlightTone::HueBand::Yellow,
    NorthlightTone::HueBand::Green,NorthlightTone::HueBand::Cyan,NorthlightTone::HueBand::Blue,NorthlightTone::HueBand::Magenta};
constexpr std::array<NorthlightTone::SelectiveProperty,3> SelectiveProperties={NorthlightTone::SelectiveProperty::HueShift,NorthlightTone::SelectiveProperty::Saturation,NorthlightTone::SelectiveProperty::Lightness};
constexpr std::array<NorthlightTone::TimeStop,3> GradeTimes={NorthlightTone::TimeStop::Day,NorthlightTone::TimeStop::Dusk,NorthlightTone::TimeStop::Night};
constexpr std::array<const char*,3> TimeTitles={"Day","Dusk","Night"};

const std::map<std::string,const char*> MapLabels={
    {"AhnQiraj", "Ruins of Ahn'Qiraj"},
    {"AhnQirajTemple", "Ahn'Qiraj Temple"},
    {"ArgentTournamentDungeon", "Trial of the Champion"},
    {"ArgentTournamentRaid", "Trial of the Crusader"},
    {"AuchindounDemon", "Auchindoun: Sethekk Halls"},
    {"AuchindounDraenei", "Auchindoun: Auchenai Crypts"},
    {"AuchindounEthereal", "Auchindoun: Mana-Tombs"},
    {"AuchindounShadow", "Auchindoun: Shadow Labyrinth"},
    {"Azeroth", "Eastern Kingdoms"},
    {"Azjol_LowerCity", "Ahn'kahet: The Old Kingdom"},
    {"Azjol_Uppercity", "Azjol-Nerub"},
    {"Blackfathom", "Blackfathom Deeps"},
    {"BlackrockDepths", "Blackrock Depths"},
    {"BlackRockSpire", "Blackrock Spire"},
    {"BlackTemple", "Black Temple"},
    {"BlackwingLair", "Blackwing Lair"},
    {"bladesedgearena", "Blade's Edge Arena"},
    {"CavernsOfTime", "Opening of the Dark Portal"},
    {"ChamberOfAspectsBlack", "The Obsidian Sanctum"},
    {"ChamberofAspectsRed", "The Ruby Sanctum"},
    {"CoilfangDraenei", "Coilfang: The Slave Pens"},
    {"CoilfangMarsh", "Coilfang: The Underbog"},
    {"CoilfangPumping", "Coilfang: The Steamvault"},
    {"CoilfangRaid", "Coilfang: Serpentshrine Cavern"},
    {"DalaranArena", "Dalaran Sewers"},
    {"DalaranPrison", "Violet Hold"},
    {"DeadminesInstance", "Deadmines"},
    {"DeathKnightStart", "Ebon Hold"},
    {"DeeprunTram", "Deeprun Tram"},
    {"DireMaul", "Dire Maul"},
    {"DrakTheronKeep", "Drak'Tharon Keep"},
    {"Expansion01", "Outland"},
    {"GnomeragonInstance", "Gnomeregan"},
    {"GruulsLair", "Gruul's Lair"},
    {"GunDrak", "Gundrak"},
    {"HallsOfReflection", "Halls of Reflection"},
    {"HellfireDemon", "Hellfire Citadel: The Blood Furnace"},
    {"HellfireMilitary", "Hellfire Citadel: The Shattered Halls"},
    {"HellfireRaid", "Magtheridon's Lair"},
    {"HellfireRampart", "Hellfire Citadel: Ramparts"},
    {"HillsbradPast", "The Escape From Durnholde"},
    {"HyjalPast", "The Battle for Mount Hyjal"},
    {"IcecrownCitadel", "Icecrown Citadel"},
    {"IcecrownCitadel5Man", "The Forge of Souls"},
    {"IsleofConquest", "Isle of Conquest"},
    {"Kalimdor", "Kalimdor"},
    {"Karazahn", "Karazhan"},
    {"Mauradon", "Maraudon"},
    {"MoltenCore", "Molten Core"},
    {"MonasteryInstances", "Scarlet Monastery"},
    {"NetherstormBG", "Eye of the Storm"},
    {"Nexus70", "The Nexus"},
    {"Nexus80", "The Oculus"},
    {"NexusRaid", "The Eye of Eternity"},
    {"Northrend", "Northrend"},
    {"NorthrendBG", "Strand of the Ancients"},
    {"OnyxiaLairInstance", "Onyxia's Lair"},
    {"OrgrimmarArena", "The Ring of Valor"},
    {"OrgrimmarInstance", "Ragefire Chasm"},
    {"PVPLordaeron", "Ruins of Lordaeron"},
    {"PVPZone01", "Alterac Valley"},
    {"PVPZone03", "Warsong Gulch"},
    {"PVPZone04", "Arathi Basin"},
    {"PVPZone05", "Nagrand Arena"},
    {"QuarryofTears", "Pit of Saron"},
    {"RazorfenDowns", "Razorfen Downs"},
    {"RazorfenKraulInstance", "Razorfen Kraul"},
    {"SchoolofNecromancy", "Scholomance"},
    {"Shadowfang", "Shadowfang Keep"},
    {"StormwindJail", "Stormwind Stockade"},
    {"Stratholme", "Stratholme"},
    {"Stratholme Raid", "Naxxramas"},
    {"StratholmeCOT", "The Culling of Stratholme"},
    {"SunkenTemple", "Sunken Temple"},
    {"Sunwell5ManFix", "Magister's Terrace"},
    {"SunwellPlateau", "The Sunwell"},
    {"TanarisInstance", "Zul'Farrak"},
    {"TempestKeepArcane", "Tempest Keep: The Arcatraz"},
    {"TempestKeepAtrium", "Tempest Keep: The Botanica"},
    {"TempestKeepFactory", "Tempest Keep: The Mechanar"},
    {"TempestKeepRaid", "Tempest Keep"},
    {"Uldaman", "Uldaman"},
    {"Ulduar70", "Halls of Stone"},
    {"Ulduar80", "Halls of Lightning"},
    {"UlduarRaid", "Ulduar"},
    {"UtgardePinnacle", "Utgarde Pinnacle"},
    {"Valgarde70", "Utgarde Keep"},
    {"WailingCaverns", "Wailing Caverns"},
    {"WintergraspRaid", "Vault of Archavon"},
    {"Zul'gurub", "Zul'Gurub"},
    {"ZulAman", "Zul'Aman"},
};

const char* find(const std::map<std::string,const char*>& m,const std::string& key){auto i=m.find(key);return i==m.end()?nullptr:i->second;}
std::string celestialName(const std::string& key,std::string* body){
    for(const char* prefix:{"sun_","moon_"}){const std::string p=prefix;
        if(key.compare(0,p.size(),p)==0){if(body)*body=p=="sun_"?"Sun":"Moon";const char* name=find(CelestialLabels,key.substr(p.size()));return name?name:key.substr(p.size());}}
    return {};
}
bool mapDefaultSection(const std::string& section){
    return section.size()>8&&section.compare(section.size()-8,8,":default")==0;
}
std::string mapDirectory(const std::string& section){
    return mapDefaultSection(section)?section.substr(0,section.size()-8):std::string();
}
std::string mapGroup(const std::string& map){
    if(map=="Azeroth")return "Eastern Kingdoms";
    if(map=="Kalimdor")return "Kalimdor";
    if(map=="Expansion01")return "Outland";
    if(map=="Northrend")return "Northrend";
    return {};
}
// Expansion01 also contains these verified Azeroth locations; unlisted area roots stay grouped as Outland.
const std::map<std::string,const char*> ExpansionAreaGroups={
    {"3430","Eastern Kingdoms"},{"3433","Eastern Kingdoms"},{"3455","Eastern Kingdoms"},
    {"3487","Eastern Kingdoms"},{"4080","Eastern Kingdoms"},
    {"3479","Kalimdor"},{"3524","Kalimdor"},{"3525","Kalimdor"},{"3557","Kalimdor"},
};
std::string expansionAreaGroup(const std::string& section){
    const auto colon=section.find(':');
    auto area=section.substr(colon+1);
    if(const auto suffix=area.find_first_of("/@");suffix!=area.npos)area.resize(suffix);
    if(const char* group=find(ExpansionAreaGroups,area))return group;
    return "Outland";
}
std::string regionGroup(const std::string& section){
    if(section=="default")return "All regions";
    const auto colon=section.find(':');
    if(colon==section.npos)return "Other profiles";
    const auto map=section.substr(0,colon);
    if(mapDefaultSection(section)){
        if(const auto group=mapGroup(map);!group.empty())return group+" map defaults";
        return "Instance map defaults";
    }
    if(map=="Expansion01")return expansionAreaGroup(section);
    if(const auto group=mapGroup(map);!group.empty())return group;
    if(find(MapLabels,map))return "Instance regions";
    return "Other profiles";
}
int regionGroupOrder(const std::string& group){
    if(group=="All regions")return 0;
    if(group=="Eastern Kingdoms")return 1;
    if(group=="Kalimdor")return 2;
    if(group=="Outland")return 3;
    if(group=="Northrend")return 4;
    if(group=="Eastern Kingdoms map defaults")return 5;
    if(group=="Kalimdor map defaults")return 6;
    if(group=="Outland map defaults")return 7;
    if(group=="Northrend map defaults")return 8;
    if(group=="Instance regions")return 9;
    if(group=="Instance map defaults")return 10;
    return 11;
}
std::string fieldLabel(const Field& f){
    if(f.file==NorthlightSettings::WaterFile&&f.section=="RegionalSlime")return "Regional slime strength";
    if(const char* l=find(Labels,f.key))return l;
    std::string body;const auto name=celestialName(f.key,&body);if(!name.empty())return body+": "+name;
    return f.key;
}
std::string rowLabel(const Field& f){
    if(const char* l=find(ShortLabels,f.key))return l;
    if(f.file==D::Celestial){const auto name=celestialName(f.key,nullptr);if(!name.empty())return name;}
    return fieldLabel(f);
}
std::string regionLabel(const std::string& section){
    if(section=="default")return "All regions (default)";
    if(mapDefaultSection(section)){
        const auto map=mapDirectory(section);const char* name=find(MapLabels,map);
        return std::string(name?name:map.c_str())+" (map default; "+section+")";
    }
    if(const char* zone=find(NorthlightSettings::Regions,section))return std::string(zone)+"  ("+section+")";
    return section;
}
std::string slimeRegionLabel(const std::string& key){
    if(key=="default")return regionLabel(key);
    const auto id=std::to_string(std::stoi(key));
    for(const auto& [section,name]:NorthlightSettings::Regions){
        if(section.substr(section.find(':')+1)==id)return std::string(name)+" ("+id+")";
    }
    return "Area "+id;
}
std::string optionLabel(const Field& f,const std::string& value){
    if(f.file==NorthlightSettings::WaterFile){
        if(f.key=="ReflectionScenery")return value=="0"?"Sky only":"Scenery + sky";
        if(f.key=="ShortReflectionDistance")return value=="0"?"Standard":"Short";
        if(f.key=="ReflectionDistance")return value=="2"?"Far":value=="1"?"Short":"Standard";
        if(f.key=="ReflectionResolution")return value+"%";
        if(f.key=="ReflectionProducer")return Index::reflectionSourceLabel(value);
    }
    if(f.file==D::Quality&&f.key=="AOMethod"&&value=="HBAOPlus")return "HBAO+";
    if(f.file==D::Quality&&f.key=="ShadowProvider")return value=="0"?"Game":"Northlight";
    if(f.file==D::Quality&&f.key=="AutoNormalFilter")return value=="0"?"Legacy":"Filtered";
    if(f.file==D::Renderer&&f.key=="HDRColorSpace")return value=="1"?"HDR10 (Rec.2020 / PQ)":"scRGB (linear Rec.709)";
    if(D::modeField(f))return value=="0"?"Off":value=="1"?"Normal maps":value=="2"?"Normal maps + POM":"Displacement + normals";
    if(f.file==D::Renderer&&f.key=="EngineMode")return value=="accelerated"?"Accelerated":value=="standard"?"Standard":"Off";
    if(f.file==D::Renderer&&f.key=="Backend"){
        if(value=="dxvk")return "DXVK 3";
        if(value=="dxvk2")return "DXVK 2";
        if(value=="native")return "System Direct3D 9";
        if(value=="legacy")return "Existing d3d9.dll (legacy)";
    }
    if(f.file==D::Renderer&&f.key=="NativeGraphicsApi"){
        if(value=="auto")return "Game setting (gxApi)";
        if(value=="vulkan")return "Vulkan";
        if(value=="d3d9ex")return "Direct3D 9Ex";
        if(value=="d3d9")return "Direct3D 9";
    }
    return value;
}
const char* fileName(unsigned file){
    return file<NorthlightSettings::FileCount?NorthlightSettings::FileNames[file]:"?";
}
const char* originText(const std::string& origin){
    if(origin=="f"||origin=="override")return "set in the file";
    if(origin=="l")return "legacy shadow-experiment.ini";
    if(origin=="p")return "preset";
    if(origin=="d")return "default";
    if(origin=="inherited")return "inherited";
    return origin.c_str();
}
double number(const std::string& s,double fallback=0){char* end=nullptr;const double v=std::strtod(s.c_str(),&end);return end!=s.c_str()&&std::isfinite(v)?v:fallback;}
bool integral(const Field& f){return number(f.step,1)>=1&&std::floor(number(f.low))==number(f.low)&&std::floor(number(f.high))==number(f.high);}
int decimals(const Field& f){const double step=number(f.step,1);if(step>=1)return 0;return std::clamp(int(std::ceil(-std::log10(step)-1e-9)),0,4);}
double quantize(const Field& f,double v){
    const double lo=number(f.low),hi=number(f.high),step=number(f.step,0);
    if(step>0)v=lo+std::round((v-lo)/step)*step;
    return std::clamp(v,std::min(lo,hi),std::max(lo,hi));
}
std::string text(const Field& f,double v){char b[64];std::snprintf(b,sizeof b,"%.*f",decimals(f),quantize(f,v));return b;}
ImU32 u32(const ImVec4& c){return ImGui::ColorConvertFloat4ToU32(c);}
// Right-aligns the next item of the given width on the current line.
void alignRight(float width){const float x=ImGui::GetCursorPosX()+ImGui::GetContentRegionAvail().x-width;ImGui::SameLine(0,0);ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(),x));}
float buttonWidth(const char* label){return ImGui::CalcTextSize(label).x+ImGui::GetStyle().FramePadding.x*2;}
} // namespace

struct SettingsPanel::State : Index::PanelUI {
    using Service=NorthlightSettings::Service;
    enum class Confirm { None, Preset, Factory };
    std::shared_ptr<Service> service;
    std::string hotkey;
    std::shared_ptr<const NorthlightSettings::Snapshot> snapshot;
    NorthlightSettings::Status status;
    D::Draft draft;
    SettingsPanel::CalibrationDraw calibrationDraw;
    bool vulkan=false;
    std::string graphicsApi;                     // header label; empty = VULKAN/D3D9 from `vulkan`
    std::string hostUnavailableReason;           // layer host: replaces the generic Vulkan sentence
    void (*hostDiagnostics)(float scale)=nullptr; // layer host: extra section on the Diagnostics page
    void (*hostLightEmitters)(float scale)=nullptr; // layer host: Light emitters tuner on the Lighting page
    bool calibrationBackendReady=true;
    struct Patch{State* owner;float rect[4],color[4];};std::deque<Patch> calibrationPatches;
    bool calibrationOpen=false,calibrationLarge=false;float calibrationPeak=1000;
    std::map<std::string,std::vector<std::pair<std::string,std::string>>> displayDrafts;
    std::map<std::string,std::array<float,3>> live;   // a slider or colour being dragged: committed on release
    bool wantSnapshot=false,wantPreview=false,wantClear=false,previewing=false,saving=false,awaitingSnapshot=false;
    std::uint64_t commitSerial=0,appearancePresetSerial=0;
    bool appearancePresetDeleteModal=false,deletingAppearancePreset=false;
    bool applyingIntroduction=false,previewingIntroduction=false;
    ImVec2 welcomeCenter{.5f,.5f};
    std::string introductionError,introductionPalette;
    std::string appearancePresetToDelete,savedLook;
    std::string region="default",note;                 // region: the selected key in the shared picker
    struct RegionChoice { std::string key,appearance,shadow,slime,label,group,search; };
    const NorthlightSettings::Snapshot* regionChoicesSnapshot=nullptr;
    std::vector<RegionChoice> regionChoices;
    std::array<char,128> regionFilter{};
    int regionMap=0,editTime=0;
    bool levelSliders=false;
    struct SearchEntry { Page page;std::string title,path,words,key;const Field* field=nullptr;const char* action=nullptr; };
    std::vector<SearchEntry> searchEntries;
    std::vector<std::size_t> searchResults;
    bool searchDirty=true;
    std::string searchQuery,searchField;
    const char* searchAction=nullptr;
    int searchSelected=0;
    bool searchScroll=false;
    enum class CurveDrag {None,Point,HandleIn,HandleOut};
    int curveChannel=0,selectedPoint=-1,selectedBand=0;
    CurveDrag curveDrag=CurveDrag::None;
    NorthlightTone::PointList curvePoints;   // the curve under the mouse while it is dragged
    std::string curveShown;                  // the curve the selection belongs to
    ImVec2 curveDragOffset{};
    bool curveDragged=false;
    double nextCurvePreview=0;
    bool compareRequested=false,comparing=false;
    mutable const NorthlightSettings::Snapshot* pageFieldsSnapshot=nullptr;
    mutable std::array<std::vector<const Field*>,std::size_t(Page::Count)> pageFieldCache;
    std::vector<Index::Mask> fieldPages;
    std::vector<std::size_t> restartFields;
    unsigned savedOverrides=0;
    std::vector<bool> basicFields;
    std::map<std::string,std::vector<const Field*>> skyByRegion;
    bool initialPins=true;
    bool comparingSaved=false;
    double nextSliderPreview=0;
    NorthlightMemoryProfile::Snapshot memorySnapshot;
    uint64_t memoryReadAt=0;
    std::string presetChoice;bool presetCelestial=false,presetRange=false;   // the preset dialog
    Confirm confirm=Confirm::None;
    int captureTarget=0;
    float scale=1;
    NorthlightPerformance::Adapter monitorAdapter;
    std::unique_ptr<NorthlightPerformance::HardwareSampler> hardwareSampler;
    NorthlightPerformance::Hardware hardware;
    NorthlightPerformance::Timing timing;
    std::array<std::string,6> monitorSummary;bool monitorBoardMemory=false;
    uint64_t monitorReadAt=0;bool monitoringHud=false;NorthlightPerformance::FamilyTimes familyGpuMaxMs{},familyCpuMaxMs{};

    bool locked()const{return saving||awaitingSnapshot||deletingAppearancePreset||!snapshot;}
    // ---- Service ----
    void poll(){
        if(!service)return;
        if(wantSnapshot&&!applyingIntroduction&&service->requestSnapshot())wantSnapshot=false;
        if(auto latest=service->snapshot();latest&&latest!=snapshot){
            const bool moved=snapshot&&snapshot->hdrProfile!=latest->hdrProfile;
            std::vector<std::pair<std::string,std::string>> restore;
            if(moved){auto& previous=displayDrafts[snapshot->hdrProfile];previous.clear();
                for(const auto& change:draft.changes())if(change.first.rfind("R\tHDR.",0)==0)previous.push_back(change);else restore.push_back(change);
                const auto& current=displayDrafts[latest->hdrProfile];restore.insert(restore.end(),current.begin(),current.end());draft.clear();live.clear();}
            // Search is populated lazily. Several commits may replace a snapshot
            // between searches and the allocator can reuse its address.
            searchEntries.clear();searchResults.clear();searchDirty=true;
            snapshot=latest;draft.bind(&snapshot->fields);
            // Preset filenames can differ in case from the built-in button labels.
            if(const auto* palette=draft.field(D::Celestial,"Appearance","Palette"))
                introductionPalette=NorthlightSettings::canonicalOption(palette->saved,"Default,Vibrant,Atmospheric");
            indexSections();
            if(moved){for(const auto& change:restore)for(const auto& field:snapshot->fields)if(field.id()==change.first){draft.set(field,change.second);break;}wantPreview=true;}
            if(awaitingSnapshot){draft.clear();live.clear();awaitingSnapshot=false;}
            refreshRegionChoices();
        }
        status=service->status();
        if(saving&&status.serial>commitSerial&&status.state!=NorthlightSettings::Status::State::Busy){
            saving=false;
            if(applyingIntroduction){
                applyingIntroduction=false;
                if(!service->needsIntroduction()){
                    previewingIntroduction=false;
                    introduction.restartAfterSave=status.restartRequired;
                    introduction.finish();
                }else{
                    cancelIntroductionPreview();
                    introductionError=status.state==NorthlightSettings::Status::State::Error?status.message:
                        "Could not apply the preset. Please try again.";
                    wantSnapshot=true;
                }
            }else if(status.state==NorthlightSettings::Status::State::Saved){if(snapshot)displayDrafts.erase(snapshot->hdrProfile);awaitingSnapshot=true;wantSnapshot=true;previewing=false;wantPreview=false;}
        }
        if(deletingAppearancePreset&&status.serial>appearancePresetSerial&&status.state!=NorthlightSettings::Status::State::Busy){
            deletingAppearancePreset=false;
            if(status.state==NorthlightSettings::Status::State::Saved)savedLook=status.message;
            else note=status.message;
        }
        if(wantClear&&!saving&&service->clearPreview()){wantClear=false;previewing=false;}
        if(wantPreview&&!saving&&!wantClear&&!comparingSaved){
            auto pending=changes();
            if(comparing)if(const Field* strength=draft.field(D::Celestial,appearanceRegion(),"tone_curve_strength")){
                const auto id=strength->id();
                pending.erase(std::remove_if(pending.begin(),pending.end(),[&](const auto& c){return c.id==id;}),pending.end());
                pending.push_back({id,"0"});
            }
            if(service->preview(std::move(pending))){wantPreview=false;previewing=comparing||!draft.empty();}
        }
    }
    std::vector<NorthlightSettings::Change> changes()const{
        std::vector<NorthlightSettings::Change> out;for(auto& c:draft.changes())out.push_back({c.first,c.second});return out;
    }
    void edited(const Field& f){note.clear();savedLook.clear();if(f.apply==ApplyMode::FrameBoundary)wantPreview=true;}
    static bool hasRegionMode(const Field& f){
        return f.section=="RegionalSlime"||fogKey(f.key,"fog_tint_strength")||f.key=="shadow_contrast"||f.key=="tone_curve_strength";
    }
    void set(const Field& f,const std::string& value){
        if(hasRegionMode(f))draft.pin(f,value);
        else draft.set(f,value);
        edited(f);
    }
    void inherit(const Field& f){if(!D::canInherit(f))return;draft.inherit(f);live.erase(f.id());edited(f);}
    void save(){
        if(!service||!snapshot||draft.empty()||locked())return;
        const auto serial=service->status().serial;
        if(service->commit(snapshot->revision,changes())){saving=true;commitSerial=serial;note.clear();savedLook.clear();}
        else note="The settings service is busy; try again in a moment.";
    }
    // The saved name of one of the player's own looks, matched without regard to letter case; empty if there is none.
    std::string ownAppearancePreset(const std::string& name)const{
        const Field* palette=draft.field(D::Celestial,"Appearance","Palette");
        if(!palette||NorthlightAppearancePresets::packaged(name))return {};
        const auto listed=NorthlightSettings::canonicalOption(name,palette->options);
        std::istringstream options(palette->options);std::string option;
        while(std::getline(options,option,','))if(option==listed)return listed;
        return {};
    }
    void deleteAppearancePreset(){
        if(!service||!snapshot||locked()||appearancePresetToDelete.empty())return;
        // The service returns a saved choice to Default; an unsaved choice of this look is the draft's to give up.
        if(const Field* palette=draft.field(D::Celestial,"Appearance","Palette"))
            if(draft.edited(*palette)&&NorthlightSettings::lower(draft.effective(*palette))==NorthlightSettings::lower(appearancePresetToDelete)){draft.set(*palette,draft.saved(*palette));edited(*palette);}
        const auto serial=service->status().serial;
        if(service->deletePreset(appearancePresetToDelete,snapshot->revision)){deletingAppearancePreset=true;appearancePresetSerial=serial;note.clear();savedLook.clear();}
        else{note="The settings service is busy; try again in a moment.";}
    }
    void revert(){draft.clear();live.clear();wantPreview=false;wantClear=true;note.clear();savedLook.clear();}
    std::vector<const Field*> fields(unsigned file,const std::string* section=nullptr)const{
        std::vector<const Field*> out;if(!snapshot)return out;
        for(const auto& f:snapshot->fields)if(f.file==file&&f.available&&(!section||f.section==*section))out.push_back(&f);
        return out;
    }

    // ---- Rows ----
    void marker(const Field& f){
        const float h=ImGui::GetFrameHeight(),r=std::max(2.5f,h*0.15f);
        const ImVec2 p=ImGui::GetCursorScreenPos(),c(p.x+r+1,p.y+h*0.5f);
        ImDrawList* dl=ImGui::GetWindowDrawList();
        if(draft.edited(f))dl->AddCircleFilled(c,r,u32(Color::Edited));
        else if(draft.overrides(f))dl->AddCircleFilled(c,r,u32(Color::Accent));
        else dl->AddCircle(c,r,u32(Color::Muted),0,std::max(1.f,scale));
        ImGui::Dummy(ImVec2(2*r+2,h));ImGui::SameLine(0,ImGui::GetStyle().ItemInnerSpacing.x);
    }
    void tooltip(const Field& f,D::Block block,const std::string& missing){
        if(!ImGui::BeginTooltip())return;
        ImGui::PushTextWrapPos(ImGui::GetFontSize()*30);
        ImGui::TextUnformatted(fieldLabel(f).c_str());
        auto help=Help.find(f.key);
        if(help==Help.end()&&f.file==D::Celestial)help=Help.find(f.key.substr(f.key.find('_')+1));
        if(vulkan&&f.key=="NativeGraphicsApi"){
            ImGui::Spacing();
            ImGui::TextWrapped("This session is running Vulkan. The selection takes effect after restart when no graphics API is specified on the command line.");
        }else if(vulkan&&f.key=="ExperimentalHDR"){
            ImGui::Spacing();
            ImGui::TextWrapped("Uses an scRGB swapchain when Windows HDR is enabled for this display and the Vulkan device supports it.");
        }else if(vulkan&&f.key=="RainDropSize"){
            ImGui::Spacing();
            ImGui::TextWrapped("Changes the width of native rain streaks in the world. 100%% keeps the original width.");
        }else if(vulkan&&f.key=="WeatherMemory"){
            ImGui::Spacing();
            ImGui::TextWrapped("Uses weather type and intensity from the client. When off, submitted rain and snow particles drive the effects.");
        }else if(vulkan&&f.key=="SpellLayer"){
            ImGui::Spacing();
            ImGui::TextWrapped("Enables separate fog treatment for supported native spell, ribbon and particle shaders.");
        }else if(vulkan&&f.key=="StreamFramesAhead"){
            ImGui::Spacing();
            ImGui::TextWrapped("Sets the number of Vulkan frame slots. Fewer slots can reduce input latency. Takes effect after restart.");
        }else if(vulkan&&f.key=="StreamOcclusionLocal"){
            ImGui::Spacing();
            ImGui::TextWrapped("Reuses the newest completed Vulkan visibility result while the next measurement is pending. Takes effect after restart.");
        }else if(vulkan&&f.key=="ReplayJobs"){
            ImGui::Spacing();
            ImGui::TextWrapped("Updates and ranks captured spell and equipment lights on a worker while opaque lighting is recorded.");
        }else if(vulkan&&f.key=="CommandStream"){
            ImGui::Spacing();
            ImGui::TextWrapped("Submits recorded Vulkan commands and presents frames on a separate thread. Takes effect after restart.");
        }else if(vulkan&&f.key=="StreamFrameSkip"){
            ImGui::Spacing();
            ImGui::TextWrapped("Skips an occasional display update if the previous present is still on the submission thread. Scene updates and GPU queries still run.");
        }else if(vulkan&&f.key=="ActorShadowBudgetMiB"){
            ImGui::Spacing();
            ImGui::TextWrapped("Limits the geometry referenced by character shadow draws for each light. Keeps the closest complete characters and their equipment. 0 removes the limit.");
        }else if(vulkan&&f.key=="CaptureBudgetMiB"){
            ImGui::Spacing();
            ImGui::TextWrapped("Limits the geometry, pose and material data captured for animated characters in dynamic GI probes.");
        }else if(vulkan&&f.key=="DiagReplayProbe"){
            ImGui::Spacing();
            ImGui::TextWrapped("Samples the primary directional M2 batches in full, state-only and CPU-only windows. Logs both the live and replay CPU times.");
        }else if(help!=Help.end())for(const char* line:help->second){ImGui::Spacing();ImGui::TextWrapped("%s",line);}
        ImGui::Separator();
        ImGui::TextColored(Color::Muted,"%s  [%s]  %s",fileName(f.file),f.section.c_str(),f.key.c_str());
        const auto shown=draft.effective(f);
        ImGui::Text("Value: %s%s",shown.c_str(),draft.edited(f)?"  (unsaved)":"");
        if(f.key=="NativeGraphicsApi")
            ImGui::Text("Saved: %s   Startup selection: %s",optionLabel(f,draft.saved(f)).c_str(),optionLabel(f,f.active).c_str());
        else
            ImGui::Text("Saved: %s   Running: %s",draft.saved(f).c_str(),f.available?f.active.c_str():"unavailable");
        const Field* base=f.file==D::ShadowRange&&f.section!="default"?draft.field(D::ShadowRange,"default",f.key):nullptr;
        const auto inherited=base?draft.effective(*base):f.inherited;
        if(f.file!=NorthlightSettings::WaterFile||f.section!="RegionalSlime")
            ImGui::Text("Factory: %s   Inherits: %s",f.factory.c_str(),inherited.c_str());
        ImGui::TextColored(Color::Muted,"Source: %s%s",originText(f.origin),draft.overrides(f)?"":" - not written to the file");
        ImGui::Spacing();
        if(f.key=="NativeGraphicsApi")ImGui::TextColored(Color::Restart,"Applies the next time you start the game without a graphics API launch flag.");
        else if(f.apply==ApplyMode::OnSave)ImGui::TextColored(Color::Good,"Takes effect when you save.");
        else if(f.apply==ApplyMode::Restart)ImGui::TextColored(Color::Restart,draft.restartPending(f)?"Requires a game restart: the running renderer still uses %s.":"Requires a game restart.%s",draft.restartPending(f)?f.active.c_str():"");
        if(block==D::Block::Unavailable){
            const char* reason=f.key=="ModelNormalSampleGrid"?"Available with the standalone native D3D9 or packaged DXVK proxy.":
                vulkan&&f.key=="ColdLampBounds"?"Uses the Direct3D 9 caster replay budget.":
                vulkan?(hostUnavailableReason.empty()?"Requires support from the Vulkan device and the matching Northlight shader package.":hostUnavailableReason.c_str()):"Not available in this installation.";
            ImGui::TextColored(Color::Bad,"%s",reason);
        }
        else if(block==D::Block::NeedsHdr)ImGui::TextColored(Color::Bad,"Enable HDR first.");
        else if(block==D::Block::NeedsManual)ImGui::TextColored(Color::Muted,"Choose Manual peak mode to edit this value.");
        else if(block==D::Block::NeedsKey){const char* l=find(Labels,missing);ImGui::TextColored(Color::Bad,"Requires: %s",l?l:missing.c_str());}
        if(D::canInherit(f)&&block==D::Block::None)ImGui::TextColored(Color::Muted,"Right-click: restore the inherited value.");
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
    // After each item of a row (label, badge, control): its tooltip, and right-click restores the inherited value.
    void interact(const Field& f,D::Block block,const std::string& missing){
        if(!ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))return;
        if(block==D::Block::None&&!locked()&&ImGui::IsMouseClicked(ImGuiMouseButton_Right))inherit(f);
        if(!ImGui::IsAnyItemActive()&&ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip|ImGuiHoveredFlags_AllowWhenDisabled))tooltip(f,block,missing);
    }
    void settle(const Field& f){
        auto i=live.find(f.id());if(i==live.end()||ImGui::IsItemActive())return;
        std::string value;
        if(f.kind=="rgb"){for(unsigned c=0;c<3;++c)value+=(c?",":"")+text(f,i->second[c]);}
        else value=integral(f)?std::to_string(int(std::lround(quantize(f,i->second[0])))):text(f,i->second[0]);
        live.erase(i);set(f,value);
    }
    void control(const Field& f){
        const std::string id=f.id(),value=draft.effective(f);
        if(f.file==D::Quality&&f.key=="SpellLayerClasses"){
            int mask=int(number(value));
            const char* names[]={"Additive","Alpha","Multiply","Other"};
            int count=0;
            for(unsigned i=0;i<std::size(names);++i)if(mask&(1<<i))++count;
            const auto summary=count==4?std::string("All types"):std::to_string(count)+" selected";
            ImGui::SetNextItemWidth(-FLT_MIN);
            if(ImGui::BeginCombo("##value",summary.c_str())){
                for(unsigned i=0;i<std::size(names);++i){
                    const int bit=1<<i;
                    ImGui::BeginDisabled(mask==bit);
                    if(ImGui::Selectable(names[i],(mask&bit)!=0,ImGuiSelectableFlags_NoAutoClosePopups)){
                        mask^=bit;set(f,std::to_string(mask));
                    }
                    ImGui::EndDisabled();
                }
                ImGui::EndCombo();
            }
            return;
        }
        if(f.file==D::Quality&&f.key=="CelestialStyle"){
            bool forever=value=="Forever";
            if(Index::skyStyle(forever))set(f,NorthlightQuality::celestialStyleName(forever));
            return;
        }
        // The two reflection modes are stored as an enum for compatibility.
        if(f.kind=="check"||(f.file==NorthlightSettings::WaterFile&&f.key=="ReflectionScenery")){
            bool on=value=="1";
            ImGui::SetCursorPosX(ImGui::GetCursorPosX()+std::max(0.f,ImGui::GetContentRegionAvail().x-1.48f*ImGui::GetFrameHeight()));
            if(Index::toggle("##value",on))set(f,on?"1":"0");
            return;
        }
        if(f.kind!="curve")ImGui::SetNextItemWidth(-FLT_MIN);
        if(D::modeField(f)||f.kind=="enum"){
            const auto options=D::modeField(f)?D::modeOptions(f):D::split(f.options);
            if(ImGui::BeginCombo("##value",optionLabel(f,value).c_str())){
                for(const auto& o:options){const bool selected=o==value;if(ImGui::Selectable(optionLabel(f,o).c_str(),selected)&&!selected)set(f,o);if(selected)ImGui::SetItemDefaultFocus();}
                ImGui::EndCombo();
            }
            return;
        }
        if(f.kind=="curve"){
            std::array<char,513> curve{};std::snprintf(curve.data(),curve.size(),"%s",value.c_str());
            if(ImGui::InputText("##value",curve.data(),curve.size(),ImGuiInputTextFlags_EnterReturnsTrue)){
                std::array<float,NorthlightTone::CurveWords> points{};
                if(const char* error=NorthlightTone::parseCurve(curve.data(),points))note=error;
                else set(f,NorthlightTone::curveText(points.data()));
            }
            return;
        }
        auto held=live.find(id);
        const float lo=float(number(f.low)),hi=float(number(f.high));
        if(f.kind=="rgb"){
            float c[3]={0,0,0};
            if(held!=live.end())for(unsigned i=0;i<3;++i)c[i]=held->second[i];
            else{const auto parts=D::split(value);for(unsigned i=0;i<3&&i<parts.size();++i)c[i]=float(number(parts[i]));}
            ImGuiColorEditFlags flags=ImGuiColorEditFlags_Float|ImGuiColorEditFlags_NoOptions|ImGuiColorEditFlags_NoAlpha|ImGuiColorEditFlags_DisplayRGB|ImGuiColorEditFlags_InputRGB;
            if(hi>1)flags|=ImGuiColorEditFlags_HDR;
            if(ImGui::ColorEdit3("##value",c,flags)){for(float& x:c)x=std::clamp(x,lo,hi);live[id]={c[0],c[1],c[2]};}
            settle(f);return;
        }
        if(integral(f)){
            int v=held!=live.end()?int(std::lround(held->second[0])):int(std::lround(number(value,lo)));
            if(f.key==NorthlightSettings::NativeFarClipOverride){
                const int step=NorthlightSettings::DrawDistanceStep;
                int stop=v/step;
                if(sliders.draw(stop,0,int(hi)/step,"%d yd",false,step))
                    live[id]={float(stop*step),0,0};
            }else if(sliders.draw(v,int(lo),int(hi),"%d"))live[id]={float(v),0,0};
        }else{
            float v=held!=live.end()?held->second[0]:float(number(value,lo));char format[16];std::snprintf(format,sizeof format,"%%.%df",decimals(f));
            if(sliders.draw(v,lo,hi,format))live[id]={v,0,0};
        }
        // Preview the draft at a bounded rate during a drag. Text edits still
        // commit on release, and restart-only fields never enter live preview.
        if(ImGui::IsItemActive()&&ImGui::IsMouseDragging(ImGuiMouseButton_Left)&&!ImGui::GetIO().WantTextInput){
            const auto i=live.find(id);
            if(i!=live.end()&&f.apply==ApplyMode::FrameBoundary){
                const auto value=text(f,i->second[0]);
                if(ImGui::GetTime()>=nextSliderPreview){
                    nextSliderPreview=ImGui::GetTime()+.05;
                    set(f,value);
                }
            }
        }
        settle(f);
    }
    // One table row: marker, label (amber while edited, "R" for restart-only keys), control.
    void row(const Field& f,const char* label=nullptr){
        if(!f.available)return;
        std::string missing;const auto block=D::blocked(draft,f,missing,vulkan);
        ImGui::PushID(f.id().c_str());
        ImGui::TableNextRow();ImGui::TableSetColumnIndex(0);
        marker(f);
        ImGui::AlignTextToFramePadding();
        const std::string name=label?label:rowLabel(f);
        const bool hit=!searchField.empty()&&searchField==f.id();
        const float badge=f.apply==ApplyMode::Restart?ImGui::GetFontSize()*1.7f:0;
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+std::max(20.f,ImGui::GetContentRegionAvail().x-badge));
        if(hit)ImGui::TextColored(Color::Accent,"%s",name.c_str());
        else if(block!=D::Block::None)ImGui::TextDisabled("%s",name.c_str());
        else if(draft.edited(f))ImGui::TextColored(Color::Edited,"%s",name.c_str());
        else ImGui::TextUnformatted(name.c_str());
        ImGui::PopTextWrapPos();
        if(hit)jumpTo(f);
        interact(f,block,missing);
        if(f.apply==ApplyMode::Restart){ImGui::SameLine(0,ImGui::GetStyle().ItemInnerSpacing.x*2);ImGui::TextColored(draft.restartPending(f)?Color::Restart:Color::Muted,"R");interact(f,block,missing);}
        ImGui::TableSetColumnIndex(1);
        ImGui::BeginDisabled(block!=D::Block::None||locked());
        control(f);
        ImGui::EndDisabled();
        interact(f,block,missing);
        ImGui::TableSetColumnIndex(2);
        if(fieldPages[&f-snapshot->fields.data()]!=Index::bit(Page::Overview))
            Index::pinButton(navigation,f.id());
        ImGui::PopID();
    }
    bool beginRows(const char* id){return Index::beginRows(id);}
    // The header, master switch and rows share a single disclosure level.
    void group(const Group& g,const std::map<std::string,const Field*>& byKey,std::map<std::string,bool>& used){
        auto take=[&](const char* list){std::vector<const Field*> out;for(const auto& k:words(list)){auto i=byKey.find(k);if(i!=byKey.end()&&i->second->available&&!used[k]){out.push_back(i->second);used[k]=true;}}return out;};
        const Field* master=nullptr;
        if(g.master){auto i=byKey.find(g.master);if(i!=byKey.end()&&i->second->available&&!used[g.master]){master=i->second;used[g.master]=true;}}
        const auto main=take(g.fields),advanced=take(g.advanced);
        auto& view=groups();
        if(!master&&main.empty()&&(!navigation.advanced||advanced.empty()))return;
        ImGui::PushID(g.id);
        ImGui::Spacing();
        std::vector<const Field*> all=main;if(navigation.advanced)all.insert(all.end(),advanced.begin(),advanced.end());if(master)all.insert(all.begin(),master);
        const float h=ImGui::GetFrameHeight(),spacing=ImGui::GetStyle().ItemSpacing.x;
        const float right=buttonWidth("Reset")+(master?2.48f*h+2*spacing:0);
        const float room=ImGui::GetContentRegionAvail().x-right-spacing;
        const bool fit=room>=ImGui::CalcTextSize(g.title).x+h;
        const bool foldable=!main.empty()||(navigation.advanced&&!advanced.empty());
        const bool reveal=searchScroll&&std::any_of(all.begin(),all.end(),[&](const Field* f){return f->id()==searchField;});
        const bool disclosure=foldable&&view.canFold;
        const bool expanded=!disclosure||view.heading(g.title,reveal);
        if(!disclosure){ImGui::AlignTextToFramePadding();ImGui::TextColored(Index::Ice,"%s",g.title);view.destination(g.title);}
        if(fit)alignRight(right);
        bool resettable=false;for(const Field* f:all)if(D::canInherit(*f))resettable=true;
        ImGui::BeginDisabled(!resettable||locked());
        if(ImGui::SmallButton("Reset"))for(const Field* f:all)if(D::canInherit(*f)){draft.inherit(*f);live.erase(f->id());edited(*f);}
        ImGui::EndDisabled();
        Index::hint("Restore the inherited values of this group.");
        if(master){
            std::string missing;const auto block=D::blocked(draft,*master,missing,vulkan);
            ImGui::PushID(master->id().c_str());
            ImGui::SameLine();
            ImGui::BeginDisabled(block!=D::Block::None||locked());
            bool on=draft.effective(*master)=="1";
            if(Index::toggle("##value",on))set(*master,on?"1":"0");
            jumpTo(*master);
            ImGui::EndDisabled();
            interact(*master,block,missing);
            ImGui::SameLine();
            Index::pinButton(navigation,master->id());
            ImGui::PopID();
        }
        ImGui::Separator();
        if(!expanded){ImGui::PopID();return;}
        if(foldable&&beginRows("rows")){
            for(const Field* f:main)row(*f);
            if(navigation.advanced)for(const Field* f:advanced)row(*f);
            ImGui::EndTable();
        }
        if(std::strcmp(g.id,"sky")==0&&!main.empty()){
#ifdef _WIN64
            const auto* enabled=draft.quality("CelestialEffects");
            if(enabled&&draft.effective(*enabled)=="0"&&(byKey.count("TreeCanopy")||byKey.count("TreeCrown")))
                W::hint("Tree lighting requires Enhanced sun, moon & sky.");
#else
            const auto* sky=draft.quality("CelestialStyle");
            const auto* enabled=draft.quality("CelestialEffects");
            if(sky&&enabled&&(draft.effective(*sky)!="Forever"||draft.effective(*enabled)=="0")&&
               (byKey.count("TreeCanopy")||byKey.count("TreeCrown")))
                W::hint("Tree lighting requires Enhanced sun, moon & sky and the Forever sky style.");
#endif
            if(navigation.advanced)W::hint("Forever uses custom orbit and horizon size curves.");
        }
        if(std::strcmp(g.id,"local")==0){
            const auto* total=draft.quality("LocalLightLimit");const auto* shadow=draft.quality("PointShadowLimit");
            const auto* lamps=draft.quality("LocalLights");const auto* maps=draft.quality("PointShadows");const auto* world=draft.quality("WorldShadows");
            if(total&&shadow&&lamps&&maps&&world){const unsigned count=draft.effective(*lamps)=="1"?unsigned(number(draft.effective(*total))):0;
                const unsigned shaded=draft.effective(*maps)=="1"&&draft.effective(*world)=="1"?std::min(count,unsigned(number(draft.effective(*shadow)))):0;
                ImGui::TextColored(Color::Muted,"Up to %u local lights; up to %u with shadows.",count,shaded);}
        }
        ImGui::PopID();
    }
    void loose(const char* id,const std::vector<const Field*>& rest){
        if(rest.empty())return;
        ImGui::Spacing();
        if(beginRows(id)){for(const Field* f:rest)row(*f);ImGui::EndTable();}
    }

    // ---- Pages ----
    // Quality keys without an assigned group stay accessible in Renderer fine tuning.
    std::vector<const Field*> unsortedQuality()const{
        std::vector<std::string> known{"Preset","Effects"};
        for(const auto& s:QualitySections)for(auto& k:sectionKeys(s))known.push_back(k);
        std::vector<const Field*> out;for(const Field* f:fields(D::Quality))if(!Index::configOnly(f->key)&&std::find(known.begin(),known.end(),f->key)==known.end())out.push_back(f);
        return out;
    }
    const Field* waterHostSwitch()const{
        return draft.field(NorthlightSettings::WaterHostFile,"WaterIntegration","Enable");
    }
    std::vector<const Field*> quickToggles()const{
        std::vector<const Field*> quick;
        for(const std::string& key:words(QuickKeys)){
            const auto* f=key=="Enable"?waterHostSwitch():draft.quality(key);
            if(f&&f->available&&!navigation.pinned(f->id()))quick.push_back(f);
        }
        return quick;
    }
    // A single restart-only field backs every shortcut. Unsupported hosts have no row.
    const Field* engineMode()const{
        const auto* f=draft.field(D::Renderer,"Renderer","EngineMode");
        return f&&f->available?f:nullptr;
    }
    void engineControls(){
        if(const auto* mode=engineMode()){
            titled("Game engine",{mode});
            if(draft.restartPending(*mode)){
                const std::string status="Running now: "+optionLabel(*mode,mode->active)+
                    (draft.edited(*mode)?". Save and restart the game to switch modes.":". Restart the game to switch modes.");
                W::hint(status.c_str());
            }else W::hint("Save and restart the game to apply a new engine mode.");
        }
    }
    void engineLink(){
        if(const auto* mode=engineMode()){
            const auto label="Engine mode: "+optionLabel(*mode,draft.effective(*mode))+"  /  Edit on Overview";
            if(ImGui::Button(label.c_str())){
                navigation.visit(Page::Overview);clearTarget();searchField=mode->id();searchScroll=true;
            }
        }
    }
    // Register each field once. Overview shortcuts never own a second copy, so
    // resetting the page cannot reset pinned values, water or startup options.
    std::vector<const Field*> buildPageFields(Page p)const{
        std::vector<const Field*> out;
        auto add=[&](const Field* f){if(f&&f->available)out.push_back(f);};
        for(const auto& k:Index::qualityKeys(p))add(draft.quality(k));
        if(p==Page::Overview){
            add(engineMode());
            add(draft.field(D::Celestial,"Appearance","Palette"));
        }else if(p==Page::Lighting){
            for(const auto* f:fields(D::ShadowRange))add(f);
        }else if(p==Page::Water){
            add(waterHostSwitch());
            const auto* distance=draft.waterReflectionDistance();
            for(const auto* f:fields(NorthlightSettings::WaterFile)){
                if((f->key=="ReflectionDistance"||f->key=="ShortReflectionDistance")&&f!=distance)continue;
                add(f);
            }
        }else if(p==Page::Atmosphere||p==Page::Grading){
            for(const auto* f:fields(D::Celestial)){
                if(f->section=="Appearance")continue;
                const bool grade=f->key=="tone_curve_strength"||NorthlightTone::gradeBindings().count(f->key);
                if(grade==(p==Page::Grading))add(f);
            }
        }else if(p==Page::Renderer){
            for(const auto* f:fields(D::Renderer))if(f->key!="EngineMode")add(f);
            for(const auto* f:unsortedQuality())add(f);
        }
        return out;
    }
    const std::vector<const Field*>& pageFields(Page p)const{
        if(pageFieldsSnapshot!=snapshot.get()){
            for(const auto& info:Pages)pageFieldCache[unsigned(info.page)]=buildPageFields(info.page);
            pageFieldsSnapshot=snapshot.get();
        }
        return pageFieldCache[unsigned(p)];
    }
    // A snapshot can have tens of thousands of regional fields. Only edited,
    // restart-only and pinned entries are consulted while drawing the index.
    void indexSections(){
        const auto& fields=snapshot->fields;
        fieldPages.assign(fields.size(),0);
        basicFields.assign(fields.size(),false);
        skyByRegion.clear();
        Index::Mask visible=Index::bit(Page::Performance)|Index::bit(Page::Diagnostics),basic=0;
        for(const auto& item:Pages){
            const auto& entries=pageFields(item.page);
            const auto mask=Index::bit(item.page);
            if(!entries.empty())visible|=mask;
            // A regional key may have hundreds of instances. Classify it once.
            std::map<std::string,bool> levels;
            for(const auto* f:entries){
                const auto i=f-fields.data();
                fieldPages[i]=mask;
                if(item.page==Page::Atmosphere&&f->file==D::Celestial)
                    skyByRegion[f->section].push_back(f);
                auto [it,first]=levels.try_emplace(f->key,false);
                if(first)it->second=Index::basicField(item.page,f->key);
                basicFields[i]=it->second;
                if(it->second)basic|=mask;
            }
            pageGroups[unsigned(item.page)].destinations.clear();
            pageGroups[unsigned(item.page)].canFold=item.page==Page::Lighting||
                item.page==Page::Atmosphere||item.page==Page::Water||item.page==Page::Renderer;
        }
        navigation.filter(visible,basic);
        savedOverrides=0;restartFields.clear();
        for(std::size_t i=0;i<fields.size();++i){
            if(!fieldPages[i])continue;
            if(fields[i].overrideValue!="~")++savedOverrides;
            if(fields[i].apply==ApplyMode::Restart&&fields[i].available)restartFields.push_back(i);
        }
        auto& pins=navigation.pins;
        if(initialPins){
            for(const char* key:{"GIStrength","ShadowStrength","AOStrength"})
                if(const auto* f=draft.quality(key))pins.push_back(f->id());
            initialPins=false;
        }
        pins.erase(std::remove_if(pins.begin(),pins.end(),[&](const std::string& id){
            const auto* f=draft.lookup(id);
            return !f||!fieldPages[f-fields.data()];
        }),pins.end());
    }
    void titled(const char* title,const std::vector<const Field*>& rows){
        if(rows.empty())return;
        ImGui::Spacing();ImGui::AlignTextToFramePadding();ImGui::TextColored(Color::Heading,"%s",title);ImGui::Separator();
        ImGui::PushID(title);if(beginRows("rows")){for(const Field* f:rows)row(*f);ImGui::EndTable();}ImGui::PopID();
    }
    void qualityPage(const Section& sec,bool withUnsorted){
        std::map<std::string,const Field*> mine;for(const auto& k:sectionKeys(sec))if(const Field* f=draft.quality(k);f&&f->available)mine[k]=f;
        std::map<std::string,bool> used;
        for(const auto& g:sec.groups)group(g,mine,used);
        if(withUnsorted&&navigation.advanced)titled("Additional renderer settings",unsortedQuality());
    }
    // Match the label and control columns used by individual settings.
    static void presetRow(const char* title){
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(title);
        ImGui::TableSetColumnIndex(1);
        ImGui::SetNextItemWidth(-FLT_MIN);
    }
    void cancelIntroductionPreview(){
        if(applyingIntroduction)return;
        if(previewingIntroduction&&service)service->clearPreview();
        previewingIntroduction=false;
        introduction.cancel();
    }
    bool welcome(const ImGuiViewport* view,ImVec2 maximum){
        if(!service||(!introduction.showingShortcut()&&!applyingIntroduction&&!service->needsIntroduction()))return false;
        const auto* preset=snapshot?draft.quality("Preset"):nullptr;
        if(!introduction.showingShortcut()&&!applyingIntroduction){
            if(snapshot&&(!preset||!preset->available))return false;
            if(!snapshot&&status.state==NorthlightSettings::Status::State::Error)return false;
        }
        const float em=ImGui::GetFontSize();
        const bool notice=introduction.showingShortcut();
        const bool loading=!notice&&!preset;
        // Leave the player and the scene centre visible while comparing.
        // On compact viewports keep the whole scrollable picker on screen.
        const bool lower=!loading&&maximum.x>=42*em&&maximum.y>=40*em;
        if(notice){
            // The shortcut panel is smaller. Match the picker's actual centre,
            // including user drags, rather than centring it on the viewport.
            const ImVec2 anchor{view->WorkPos.x+view->WorkSize.x*welcomeCenter.x,
                                view->WorkPos.y+view->WorkSize.y*welcomeCenter.y};
            ImGui::SetNextWindowPos(anchor,ImGuiCond_Appearing,{.5f,.5f});
        }else if(lower){
            const auto anchor=ImVec2(view->GetWorkCenter().x,view->WorkPos.y+view->WorkSize.y*.88f);
            ImGui::SetNextWindowPos(anchor,ImGuiCond_Appearing,{.5f,1.f});
        }else ImGui::SetNextWindowPos(view->GetWorkCenter(),ImGuiCond_Appearing,{.5f,.5f});
        ImGui::SetNextWindowSize({std::min(maximum.x,em*(notice?26.f:loading?16.f:43.f)),0});
        ImGui::SetNextWindowSizeConstraints({0,0},maximum);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,{em*1.3f,em});
        if(ImGui::Begin(notice?"##NorthlightShortcut":loading?"##NorthlightSetupLoading":"##NorthlightWelcome",nullptr,
            ImGuiWindowFlags_NoTitleBar|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_AlwaysAutoResize|
            ImGuiWindowFlags_NoSavedSettings)){
            if(notice)introduction.shortcutNotice(hotkey.c_str(),false);
            else if(!preset)ImGui::TextDisabled("Loading settings...");
            else{
                const auto pos=ImGui::GetWindowPos(),size=ImGui::GetWindowSize();
                welcomeCenter={(pos.x+size.x*.5f-view->WorkPos.x)/std::max(1.f,view->WorkSize.x),
                               (pos.y+size.y*.5f-view->WorkPos.y)/std::max(1.f,view->WorkSize.y)};
                using Action=Index::IntroductionUI::Action;
                const auto* sky=draft.quality("CelestialStyle");
                const auto* effects=draft.quality("Effects");
                const auto* celestial=draft.quality("CelestialEffects");
                const auto* palette=draft.field(D::Celestial,"Appearance","Palette");
                const bool enabled=!effects||effects->saved!="0";
                const Index::IntroductionUI::Options saved{
                    preset->saved.c_str(),sky&&sky->available?sky->saved.c_str():nullptr,snapshot->canSkipIntroduction,
                    enabled&&(!celestial||celestial->saved!="0"),palette&&palette->available?introductionPalette.c_str():nullptr,
                    snapshot->vibrant,snapshot->atmospheric,enabled};
                const auto action=introduction.choose(saved,applyingIntroduction,introductionError.c_str());
                const auto selected=introduction.changes(saved,action);
                std::vector<NorthlightSettings::Change> edits;
                if(selected.preset){
                    edits.push_back({preset->id(),selected.preset});
                    presetEdits(selected.preset,[&](const Field& f,const char* value){
                        // First run must preserve settings unrelated to this choice in an existing file.
                        if(f.file==D::Quality&&!f.variesByPreset)return;
                        if(f.overrideValue!=value)edits.push_back({f.id(),value});
                    });
                }
                if(selected.sky)edits.push_back({sky->id(),selected.sky});
                if(selected.palette)edits.push_back({palette->id(),NorthlightSettings::canonicalOption(selected.palette,palette->options)});
                if(action==Action::Preview){
                    introductionError.clear();
                    if(edits.empty()){
                        if(previewingIntroduction)service->clearPreview();
                        previewingIntroduction=false;
                    }else previewingIntroduction=service->preview(std::move(edits));
                }else if(action==Action::Skip||(action==Action::Save&&edits.empty())){
                    cancelIntroductionPreview();
                    service->finishIntroduction();
                    introduction.finish();
                }else if(action==Action::Save){
                    if(!service->commit(snapshot->revision,std::move(edits),true))
                        introductionError="Settings are busy. Please try again.";
                    else{
                        saving=applyingIntroduction=true;commitSerial=status.serial;introductionError.clear();
                    }
                }
            }
        }
        ImGui::End();
        ImGui::PopStyleVar();
        return true;
    }
    void overviewPage(){
        if(service&&service->introductionNotSaved())W::hint("Could not remember setup. It may appear next time.");
        ImGui::TextColored(Index::Ice,"Presets");
        if(beginRows("presets")){
            if(const auto* effects=draft.quality("Effects");effects&&effects->available)row(*effects);
            if(const auto* preset=draft.quality("Preset");preset&&preset->available){
                const auto current=draft.effective(*preset);
                presetRow("Quality preset");
                ImGui::BeginDisabled(locked());
                if(ImGui::BeginCombo("##quality-preset",current.c_str())){
                    for(const auto& p:Index::IntroductionUI::presets){
                        const bool here=current==p.key;
                        if(ImGui::Selectable(p.key,here)&&!here){presetChoice=p.key;presetCelestial=presetRange=false;confirm=Confirm::Preset;}
                        Index::hint(p.text);
                        if(here)ImGui::SetItemDefaultFocus();
                    }
                    ImGui::EndCombo();
                }
                ImGui::EndDisabled();
                jumpTo(*preset);
                Index::hint("Presets update effects and water reflections. Sky style, display and engine settings are kept.");
            }
            if(const auto* palette=draft.field(D::Celestial,"Appearance","Palette");palette&&palette->available)row(*palette,"Appearance preset");
            ImGui::EndTable();
        }
        if(const auto* palette=draft.field(D::Celestial,"Appearance","Palette");palette&&palette->available){
            if(!snapshot->presetErrors.empty())W::hint(snapshot->presetErrors.front().c_str());
            if(navigation.advanced){
                const auto chosen=ownAppearancePreset(draft.effective(*palette));
                if(!chosen.empty()){
                    ImGui::BeginDisabled(locked());
                    if(ImGui::Button("Manage preset..."))ImGui::OpenPopup("Appearance presets");
                    if(ImGui::BeginPopup("Appearance presets")){
                        ImGui::TextUnformatted(chosen.c_str());
                        if(ImGui::Button("Delete preset...")){
                            appearancePresetToDelete=chosen;appearancePresetDeleteModal=true;ImGui::CloseCurrentPopup();
                        }
                        ImGui::EndPopup();
                    }
                    ImGui::EndDisabled();
                }
            }
        }
        engineControls();
        titled("Quick toggles",quickToggles());
        if(supportsWaterPreset()&&ImGui::Button("Water preset...")){
            navigation.visit(Page::Water);clearTarget();searchAction="water-preset";searchScroll=true;
        }
        ImGui::Spacing();ImGui::TextColored(Index::Ice,"Pinned settings");
        pinnedPage();
        ImGui::Separator();
        const unsigned set=savedOverrides;
        ImGui::Text("%u setting%s set in the INI files, %u unsaved change%s.",set,set==1?"":"s",unsigned(draft.size()),draft.size()==1?"":"s");
        if(const auto n=restartPending())ImGui::TextColored(Color::Restart,"%u change%s apply after a game restart.",unsigned(n),n==1?"":"s");
    }
    void rendererPage(){
        engineLink();
        std::map<std::string,const Field*> byKey;
        for(const Field* f:pageFields(Page::Renderer))if(f->file==D::Renderer)byKey[f->key]=f;
        std::map<std::string,bool> used;
        for(const auto& g:RendererGroups)group(g,byKey,used);
        if(const Section* s=qualitySection("rendering"))qualityPage(*s,true);
        if(vulkan)ImGui::TextColored(Color::Muted,"Current backend: Vulkan");
        if(service&&byKey.count("ExperimentalHDR")){const auto hdr=service->hdrStatus();
            const char* space=hdr.colorSpace.empty()?(hdr.active?"scRGB (linear Rec.709)":"SDR (sRGB / Rec.709)"):hdr.colorSpace.c_str();
            ImGui::Text("Active color space: %s",space);if(!hdr.reason.empty())ImGui::TextWrapped("%s",hdr.reason.c_str());
            if(navigation.advanced){
                if(!vulkan||!hdr.display.empty())ImGui::TextWrapped("Display: %s",hdr.display.empty()?"Detecting...":hdr.display.c_str());
                if(!vulkan||!hdr.peakSource.empty())ImGui::Text("Peak: %.0f nits (%s)",hdr.effectivePeak,hdr.peakSource.c_str());
                ImGui::Text("Effective white: %.0f nits   UI: %.0f nits",hdr.paperWhite,hdr.uiWhite);
                ImGui::TextWrapped("Display profile: %s",hdr.profile.empty()?"Stable identity unavailable":hdr.profile.c_str());
                ImGui::Text("Reported peak: %.0f nits",hdr.detectedPeak);
                if(!vulkan){
                    ImGui::Text("HDR frame / output payload: %.2f MiB",double(hdr.payloadBytes)/1048576);
                    ImGui::TextWrapped("Payload excludes other renderer resources and driver allocations; it is not residency.");
                }
                ImGui::TextUnformatted("Values describe application signals, not measured panel brightness.");
            }
            const bool canCalibrate=hdr.active&&calibrationDraw&&calibrationBackendReady;
            ImGui::BeginDisabled(!canCalibrate);ImGui::Checkbox("Show HDR calibration",&calibrationOpen);ImGui::EndDisabled();
            jumpTo("hdr-calibration");
            if(ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip|ImGuiHoveredFlags_AllowWhenDisabled))ImGui::SetTooltip("Show brightness patches to compare ordinary white and peak highlights.\nRequires active HDR output. Does not change your saved display settings.");
            if(calibrationOpen&&canCalibrate){
                ImGui::TextWrapped("Adjust white and UI brightness for comfortable ordinary content. Then compare the peak gradient. These patches bypass world exposure, contrast, bloom and the scene peak limit.");
                ImGui::SliderFloat("Test peak (nits)",&calibrationPeak,80,10000,"%.0f",ImGuiSliderFlags_Logarithmic);
                if(ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))ImGui::SetTooltip("Brightness used only for these test patches and the peak gradient.\nDoes not change Manual peak or the world's output limit.");
                ImGui::Checkbox("Wide field (panel ABL comparison)",&calibrationLarge);
                if(ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))ImGui::SetTooltip("Enlarge the white patch to compare small and large bright areas.\nSome displays dim large areas through automatic brightness limiting (ABL).");
                auto patch=[&](float nits,float r,float g,float b,float w,float h){
                    const auto p=ImGui::GetCursorScreenPos();auto* list=ImGui::GetWindowDrawList();const auto lo=list->GetClipRectMin(),hi=list->GetClipRectMax();
                    calibrationPatches.push_back({this,{std::max(p.x,lo.x),std::max(p.y,lo.y),std::min(p.x+w,hi.x),std::min(p.y+h,hi.y)},{r*nits/80,g*nits/80,b*nits/80,1}});
                    list->AddCallback([](const ImDrawList*,const ImDrawCmd* command){auto& item=*static_cast<Patch*>(command->UserCallbackData);if(item.rect[2]>item.rect[0]&&item.rect[3]>item.rect[1])item.owner->calibrationDraw(item.rect,item.color);},&calibrationPatches.back());ImGui::Dummy(ImVec2(w,h));
                };
                const float available=ImGui::GetContentRegionAvail().x,side=std::max(12.f,(available-24)/3);
                ImGui::TextUnformatted("80 nits / 203 nits / test peak");
                patch(80,1,1,1,side,36);ImGui::SameLine();patch(203,1,1,1,side,36);ImGui::SameLine();patch(calibrationPeak,1,1,1,side,36);
                ImGui::TextUnformatted("Peak gradient: 50% to 150% of test peak");
                for(unsigned i=0;i<32;++i){if(i)ImGui::SameLine(0,0);patch(calibrationPeak*(.5f+float(i)/31),1,1,1,available/32,32);}
                ImGui::TextUnformatted("Color highlights");
                patch(calibrationPeak,1,.2f,.05f,side,32);ImGui::SameLine();patch(calibrationPeak,.05f,1,.2f,side,32);ImGui::SameLine();patch(calibrationPeak,.2f,.05f,1,side,32);
                patch(calibrationPeak,1,1,1,calibrationLarge?available:48,calibrationLarge?160:48);
            }
        }
        ImGui::Spacing();
        ImGui::PushTextWrapPos(0);
        if(vulkan)ImGui::TextColored(Color::Muted,"HDR requires Windows HDR and an scRGB surface.");
        else ImGui::TextColored(Color::Muted,"HDR requires windowed mode and Windows HDR. System D3D9 uses 1x MSAA.");
        ImGui::PopTextWrapPos();
        std::vector<const Field*> rest;for(auto& k:byKey)if(!used[k.first])rest.push_back(k.second);
        if(navigation.advanced)titled("Other",rest);
    }
    void captureDiagnostics(){
        ImGui::TextWrapped("Build %.12s  |  %s",NORTHLIGHT_SOURCE_ID,NORTHLIGHT_BUILD_UTC);
        ImGui::Spacing();ImGui::Separator();
        using namespace NorthlightDiagnosticCapture;
        const char* targets[]={"World lighting","Ambient occlusion","Materials","Fog","Weather"};
        constexpr unsigned scopes[]={World,AO,Materials,Fog,Weather};
        ImGui::SetNextItemWidth(std::min(ImGui::GetContentRegionAvail().x,ImGui::GetFontSize()*14));
        ImGui::Combo("##target",&captureTarget,targets,int(std::size(targets)));
        if(ImGui::GetContentRegionAvail().x>ImGui::GetFontSize()*21)ImGui::SameLine();
        static_assert(std::size(targets)==std::size(scopes));
        if(ImGui::Button("Capture"))request(scopes[captureTarget]);
        ImGui::TextDisabled("Captures go to northlight-diagnostics.");
        Index::hint("ZIP the entire session folder, including .capture-blobs. Capture frames are excluded from FPS statistics.");
        if(NorthlightDiagnosticCapture::pending().load(std::memory_order_relaxed)&EffectScopes)
            ImGui::TextUnformatted("Capture queued.");
        else if(vulkan){
            const auto state=vulkanStatus.load(std::memory_order_relaxed);
            if(state==VulkanStatus::Recording)ImGui::TextUnformatted("Reading Vulkan targets...");
            else if(state==VulkanStatus::Writing)ImGui::TextUnformatted("Saving capture...");
            else if(state==VulkanStatus::Saved)ImGui::TextUnformatted("Capture saved.");
            else if(state==VulkanStatus::Partial)ImGui::TextColored(Color::Edited,"Partial capture saved. See the product list for available images.");
            else if(state==VulkanStatus::Failed)ImGui::TextColored(Color::Bad,"Capture failed. See northlight-renderer.log.");
        }
        using QaState=NorthlightQaScene::State;
        const auto qa=NorthlightQaScene::state.load();
        if(qa==QaState::Disabled)return;
        ImGui::Separator();
        ImGui::BeginDisabled(qa!=QaState::Recording);
        if(ImGui::Button("Save last 15 seconds"))NorthlightQaScene::requestSave();
        if(ImGui::IsItemHovered())ImGui::SetTooltip("Ctrl+Alt+F12");
        ImGui::EndDisabled();
        if(qa==QaState::Recording)ImGui::TextWrapped("Recording the last 15 seconds of D3D9. Press Ctrl+Alt+F12 after the issue. Replay also includes the required resource state.");
        if(qa==QaState::Saved)ImGui::TextUnformatted("Scene marked. The QA launcher will finish the package.");
        if(qa==QaState::Requested||qa==QaState::Sealing)ImGui::TextUnformatted("Finishing QA trace...");
        if(qa==QaState::Ready)ImGui::TextWrapped("QA trace saved in northlight-diagnostics. Restart to record another session.");
        if(qa==QaState::Unavailable)ImGui::TextWrapped("QA capture needs northlight-qa-d3d9.dll and Command stream. Check northlight-renderer.log.");
        if(qa==QaState::Failed)ImGui::TextWrapped("QA capture failed. Check northlight-renderer.log.");
        if(qa==QaState::Limit)ImGui::TextWrapped("QA recording stopped at its storage limit. Restart to begin another recording.");
    }
    void frameGraph(bool compact){
        const auto& t=timing;const float font=ImGui::GetFontSize(),height=(compact?76.f:112.f)*scale;
        const auto start=ImGui::GetCursorScreenPos();const float width=ImGui::GetContentRegionAvail().x;
        ImGui::Dummy(ImVec2(width,height));auto* draw=ImGui::GetWindowDrawList();
        const ImVec2 lo(start.x+font*3.6f,start.y+font*.7f),hi(start.x+width-5*scale,start.y+height-font*1.4f);
        if(hi.x<=lo.x||hi.y<=lo.y)return;
        float peak=0;double span=0;
        for(unsigned i=0;i<t.graphCount;++i){peak=std::max(peak,t.graph[i]);span+=t.graph[i];}
        float ceiling=1000.f/60;
        while(ceiling<peak*1.08f)ceiling*=2;
        const auto rgba=[](ImVec4 c,float alpha){c.w*=alpha;return ImGui::GetColorU32(c);};
        draw->AddRectFilled(lo,hi,rgba(ImGui::GetStyleColorVec4(ImGuiCol_FrameBg),.3f),2*scale);
        for(unsigned i=0;i<=2;++i){const float y=hi.y-(hi.y-lo.y)*float(i)/2;char text[24];std::snprintf(text,sizeof text,"%.1f",ceiling*float(i)/2);
            draw->AddLine(ImVec2(lo.x,y),ImVec2(hi.x,y),rgba(Color::Muted,.18f));
            draw->AddText(ImVec2(start.x,y-font*.5f),rgba(Color::Muted,.9f),text);
        }
        std::array<ImVec2,NorthlightPerformance::Timing::GraphSize> points;
        const auto xy=[&](unsigned i){return ImVec2(hi.x-(hi.x-lo.x)*float(t.graphCount-1-i)/float(t.GraphSize-1),hi.y-(hi.y-lo.y)*t.graph[i]/ceiling);};
        for(unsigned i=0;i<t.graphCount;++i)points[i]=xy(i);
        if(t.graphCount>1)draw->AddPolyline(points.data(),int(t.graphCount),rgba(Color::Accent,1),ImDrawFlags_None,1.25f*scale);
        if(t.graphCount){draw->AddCircleFilled(points[t.graphCount-1],2*scale,rgba(Color::Accent,1));
            if(ImGui::IsItemHovered()){
                const float x=std::clamp(ImGui::GetIO().MousePos.x,lo.x,hi.x);
                const unsigned back=std::min(t.graphCount-1,unsigned(std::lround((hi.x-x)/(hi.x-lo.x)*float(t.GraphSize-1))));
                const auto p=points[t.graphCount-1-back];draw->AddLine(ImVec2(p.x,lo.y),ImVec2(p.x,hi.y),rgba(Color::Muted,.6f));
                ImGui::SetTooltip("%.3f ms | %u frame%s ago",t.graph[t.graphCount-1-back],back,back==1?"":"s");
            }
        }
        char label[80];std::snprintf(label,sizeof label,"ms  |  %u frames / %.2f s",t.graphCount,span*.001);
        draw->AddText(ImVec2(lo.x,hi.y+3*scale),rgba(Color::Muted,1),label);
        if(!t.graphCount)draw->AddText(ImVec2(lo.x+6*scale,lo.y+font),rgba(Color::Muted,1),"Waiting for frames...");
    }
    void monitorContents(bool compact){
        namespace P=NorthlightPerformance;P::store().touch(monitorAdapter.owner);
        if(!hardwareSampler)hardwareSampler=std::make_unique<P::HardwareSampler>(monitorAdapter);
        const auto now=P::nowMs();const bool refresh=!monitorReadAt||now-monitorReadAt>=250;
        if(refresh){P::store().read(monitorAdapter.owner,timing);hardwareSampler->read(hardware);monitorReadAt=now;}
        P::store().graph(monitorAdapter.owner,timing);
        const bool fresh=hardware.at&&now>=hardware.at&&now-hardware.at<=3000;
        const bool frameFresh=timing.frame.at&&now>=timing.frame.at&&now-timing.frame.at<=2000;
        const bool familyFresh=frameFresh&&timing.frame.effectFamilyTiming;
        const bool familyGpuFresh=familyFresh&&timing.frame.effectsGpuMs>=0,familyCpuFresh=familyFresh&&timing.frame.effectsCpuMs>=0;
        const auto trackMax=[](P::FamilyTimes& highest,const P::FamilyTimes& times){
            for(unsigned i=0;i<P::FamilyCostCount;++i)if(std::isfinite(times[i]))highest[i]=std::max(highest[i],times[i]);
        };
        if(familyGpuFresh)trackMax(familyGpuMaxMs,timing.frame.effectsGpuByFamilyMs);
        if(familyCpuFresh)trackMax(familyCpuMaxMs,timing.frame.effectsCpuByFamilyMs);
        auto metric=[](double v,const char* suffix="",unsigned precision=0){char text[64];if(v<0||!std::isfinite(v))return std::string("--")+suffix;std::snprintf(text,sizeof text,"%.*f%s",int(precision),v,suffix);return std::string(text);};
        const auto gib=[&](uint64_t bytes){return metric(double(bytes)/1073741824.," GiB",1);};
        const auto row=[](const char* name,const ImVec4& color,const std::string& text){ImGui::TableNextRow();ImGui::TableSetColumnIndex(0);ImGui::TextColored(color,"%s",name);ImGui::TableSetColumnIndex(1);ImGui::TextUnformatted(text.c_str());};
        if(refresh){
            monitorBoardMemory=fresh&&hardware.boardMemory;
            monitorSummary[0]=metric(fresh?hardware.gpu:-1,"%")+"   "+metric(fresh?hardware.temperature:-1," C")+"   "+metric(fresh?hardware.powerW:-1," W");
            const auto vram=monitorBoardMemory?gib(hardware.vramUsed)+" / "+gib(hardware.vramTotal):fresh&&hardware.gameMemory?gib(hardware.gameVram)+" / "+gib(hardware.gameVramBudget):"--";
            monitorSummary[1]=vram+"   "+metric(fresh?hardware.clockMHz:-1," MHz");
            monitorSummary[2]=metric(fresh?hardware.cpu:-1,"%")+"    game "+metric(fresh?hardware.gameCpu:-1,"%");
            monitorSummary[3]=fresh?gib(hardware.ramUsed)+" / "+gib(hardware.ramTotal)+"   game "+(hardware.gameRamKnown?gib(hardware.gameRam):"--"):"--";
            monitorSummary[4]=metric(frameFresh&&timing.samples?timing.fps:-1)+"    1% "+metric(frameFresh?timing.low1:-1)+"    0.1% "+metric(frameFresh?timing.low01:-1);
            monitorSummary[5]=metric(frameFresh&&timing.samples?timing.meanMs:-1," ms",2)+"    max "+metric(frameFresh&&timing.samples?timing.maxMs:-1," ms",2);
        }
        if(ImGui::BeginTable("monitor-main",2,ImGuiTableFlags_SizingStretchProp)){
            ImGui::TableSetupColumn("label",ImGuiTableColumnFlags_WidthFixed,ImGui::CalcTextSize("VRAM game").x+4);ImGui::TableSetupColumn("value",ImGuiTableColumnFlags_WidthStretch);
            row("GPU",Color::Good,monitorSummary[0]);
            if(ImGui::IsItemHovered())ImGui::SetTooltip("Graphics load, temperature (C), power (W). -- means the driver does not expose this sensor.");
            row(monitorBoardMemory?"VRAM":"VRAM game",Color::Good,monitorSummary[1]);
            row("CPU",Color::Accent,monitorSummary[2]);row("RAM",Color::Muted,monitorSummary[3]);
            row("FPS",Color::Heading,monitorSummary[4]);row("Frame",Color::Muted,monitorSummary[5]);ImGui::EndTable();
        }
        frameGraph(compact);
        if(ImGui::BeginTable("monitor-work",2,ImGuiTableFlags_SizingStretchProp)){
            ImGui::TableSetupColumn("label",ImGuiTableColumnFlags_WidthStretch,1.45f);ImGui::TableSetupColumn("value",ImGuiTableColumnFlags_WidthStretch);
            row("Effects CPU",Color::Heading,metric(frameFresh?timing.frame.effectsCpuMs:-1," ms",2));
            auto gpu=metric(frameFresh?timing.frame.effectsGpuMs:-1," ms",2);
            if(vulkan&&frameFresh&&timing.frame.effectsGpuPartial)gpu+=" (Partial)";
            row(vulkan?"GPU pass time (sum)":"Effects GPU interval",Color::Heading,gpu);
            if(vulkan&&ImGui::IsItemHovered())
                ImGui::SetTooltip("Pass timings can overlap. Partial samples omit some passes.");
            if(!vulkan){
                row("EVENT GPU wait",Color::Heading,metric(frameFresh?timing.frame.eventWaitMs:-1," ms",2));
                row("Render queue idle",Color::Heading,metric(frameFresh?timing.frame.queueIdleMs:-1," ms",2));
            }
            row("Window",Color::Muted,fresh?std::to_string(hardware.windowWidth)+"x"+std::to_string(hardware.windowHeight):"--");
            row("Scene target",Color::Muted,timing.frame.sceneWidth?std::to_string(timing.frame.sceneWidth)+"x"+std::to_string(timing.frame.sceneHeight):"--");
            const auto size=ImGui::GetIO().DisplaySize;row("Output",Color::Muted,std::to_string(unsigned(size.x))+"x"+std::to_string(unsigned(size.y)));
            if(!vulkan)row("D3D presentation",Color::Muted,monitorAdapter.interval==D3DPRESENT_INTERVAL_IMMEDIATE?"Immediate":monitorAdapter.interval?"Interval "+std::to_string(monitorAdapter.interval):"Driver default");
            ImGui::EndTable();
        }
        if(!compact&&timing.frame.effectFamilyTiming){
            bool showFamilies=false;
            if(ImGui::BeginTable("monitor-family-header",2,ImGuiTableFlags_SizingStretchProp)){
                ImGui::TableSetupColumn("header",ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("reset",ImGuiTableColumnFlags_WidthFixed,buttonWidth("Reset"));
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                showFamilies=ImGui::CollapsingHeader("Cost by family");
                ImGui::TableSetColumnIndex(1);
                bool hasMax=false;
                for(unsigned i=0;i<P::FamilyCostCount;++i)if(familyGpuMaxMs[i]>0||familyCpuMaxMs[i]>0)hasMax=true;
                ImGui::BeginDisabled(!hasMax);
                if(ImGui::Button("Reset##family-max")){familyGpuMaxMs={};familyCpuMaxMs={};}
                ImGui::EndDisabled();
                Index::hint("Reset GPU MAX and CPU MAX values.");
                ImGui::EndTable();
            }
            if(showFamilies&&ImGui::BeginTable("monitor-families",5,ImGuiTableFlags_SizingStretchProp)){
                ImGui::TableSetupColumn("Family",ImGuiTableColumnFlags_WidthStretch);
                const float valueWidth=ImGui::CalcTextSize("000.00 ms").x;
                const auto column=[&](const char* name){ImGui::TableSetupColumn(name,ImGuiTableColumnFlags_WidthFixed,valueWidth);};
                column("GPU");column("CPU");column("GPU MAX");column("CPU MAX");
                ImGui::TableHeadersRow();
                for(unsigned i=0;i<P::FamilyCostCount;++i){
                    const auto cost=[&](bool known,double ms){return known&&ms>=0&&std::isfinite(ms)?metric(ms," ms",2):std::string("n/a");};
                    const auto cell=[](int index,const std::string& text){ImGui::TableSetColumnIndex(index);ImGui::TextUnformatted(text.c_str());};
                    row(P::familyName(P::Family(i)),Color::Muted,cost(familyGpuFresh,timing.frame.effectsGpuByFamilyMs[i]));
                    cell(2,cost(familyCpuFresh,timing.frame.effectsCpuByFamilyMs[i]));
                    cell(3,cost(familyGpuMaxMs[i]>0,familyGpuMaxMs[i]));
                    cell(4,cost(familyCpuMaxMs[i]>0,familyCpuMaxMs[i]));
                }
                ImGui::EndTable();
            }
        }
        if(hardware.gpuName[0])ImGui::TextWrapped("%s",hardware.gpuName);if(hardware.cpuName[0])ImGui::TextWrapped("%s",hardware.cpuName);
        if(!compact){
            ImGui::TextDisabled("%u frame intervals | hardware 1 Hz",timing.samples);
            if(navigation.advanced){
            ImGui::TextWrapped("Current FPS uses the latest ~250 ms and updates every 250 ms.");
            ImGui::TextWrapped("Last %u eligible intervals (up to 4096). Lows use the mean of the slowest 1%% / 0.1%%; at least 100 / 1000 samples are needed. Unfocused frames, capture frames and gaps over 2 seconds are excluded.",timing.samples);
            ImGui::TextWrapped("Hardware is sampled once per second. -- means unavailable. CPU is elapsed effects time.");
            ImGui::TextWrapped("%s",vulkan?"GPU pass time adds the measured Northlight pass durations. Pass timings can overlap.":"GPU interval covers Northlight effects and can include idle gaps.");
            ImGui::TextWrapped("VRAM is driver-reported dedicated-memory use when available; VRAM game is this process's local-memory use / OS budget. It is not the card's total resident memory.");
            if(fresh&&hardware.gpuSource[0])ImGui::Text("GPU load source: %s",hardware.gpuSource);
            }
        }
    }
    void performanceMonitor(){
        engineLink();
        ImGui::Checkbox("Show compact HUD while settings are closed (this session)",&monitoringHud);
        ImGui::SameLine();if(ImGui::Button("Reset samples")){NorthlightPerformance::store().reset(monitorAdapter.owner);timing={};monitorReadAt=0;}
        monitorContents(false);
        namespace M=NorthlightMemoryProfile;
        const uint64_t now=M::nowMs();
        if(!memoryReadAt||now-memoryReadAt>=1000){if(M::store().tryRead(memorySnapshot))memoryReadAt=now;}
        const auto& memory=memorySnapshot;
        ImGui::Spacing();ImGui::TextColored(Color::Heading,"Memory snapshot");ImGui::Separator();
        ImGui::TextWrapped("Sampled about every 10 seconds. Values below describe the last sample, not a live allocation limit.");
        const auto age=[&](uint64_t at){return at&&now>=at?double(now-at)/1000:0.;};
        const auto bytesRow=[](const char* label,uint64_t bytes){ImGui::TableNextRow();ImGui::TableSetColumnIndex(0);ImGui::TextUnformatted(label);ImGui::TableSetColumnIndex(1);ImGui::Text("%.2f MiB",double(bytes)/1048576);};
        const auto& admission=memory.admission;
        if(admission.at){
            ImGui::TextWrapped("Scene builder: %s (%.0f s ago)",admission.stage,age(admission.at));
            if(age(admission.at)>30)ImGui::TextColored(Color::Edited,"This sample is old; the scene builder may be idle.");
            if(!admission.valid)ImGui::TextColored(Color::Edited,"The process memory sample was unavailable.");
            else if(admission.available<admission.entryRequired)ImGui::TextColored(Color::Edited,"Free address space is below the next-build threshold.");
            if(beginRows("memory-admission")){
                if(admission.valid){bytesRow("Free virtual address space",admission.available);bytesRow(admission.largestExact?"Largest free block":"Free block (at least)",admission.largest);}
                bytesRow("Required to start a scene build",admission.entryRequired);bytesRow("Process safety reserve",admission.reserve);bytesRow("Temporary entry headroom",admission.entryHeadroom);
                if(admission.minimumAvailable)bytesRow("Lowest sampled free address space",admission.minimumAvailable);
                bytesRow("Largest sampled builder capacity",admission.maximumKnownCapacity);
                ImGui::EndTable();
            }
            ImGui::TextWrapped("The entry threshold is free address space required before building. It is not memory allocated to GI.");
        }
        if(!memory.builder.at&&!memory.solver.at&&!memory.gpu.at){
            ImGui::TextColored(Color::Muted,"No memory sample yet.");
            ImGui::TextWrapped("Enable Diagnostic logging, then enter a world area and wait for a sample. Saved settings are not changed by this view.");
            return;
        }
        if(navigation.advanced){
            ImGui::TextColored(Index::Ice,"CPU memory breakdown");
            if(memory.builder.at)ImGui::Text("Builder sample: %.0f s ago",age(memory.builder.at));else ImGui::TextDisabled("Builder: no sample yet.");
            if(memory.solver.at)ImGui::Text("GI worker sample: %.0f s ago",age(memory.solver.at));else ImGui::TextDisabled("GI worker: no sample yet.");
            ImGui::TextWrapped("Shared storage counts once within each column; the two columns overlap and must not be added.");
            if((memory.builder.at&&!memory.builder.complete)||(memory.solver.at&&!memory.solver.complete))ImGui::TextColored(Color::Edited,"Incomplete sample: some diagnostic bookkeeping could not be allocated.");
            if(ImGui::BeginTable("memory-cpu",3,ImGuiTableFlags_SizingStretchProp|ImGuiTableFlags_RowBg)){
                ImGui::TableSetupColumn("Retained capacity",ImGuiTableColumnFlags_WidthStretch,1.8f);ImGui::TableSetupColumn("Builder");ImGui::TableSetupColumn("GI worker");ImGui::TableHeadersRow();
                const char* labels[]={"Geometry vertices","Geometry triangles","BVH / acceleration","CPU texture pixels","Upload pages / indices","GI probes / path records","Regional fog","Metadata"};
                uint64_t totals[2]={};
                for(unsigned i=0;i<NorthlightMemoryFootprint::KindCount;++i){
                    ImGui::TableNextRow();ImGui::TableSetColumnIndex(0);ImGui::TextUnformatted(labels[i]);
                    const M::Cpu* columns[]={&memory.builder,&memory.solver};
                    for(unsigned column=0;column<2;++column){ImGui::TableSetColumnIndex(int(column+1));if(columns[column]->at)ImGui::Text("%.2f MiB",double(columns[column]->bytes[i])/1048576);else ImGui::TextDisabled("No sample");totals[column]+=columns[column]->bytes[i];}
                }
                ImGui::TableNextRow();ImGui::TableSetColumnIndex(0);ImGui::TextUnformatted("Known capacity in this scope");
                for(unsigned column=0;column<2;++column){ImGui::TableSetColumnIndex(int(column+1));if((column?memory.solver:memory.builder).at)ImGui::Text("%.2f MiB",double(totals[column])/1048576);else ImGui::TextDisabled("No sample");}
                ImGui::EndTable();
            }
            ImGui::TextWrapped("Capacity estimates exclude allocator overhead and owners outside each sampled scope. They are not total process RAM usage.");
        }
        {
            ImGui::TextColored(Index::Ice,"World GPU resource pools");
            const auto& gpu=memory.gpu;
            if(!gpu.at)ImGui::TextDisabled("No resource sample yet.");
            else{
                ImGui::Text("Last sample: %.0f s ago",age(gpu.at));
                if(!gpu.complete)ImGui::TextColored(Color::Edited,"Incomplete inventory (%u unknown descriptions).",gpu.unknown);
                if(beginRows("memory-gpu-pools")){bytesRow("Managed resources (logical)",gpu.managed);bytesRow("Default resources (logical)",gpu.defaults);bytesRow("System-memory resources (logical)",gpu.system);bytesRow("CPU material reuse cache",gpu.materialReuseCpu);bytesRow("Retired material resource ledger",gpu.retiredMaterials);ImGui::EndTable();}
                ImGui::TextWrapped("Managed resources can retain a system-memory copy. Default placement is chosen by the driver. These are logical sizes, not measured resident VRAM or RAM backing. Static and replay caches are reported separately in the log.");
                if(navigation.advanced){
                    ImGui::TextColored(Index::Ice,"Additional cache ledgers");
                    if(beginRows("memory-cache-ledgers")){bytesRow("Static shadows (default)",gpu.staticDefaultLedger);bytesRow("Replay cache (default)",gpu.replayDefaultLedger);bytesRow("Live terrain buffer (default)",gpu.liveTerrainDefault);bytesRow("Captured geometry on CPU",gpu.captureCpu);bytesRow("Capture identity metadata",gpu.captureIdentity);ImGui::EndTable();}
                    ImGui::TextWrapped("The GPU caches above are outside the world-resource inventory. CPU capture data may also be referenced by the sampled scene scopes.");
                    ImGui::TextColored(Index::Ice,"Resources by purpose");
                    if(beginRows("memory-gpu-groups")){bytesRow("Geometry / cutout textures",gpu.geometry);bytesRow("GI probe textures",gpu.probes);bytesRow("Shadow maps / depth",gpu.shadows);bytesRow("Lighting / fog render targets",gpu.post);bytesRow("Fog fields / noise / constants",gpu.noise);bytesRow("Dynamic upload buffers",gpu.dynamic);ImGui::EndTable();}
                    ImGui::TextWrapped("This is another grouping of the same resources; do not add it to the pool totals.");
                }
            }
        }
    }
    bool supportsWaterPreset()const{
        const auto* scenery=draft.field(NorthlightSettings::WaterFile,"Water","ReflectionScenery");
        const auto* resolution=draft.field(NorthlightSettings::WaterFile,"Water","ReflectionResolution");
        const auto* distance=draft.waterReflectionDistance();
        return scenery&&scenery->available&&resolution&&resolution->available&&distance&&distance->available;
    }
    void waterPresetControl(){
        const auto water=[&](const char* key){return draft.field(NorthlightSettings::WaterFile,"Water",key);};
        const Field* scenery=water("ReflectionScenery");
        const Field* resolution=water("ReflectionResolution");
        const Field* distance=draft.waterReflectionDistance();
        const Field* details=water("ReflectionSceneryDetails");
        const Field* highlights=water("FineHighlights");
        const Field* blur=water("SurfaceBlur");
        const auto supported=[](const Field* field){return field&&field->available;};
        const bool supportsUltra=supported(distance)&&distance->key=="ReflectionDistance"&&
            supported(details)&&supported(highlights)&&supported(blur);
        if(supported(scenery)&&supported(resolution)&&supported(distance)){
            const auto& tiers=D::WaterTiers;
            const unsigned firstTier=supportsUltra?0u:1u;
            const char* current="Custom";
            for(unsigned i=firstTier;i<std::size(tiers);++i){
                const auto& tier=tiers[i];
                if(draft.effective(*scenery)==tier.scenery && draft.effective(*resolution)==tier.resolution &&
                   draft.effective(*distance)==tier.distance &&
                   (!supported(details)||draft.effective(*details)==tier.details) &&
                   (!supported(highlights)||draft.effective(*highlights)==tier.highlights) &&
                   (!supported(blur)||std::strtod(draft.effective(*blur).c_str(),nullptr)==std::strtod(tier.blur,nullptr)))current=tier.name;
            }
            presetRow("Water preset");
            ImGui::BeginDisabled(locked());
            if(ImGui::BeginCombo("##water-preset",current)){
                for(unsigned i=firstTier;i<std::size(tiers);++i){
                    const auto& tier=tiers[i];
                    const bool selected=std::string(current)==tier.name;
                    if(ImGui::Selectable(tier.name,selected)){
                        draft.waterTier(tier.name,[&](const Field& f,const char* value){set(f,value);});
                    }
                }
                ImGui::EndCombo();
            }
            jumpTo("water-preset");
            ImGui::EndDisabled();
        }
    }
    void waterPage(){
        const auto* enable=waterHostSwitch();
        if(enable&&!enable->available)enable=nullptr;
        if(!enable&&std::none_of(pageFields(Page::Water).begin(),pageFields(Page::Water).end(),
            [](const Field* f){return f->file==NorthlightSettings::WaterFile;}))return;
        W::hint(enable?"Save to apply water settings. Switching Tideglass on or off requires a restart.":"Save to apply water settings.");
        if((enable||supportsWaterPreset())&&beginRows("tideglass")){
            if(enable)row(*enable);
            waterPresetControl();
            ImGui::EndTable();
        }
        std::map<std::string,const Field*> byKey;
        const auto* distance=draft.waterReflectionDistance();
        for(const auto& g:Index::WaterGroups)for(const auto* list:{g.fields,g.advanced})
            for(const auto& key:words(list)){
                const auto* f=draft.field(NorthlightSettings::WaterFile,"Water",key);
                if(f&&((key!="ReflectionDistance"&&key!="ShortReflectionDistance")||f==distance))byKey[key]=f;
            }
        std::map<std::string,bool> used;
        for(const auto& g:Index::WaterGroups)group(g,byKey,used);
        if(!navigation.advanced)return;
        const auto* scope=selectedRegion();
        const auto* slime=scope?draft.field(NorthlightSettings::WaterFile,"RegionalSlime",scope->slime):nullptr;
        if(slime&&slime->available&&beginRows("regional-slime")){regionalRow(*slime,"Regional slime");ImGui::EndTable();}
    }
    void drawPage(){
        const Page page=navigation.page;
        const auto appearance=appearanceRegion();
        switch(page){
        case Page::Overview:overviewPage();break;
        case Page::Lighting:
            qualityPage(*qualitySection("lighting"),false);
            if(navigation.advanced&&hostLightEmitters){
                ImGui::Spacing();
                if(ImGui::CollapsingHeader("Light emitters"))hostLightEmitters(scale);
            }
            if(const auto* range=draft.field(D::ShadowRange,"default","terrain_radius");navigation.advanced&&range&&range->available){
                ImGui::Spacing();ImGui::TextColored(Index::Ice,"Terrain shadow range");
                groups().destination("Terrain shadow range");
                shadowRangeTab();
            }
            break;
        case Page::Water:
            waterPage();
            qualityPage(*qualitySection("materials"),false);
            break;
        case Page::Atmosphere:
            qualityPage(*qualitySection("atmosphere"),false);
            celestialTab(appearance);
            if(!navigation.advanced)break;
            ImGui::TextColored(Index::Ice,"Regional fog and contrast");
            groups().destination("Regional fog and contrast");
            if(appearance.empty())W::hint("This region uses the default appearance profile.");
            else if(beginRows("regional")){
                for(const char* key:{"fog_strength","shadow_contrast"})
                    if(const Field* f=draft.field(D::Celestial,appearance,key)){
                        if(hasRegionMode(*f))regionalRow(*f,rowLabel(*f).c_str());else row(*f);
                    }
                const std::string time=NorthlightTone::timeName(GradeTimes[editTime]);
                if(const Field* f=draft.field(D::Celestial,appearance,time+"_fog_tint_strength"))regionalRow(*f,rowLabel(*f).c_str());
                for(const char* suffix:{"_fog_tint","_fog_brightness"})
                    if(const Field* f=draft.field(D::Celestial,appearance,time+suffix))row(*f);
                ImGui::EndTable();
            }
            break;
        case Page::Grading:
            if(W::beginCard("grading")){
                if(const auto* strength=draft.field(D::Celestial,appearance,"tone_curve_strength");strength&&strength->available){
                    if(beginRows("strength")){regionalRow(*strength,"Tone curve strength");ImGui::EndTable();}
                    if(number(draft.effective(*strength))==0)ImGui::TextWrapped("This region's grade is off while its strength is zero. Choose Tuned above to see your edits.");
                    if(navigation.advanced)W::hint("Dusk is the 19:30 look. Unset values follow the daylight-to-night blend.");
                    ImGui::BeginDisabled(locked());gradeEditor(GradeTimes[editTime],appearance);ImGui::EndDisabled();
                }else W::hint("This region uses the default appearance profile.");
            }
            W::endCard();
            qualityPage(*qualitySection("spells"),false);
            break;
        case Page::Renderer:rendererPage();break;
        case Page::Performance:performanceMonitor();break;
        case Page::Diagnostics:captureDiagnostics();if(const Section* s=qualitySection("diagnostics"))qualityPage(*s,false);
            if(hostDiagnostics&&ImGui::CollapsingHeader("Vulkan layer"))hostDiagnostics(scale);
            break;
        case Page::Count:break;
        }
    }
    void clearTarget(){searchField.clear();searchAction=nullptr;searchScroll=false;}
    bool visibleField(Page page,const Field& f)const{
        if(!f.available||!navigation.has(page))return false;
        const auto i=&f-snapshot->fields.data();
        return (fieldPages[i]&Index::bit(page))&&(navigation.advanced||basicFields[i]);
    }
    bool visibleSetting(const Field& f)const{
        const auto mask=fieldPages[&f-snapshot->fields.data()];
        for(const auto& item:Pages)if((mask&Index::bit(item.page))&&visibleField(item.page,f))return true;
        return false;
    }
    bool showPin(const Field& f)const{
        return visibleSetting(f)&&fieldPages[&f-snapshot->fields.data()]!=Index::bit(Page::Overview);
    }
    void pinnedPage(){
        if(std::none_of(navigation.pins.begin(),navigation.pins.end(),[&](const auto& id){
            const auto* f=draft.lookup(id);return f&&showPin(*f);
        })){W::hint("Use the pin beside a setting to keep it here for this session.");return;}
        // Unpinning mutates navigation.pins. Iterate a stable copy.
        const auto ids=navigation.pins;
        if(!beginRows("pinned-settings"))return;
        for(const auto& id:ids)if(const auto* f=draft.lookup(id)){
            if(!showPin(*f))continue;
            std::string name=fieldLabel(*f);
            if(f->section=="RegionalSlime")name="Slime / "+slimeRegionLabel(f->key);
            else if(f->file==D::ShadowRange||(f->file==D::Celestial&&f->section!="Appearance")){
                for(unsigned i=0;i<GradeTimes.size();++i)
                    if(f->key.rfind(std::string(NorthlightTone::timeName(GradeTimes[i]))+"_",0)==0)
                        name=std::string(TimeTitles[i])+" / "+name;
                name=regionLabel(f->section)+" / "+name;
            }
            if(hasRegionMode(*f))
                regionalRow(*f,name.c_str());
            else row(*f,name.c_str());
        }
        ImGui::EndTable();
    }
    void body(float footer){
        Index::Mask edits=0,restarts=0;
        std::size_t visiblePins=0;
        if(snapshot){
            draft.forEachEdit([&](std::size_t i){edits|=fieldPages[i];});
            for(auto i:restartFields)if(draft.restartPending(snapshot->fields[i]))restarts|=fieldPages[i];
            for(const auto& id:navigation.pins)if(const auto* f=draft.lookup(id)){
                if(!showPin(*f))continue;
                ++visiblePins;
                if(draft.edited(*f))edits|=Index::bit(Page::Overview);
                if(draft.restartPending(*f))restarts|=Index::bit(Page::Overview);
            }
        }
        const auto previous=navigation.page;
        Index::body(*this,footer,edits,restarts,visiblePins,[&](Page page){
            if(!snapshot)return;
            if(page==Page::Grading)pickRegion(true);
            else if(page==Page::Atmosphere)pickRegion(navigation.advanced);
            else if(navigation.advanced&&(page==Page::Water||page==Page::Lighting))pickRegion();
        },[&]{
            if(previous!=navigation.page)clearTarget();
            if(snapshot)drawPage();
            else ImGui::TextDisabled(service?"Loading settings...":"The settings service is not running.");
        });
    }
    void refreshSearch(){
        if(!snapshot||!searchDirty)return;
        searchDirty=false;searchEntries.clear();searchQuery.clear();searchResults.clear();
        std::set<std::pair<unsigned,std::string>> seen;
        auto add=[&](Page target,std::string title,const Field* field,const char* action,const char* aliases){
            if(!navigation.has(target))return;
            const auto& item=Index::info(target);
            std::string path=item.title;
            if(*item.group)path=std::string(item.group)+" / "+path;
            const std::string key=field?searchWords(field->key):std::string{};
            if(field)if(const auto* group=Index::groupFor(target,field->key))
                if(title!=group->title)path+=" / "+std::string(group->title);
            std::string terms=title+" "+path+" "+item.aliases+" "+aliases;
            if(field){
                terms+=" "+field->key+" "+fieldLabel(*field);
                if(field->kind=="enum"||D::modeField(*field)){
                    const auto options=D::modeField(*field)?D::modeOptions(*field):D::split(field->options);
                    for(const auto& option:options)terms+=" "+optionLabel(*field,option);
                }
                if(field->key.rfind("day_",0)==0)path+=" / Day";
                if(field->key.rfind("dusk_",0)==0)path+=" / Dusk";
                if(field->key.rfind("night_",0)==0)path+=" / Night";
                terms+=" "+path;
            }
            searchEntries.push_back({target,std::move(title),std::move(path),searchWords(std::move(terms)),key,field,action});
        };
        for(const auto& info:Pages)for(const Field* field:pageFields(info.page)){
            if(!navigation.has(info.page)||info.page==Page::Performance)continue;
            const bool slime=field->file==NorthlightSettings::WaterFile&&field->section=="RegionalSlime";
            if(!visibleField(info.page,*field))continue;
            if(!seen.emplace(field->file,slime?"RegionalSlime":field->key).second)continue;
            const auto& key=field->key;
            const char* aliases="";
            if(key=="EngineMode")aliases="engine acceleration accelerated performance CPU";
            else if(key=="ReflectionDistance"||key=="ShortReflectionDistance")aliases="ReflectionDistance ShortReflectionDistance reflected";
            else if(key.rfind("Reflection",0)==0||key=="NearReflection"||key=="SurfaceBlur")aliases="reflection reflected";
            else if(key=="CelestialStyle")aliases="sky sun moon Default Forever";
            else if(key=="SoftShadows"||key=="ShadowSoftness")aliases="PCSS contact hardening penumbra";
            else if(key=="TreeCanopy"||key=="TreeCrown")aliases="tree leaves foliage vegetation";
            else if(key=="GI")aliases="global illumination indirect lighting";
            else if(key=="ContactAO")aliases="contact shading ambient occlusion";
            const auto title=slime?std::string("Regional slime"):rowLabel(*field);
            add(info.page,title,field,nullptr,slime?"slime canals":aliases);
        }
        if(supportsWaterPreset())add(Page::Water,"Water preset",nullptr,"water-preset","Ultra Quality Balanced Performance");
        if(const auto* hdr=draft.field(D::Renderer,"Renderer","ExperimentalHDR");hdr&&hdr->available)
            add(Page::Renderer,"HDR calibration",nullptr,"hdr-calibration","Show HDR calibration Test peak Wide field");
    }
    void updateSearch(){
        refreshSearch();
        const auto query=searchWords(searchText.data());
        if(query==searchQuery)return;
        searchQuery=query;searchResults.clear();searchSelected=0;
        const auto tokens=words(query.c_str());
        if(tokens.empty())return;
        std::vector<std::pair<int,std::size_t>> ranked;
        for(std::size_t i=0;i<searchEntries.size();++i){
            const auto& hit=searchEntries[i];
            const int score=Index::matchScore(tokens,query,hit.words,hit.key,searchWords(hit.title));
            if(score>=0)ranked.emplace_back(-score,i);
        }
        std::sort(ranked.begin(),ranked.end(),[&](const auto& a,const auto& b){
            return a.first!=b.first?a.first<b.first:searchEntries[a.second].title<searchEntries[b.second].title;
        });
        for(const auto& item:ranked)searchResults.push_back(item.second);
        searchScroll=true;
    }
    void openSearchHit(const SearchEntry& hit){
        navigation.visit(hit.page);clearTarget();searchText[0]='\0';searchAction=hit.action;searchScroll=true;
        if(!hit.field)return;
        const auto& field=*hit.field;
        const Field* target=&field;
        const auto* scope=selectedRegion();
        if(scope){
            if(field.file==D::Celestial&&field.section!="Appearance")target=draft.field(field.file,scope->appearance,field.key);
            if(field.file==D::ShadowRange)target=draft.field(field.file,scope->shadow.empty()?"default":scope->shadow,field.key);
            if(field.file==NorthlightSettings::WaterFile&&field.section=="RegionalSlime")target=draft.field(field.file,"RegionalSlime",scope->slime);
        }
        // A slime-only area can lack an appearance profile and vice versa.
        // Fall back to an editable region instead of jumping to an empty row.
        if(!target||!target->available){
            const auto it=std::find_if(regionChoices.begin(),regionChoices.end(),[&](const auto& r){
                return field.file==D::Celestial?r.appearance==field.section:r.slime==field.key;
            });
            if(it!=regionChoices.end()){region=it->key;target=&field;}
        }
        if(target)searchField=target->id();
        if(const auto i=NorthlightTone::gradeBindings().find(field.key);i!=NorthlightTone::gradeBindings().end()){
            const auto& binding=i->second;
            editTime=int(binding.time);curveChannel=int(binding.channel);selectedBand=int(binding.band);
            if(binding.field==NorthlightTone::GradeField::Curve)levelSliders=true;
            if(binding.field==NorthlightTone::GradeField::Points)levelSliders=false;
        }else{
            if(field.key.rfind("day_",0)==0)editTime=0;
            if(field.key.rfind("dusk_",0)==0)editTime=1;
            if(field.key.rfind("night_",0)==0)editTime=2;
        }
    }
    bool searchHeader(){
        const auto previous=navigation.page;
        if(toolbar(navigation)){
            searchDirty=true;clearTarget();
        }else if(navigation.page!=previous)clearTarget();
        return !words(searchWords(searchText.data()).c_str()).empty();
    }
    void drawSearch(){
        ImGui::TextUnformatted("Search results");
        if(!snapshot){W::hint("Loading settings...");return;}
        updateSearch();
        if(searchResults.empty()){W::hint(navigation.advanced?"No matches. Try a setting name or INI key.":"No matches. Turn on Advanced to search all settings.");return;}
        ImGui::TextColored(Color::Muted,"Matches: %zu",searchResults.size());
        const auto size=int(searchResults.size());
        if(searchUp||searchDown){searchSelected=(searchSelected+(searchUp?size-1:1))%size;searchScroll=true;}
        if(searchEnter){openSearchHit(searchEntries[searchResults[searchSelected]]);return;}
        ImGui::Separator();
        const float line=ImGui::GetTextLineHeightWithSpacing();
        ImGuiListClipper clipper;clipper.Begin(size,2*line+ImGui::GetStyle().ItemSpacing.y);
        if(searchScroll)clipper.IncludeItemByIndex(searchSelected);
        while(clipper.Step())for(int i=clipper.DisplayStart;i<clipper.DisplayEnd;++i){
            const auto& hit=searchEntries[searchResults[i]];
            const ImVec2 origin=ImGui::GetCursorScreenPos();
            ImGui::PushID(i);
            const bool clicked=ImGui::Selectable("##result",i==searchSelected,0,ImVec2(0,2*line));
            ImGui::PopID();
            auto* draw=ImGui::GetWindowDrawList();
            draw->AddText(origin,ImGui::GetColorU32(ImGuiCol_Text),hit.title.c_str());
            auto path=hit.path+(hit.field?"  /  "+(hit.field->section=="RegionalSlime"?std::string("RegionalSlime"):hit.field->key):std::string{});
            draw->AddText(ImVec2(origin.x,origin.y+line),u32(Color::Muted),path.c_str());
            if(searchScroll&&i==searchSelected){ImGui::SetScrollHereY(.25f);searchScroll=false;}
            if(clicked){openSearchHit(hit);return;}
        }
    }
    bool jumpTo(const Field& field){
        if(searchField.empty()||searchField!=field.id())return false;
        if(searchScroll){ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleCenterY);searchScroll=false;}
        return true;
    }
    void jumpTo(const char* action){
        if(searchScroll&&searchAction&&!std::strcmp(action,searchAction)){ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleCenterY);searchScroll=false;}
    }
    std::vector<std::string> sections(unsigned file)const{
        std::vector<std::string> out;if(!snapshot)return out;
        for(const auto& f:snapshot->fields)if(f.file==file&&std::find(out.begin(),out.end(),f.section)==out.end())out.push_back(f.section);
        std::sort(out.begin(),out.end(),[](const std::string& a,const std::string& b){
            if(a=="default"||b=="default")return a=="default"&&b!="default";
            return regionLabel(a)<regionLabel(b);});
        return out;
    }
    void refreshRegionChoices(){
        if(!snapshot||regionChoicesSnapshot==snapshot.get())return;
        regionChoices.clear();
        std::map<std::string,RegionChoice> choices;
        const auto appearance=sections(D::Celestial);
        const std::set<std::string> appearanceKeys(appearance.begin(),appearance.end());
        std::set<std::string> linkedSlimeAreas;
        for(const auto& section:sections(D::ShadowRange))choices[section].shadow=section;
        for(const auto& section:appearance){
            if(section=="Appearance")continue;
            auto key=section;
            if(section.size()>7&&section.compare(section.size()-7,7,"@inside")==0){
                const auto area=section.substr(0,section.size()-7);
                if(choices.count(area)&&!appearanceKeys.count(area))key=area;
            }
            auto& choice=choices[key];
            choice.appearance=section;
            if(!mapDefaultSection(section)){
                const auto id=NorthlightSettings::liquidAreaKey(section);
                if(draft.field(NorthlightSettings::WaterFile,"RegionalSlime",id)){
                    choice.slime=id;
                    linkedSlimeAreas.insert(id);
                }
            }
        }
        for(const auto* field:fields(NorthlightSettings::WaterFile))
            if(field->available&&field->section=="RegionalSlime"&&!linkedSlimeAreas.count(field->key))
                choices[field->key].slime=field->key;
        for(auto& [key,choice]:choices){
            choice.key=key;choice.group=regionGroup(key);
            choice.label=key!="default"&&key==choice.slime?slimeRegionLabel(key):regionLabel(key);
            choice.search=folded(choice.label+" "+key+" "+choice.appearance+" "+choice.group+" "+choice.slime);
            regionChoices.push_back(std::move(choice));
        }
        const auto inGroupOrder=[](const RegionChoice& a,const RegionChoice& b){
            const int left=regionGroupOrder(a.group),right=regionGroupOrder(b.group);
            return left==right?a.label<b.label:left<right;
        };
        std::sort(regionChoices.begin(),regionChoices.end(),inGroupOrder);
        if(!choices.count(region))region="default";
        regionChoicesSnapshot=snapshot.get();
    }
    const RegionChoice* selectedRegion()const{
        const auto choice=std::find_if(regionChoices.begin(),regionChoices.end(),[&](const auto& item){return item.key==region;});
        return choice==regionChoices.end()?nullptr:&*choice;
    }
    std::string appearanceRegion()const{
        const auto* choice=selectedRegion();
        return choice?choice->appearance:std::string{};
    }
    void pickRegion(bool time=false){
        ImGui::PushID("region-scope");
        const bool inlineTime=time&&ImGui::GetContentRegionAvail().x>=460*scale;
        const auto* current=selectedRegion();
        ImGui::AlignTextToFramePadding();ImGui::TextUnformatted("Region");ImGui::SameLine();
        ImGui::SetNextItemWidth(inlineTime?220*scale:-FLT_MIN);
        if(ImGui::BeginCombo("##region",current?current->label.c_str():"All regions (default)",ImGuiComboFlags_HeightLarge)){
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputTextWithHint("##region-search","Name, map or ID",regionFilter.data(),regionFilter.size());
            const char* maps[]={"","Azeroth:","Kalimdor:","Expansion01:","Northrend:"};
            const char* labels[]={"All maps","Eastern Kingdoms","Kalimdor","Outland","Northrend"};
            ImGui::SetNextItemWidth(-FLT_MIN);ImGui::Combo("##region-map",&regionMap,labels,IM_ARRAYSIZE(labels));
            ImGui::Separator();
            const std::string query=folded(regionFilter.data());std::string visibleGroup;bool found=false;
            for(const auto& choice:regionChoices){
                if(regionMap&&choice.key!="default"&&choice.key.rfind(maps[regionMap],0)!=0)continue;
                if(!query.empty()&&choice.search.find(query)==choice.search.npos)continue;
                if(choice.group!=visibleGroup){
                    if(found)ImGui::Spacing();
                    ImGui::TextDisabled("%s",choice.group.c_str());visibleGroup=choice.group;
                }
                const bool active=choice.key==region;
                ImGui::PushID(choice.key.c_str());
                if(ImGui::Selectable(choice.label.c_str(),active)){region=choice.key;regionFilter[0]='\0';regionMap=0;searchField.clear();}
                if(active)ImGui::SetItemDefaultFocus();found=true;
                ImGui::PopID();
            }
            if(!found)ImGui::TextDisabled("No matches.");
            ImGui::EndCombo();
        }
        if(time)for(unsigned i=0;i<TimeTitles.size();++i){
            if(i||inlineTime)ImGui::SameLine();
            if(ImGui::RadioButton(TimeTitles[i],editTime==int(i))){editTime=int(i);searchField.clear();}
        }
        ImGui::PopID();
    }
    // The curve graph: click an empty spot to add a point and drag it; the selected point has two handles that bend
    // the curve on either side; right-click removes a point, or a handle.
    void gradeEditor(NorthlightTone::TimeStop time,const std::string& appearance){
        namespace T=NorthlightTone;
        ImGui::PushID(int(time));
        if(const Field* f=draft.field(D::Celestial,appearance,T::vibranceKey(time));f&&f->available)
            loose("colour-grade",{f});
        if(!navigation.advanced){ImGui::PopID();return;}
        const char* channels[]={"Brightness","Red","Green","Blue"};
        for(int i=0;i<4;++i){
            if(i)ImGui::SameLine();
            ImGui::RadioButton(channels[i],&curveChannel,i);
        }
        const Field* pointsField=draft.field(D::Celestial,appearance,T::pointsKey(time,curveChannel));
        const Field* levels[5]{};
        T::Curve saved;
        for(unsigned i=0;i<5;++i){
            levels[i]=draft.field(D::Celestial,appearance,T::gradeKey(time,curveChannel,i));
            if(!levels[i]||!levels[i]->available||!pointsField||!pointsField->available){ImGui::PopID();return;}
            float lo,hi;
            *T::parameter(saved,i,lo,hi)=float(number(draft.effective(*levels[i])));
        }
        T::parseCurve(draft.effective(*pointsField),saved.points);
        if(ImGui::RadioButton("Curve",!levelSliders))levelSliders=false;
        ImGui::SameLine();
        if(ImGui::RadioButton("Levels",levelSliders))levelSliders=true;
        const auto inheritCurve=[&]{
            if(ImGui::Button("Inherit curve")){
                inherit(*pointsField);
                for(const Field* level:levels)inherit(*level);
                selectedPoint=-1;
            }
        };
        if(levelSliders){
            const bool custom=draft.effective(*pointsField)!="levels";
            if(custom){
                W::hint("A custom curve is active. Switching to levels replaces its points.");
                if(ImGui::Button("Use the level sliders"))set(*pointsField,"levels");
            }
            ImGui::BeginDisabled(custom);
            if(beginRows("curve-values")){
                const char* names[]={"Low input","Low bend","Shadows","Midtones","Highlights"};
                for(unsigned i=0;i<std::size(levels);++i)row(*levels[i],names[i]);
                ImGui::EndTable();
            }
            ImGui::EndDisabled();
        }else drawCurve(*pointsField,saved);
        inheritCurve();
        drawColourRanges(time,appearance);
        ImGui::PopID();
    }
    void drawCurve(const Field& field,const NorthlightTone::Curve& saved){
        namespace T=NorthlightTone;
        // While something is dragged, the points under the mouse are the curve; the look follows a few times a second.
        const std::string shown=field.id();
        if(curveShown!=shown){curveShown=shown;selectedPoint=-1;curveDrag=CurveDrag::None;}
        if(curveDrag==CurveDrag::None)curvePoints=T::pointsOf(saved);
        T::PointList& list=curvePoints;
        if(selectedPoint>=int(list.count))selectedPoint=-1;
        const T::Shape curve=T::shape(T::curveOf(list));
        const ImVec2 origin=ImGui::GetCursorScreenPos();
        // Square, so a slope on screen is the slope of the curve; the channel choice and readout sit beside it.
        const float side=std::clamp(ImGui::GetContentRegionAvail().x*.46f,190*scale,300*scale);
        const ImVec2 size(side,side);
        const float pad=6*scale,w=std::max(size.x-2*pad,1.f),h=size.y-2*pad;
        auto pos=[&](float x,float y){return ImVec2(origin.x+pad+x*w,origin.y+pad+(1-y)*h);};
        // A handle's end: sideways by its reach, up or down by the slope of that side.
        auto handleEnd=[&](int i,bool out){
            const float reach=T::handleReach(list,unsigned(i),out)*(out?1.f:-1.f);
            const auto& knot=curve.knots[unsigned(i)+1];
            return pos(list.points[i].x+reach,list.points[i].y+float(out?knot.out:knot.in)*reach);
        };
        ImGui::InvisibleButton("Curve graph",size);
        jumpTo(field);
        const auto mouse=ImGui::GetIO().MousePos;
        const float mouseX=(mouse.x+curveDragOffset.x-origin.x-pad)/w,mouseY=1-(mouse.y+curveDragOffset.y-origin.y-pad)/h;
        auto commit=[&]{
            const auto text=T::curveText(T::curveOf(list).points.data());
            if(text!=draft.effective(field))set(field,text);
        };
        int hoverPoint=-1;CurveDrag hoverHandle=CurveDrag::None;
        if(ImGui::IsItemHovered()&&curveDrag==CurveDrag::None){
            float best=12*scale;
            if(selectedPoint>=0)for(const bool out:{false,true}){
                const auto end=handleEnd(selectedPoint,out);
                const float dist=std::hypot(mouse.x-end.x,mouse.y-end.y);
                if(dist<best){best=dist;hoverHandle=out?CurveDrag::HandleOut:CurveDrag::HandleIn;}
            }
            if(hoverHandle==CurveDrag::None)for(int i=0;i<int(list.count);++i){
                const auto pt=pos(list.points[i].x,list.points[i].y);
                const float dist=std::hypot(mouse.x-pt.x,mouse.y-pt.y);
                if(dist<best){best=dist;hoverPoint=i;}
            }
            if(ImGui::IsMouseClicked(ImGuiMouseButton_Right)&&!locked()){
                if(hoverHandle!=CurveDrag::None){
                    auto& point=list.points[selectedPoint];
                    (hoverHandle==CurveDrag::HandleOut?point.out:point.in)=T::StraightHandle;commit();
                }else if(hoverPoint>=0){T::removePoint(list,unsigned(hoverPoint));selectedPoint=-1;hoverPoint=-1;commit();}
            }
        }
        if(ImGui::IsItemActivated()){
            curveDragged=false;curveDragOffset={};
            if(hoverHandle!=CurveDrag::None){
                curveDrag=hoverHandle;
                const auto end=handleEnd(selectedPoint,hoverHandle==CurveDrag::HandleOut);
                curveDragOffset={end.x-mouse.x,end.y-mouse.y};
            }else if(hoverPoint>=0){
                curveDrag=CurveDrag::Point;selectedPoint=hoverPoint;
                const auto pt=pos(list.points[hoverPoint].x,list.points[hoverPoint].y);
                curveDragOffset={pt.x-mouse.x,pt.y-mouse.y};
            }else{
                const int added=T::addPoint(list,(mouse.x-origin.x-pad)/w,1-(mouse.y-origin.y-pad)/h);
                if(added>=0){selectedPoint=added;curveDrag=CurveDrag::Point;commit();}
            }
        }
        if(curveDrag!=CurveDrag::None&&ImGui::IsItemActive()&&ImGui::IsMouseDragging(ImGuiMouseButton_Left,1.f))curveDragged=true;
        if(curveDrag!=CurveDrag::None&&curveDragged&&selectedPoint>=0&&(ImGui::IsItemActive()||ImGui::IsItemDeactivated())){
            if(curveDrag==CurveDrag::Point)T::movePoint(list,unsigned(selectedPoint),mouseX,mouseY);
            else{
                const bool out=curveDrag==CurveDrag::HandleOut;
                const float run=mouseX-list.points[selectedPoint].x,rise=mouseY-list.points[selectedPoint].y;
                // The handle keeps to its own side of the point; Alt moves it alone, otherwise the other follows in line.
                if(out?run>.004f:run<-.004f)T::setHandle(list,unsigned(selectedPoint),out,rise/run,!ImGui::GetIO().KeyAlt);
            }
            if(ImGui::IsItemDeactivated()||ImGui::GetTime()>=nextCurvePreview){commit();nextCurvePreview=ImGui::GetTime()+.12;}
        }
        if(ImGui::IsItemDeactivated())curveDrag=CurveDrag::None;
        auto* draw=ImGui::GetWindowDrawList();
        draw->AddRectFilled(origin,{origin.x+size.x,origin.y+size.y},IM_COL32(27,33,39,255),3);
        for(int i=1;i<4;++i){
            draw->AddLine(pos(i*.25f,0),pos(i*.25f,1),IM_COL32(57,67,75,255));
            draw->AddLine(pos(0,i*.25f),pos(1,i*.25f),IM_COL32(57,67,75,255));
        }
        draw->AddLine(pos(0,0),pos(1,1),IM_COL32(100,109,115,255));
        const ImU32 inks[]={IM_COL32(226,223,209,255),IM_COL32(255,139,128,255),IM_COL32(130,220,165,255),IM_COL32(133,186,255,255)};
        draw->PushClipRect(origin,{origin.x+size.x,origin.y+size.y},true);
        const T::Shape drawn=T::shape(T::curveOf(list));
        ImVec2 last=pos(0,0);
        for(int i=1;i<=120;++i){
            const float x=i/120.f;
            const auto pt=pos(x,std::clamp(T::sample(drawn,x),0.f,1.f));
            draw->AddLine(last,pt,inks[curveChannel],2*scale);last=pt;
        }
        if(selectedPoint>=0)for(const bool out:{false,true}){
            const auto pt=pos(list.points[selectedPoint].x,list.points[selectedPoint].y);
            const float reach=T::handleReach(list,unsigned(selectedPoint),out)*(out?1.f:-1.f);
            const auto& knot=drawn.knots[unsigned(selectedPoint)+1];
            const auto end=pos(list.points[selectedPoint].x+reach,list.points[selectedPoint].y+float(out?knot.out:knot.in)*reach);
            const bool set=T::hasHandle(out?list.points[selectedPoint].out:list.points[selectedPoint].in);
            const bool hot=hoverHandle==(out?CurveDrag::HandleOut:CurveDrag::HandleIn)||curveDrag==(out?CurveDrag::HandleOut:CurveDrag::HandleIn);
            draw->AddLine(pt,end,IM_COL32(200,205,210,set?255:120),1.2f*scale);
            const float r=(hot?4.5f:3.5f)*scale;
            if(set)draw->AddRectFilled({end.x-r,end.y-r},{end.x+r,end.y+r},IM_COL32(226,230,234,255));
            else{draw->AddRectFilled({end.x-r,end.y-r},{end.x+r,end.y+r},IM_COL32(27,33,39,255));draw->AddRect({end.x-r,end.y-r},{end.x+r,end.y+r},IM_COL32(200,205,210,200));}
        }
        for(int i=0;i<int(list.count);++i){
            const auto pt=pos(list.points[i].x,list.points[i].y);
            if(selectedPoint==i)draw->AddCircleFilled(pt,5.5f*scale,inks[curveChannel]);
            else{draw->AddCircleFilled(pt,4.5f*scale,IM_COL32(27,33,39,255));draw->AddCircle(pt,4.5f*scale,inks[curveChannel],0,(hoverPoint==i?2.4f:1.5f)*scale);}
        }
        draw->PopClipRect();
        ImGui::SameLine();ImGui::BeginGroup();
        ImGui::Spacing();
        if(selectedPoint>=0){
            const auto& point=list.points[selectedPoint];
            ImGui::Text("Point %d of %u: %.0f%% in, %.1f%% out (%+.1f)",selectedPoint+1,list.count,100*point.x,100*point.y,100*(point.y-point.x));
        }else if(list.count)ImGui::Text("%u points",list.count);
        else ImGui::TextUnformatted("A straight line: no points");
        ImGui::TextDisabled("Click to add. Right-click to remove.");
        Index::hint("Drag a point to move it. Bend the curve with its handles. Hold Alt to move one handle alone.");
        ImGui::BeginDisabled(selectedPoint<0);
        if(ImGui::Button("Remove point")&&selectedPoint>=0){T::removePoint(list,unsigned(selectedPoint));selectedPoint=-1;commit();}
        ImGui::SameLine();
        if(ImGui::Button("Remove handles")&&selectedPoint>=0){list.points[selectedPoint].in=list.points[selectedPoint].out=T::StraightHandle;commit();}
        ImGui::EndDisabled();
        // Preserve precise entry and copy/paste without a second permanent editor.
        if(ImGui::Button("Curve data..."))ImGui::OpenPopup("##curve-data");
        if(ImGui::BeginPopup("##curve-data")){
            ImGui::TextUnformatted("Curve points");
            ImGui::SetNextItemWidth(std::min(ImGui::GetIO().DisplaySize.x*.7f,30*ImGui::GetFontSize()));
            control(field);
            ImGui::TextDisabled("Press Enter to apply.");
            ImGui::EndPopup();
        }
        ImGui::Button("Hold to compare");
        if(ImGui::IsItemActive())compareRequested=true;
        ImGui::EndGroup();
    }
    void drawColourRanges(NorthlightTone::TimeStop time,const std::string& appearance){
        // Choose one colour range, then its three adjustments.
        ImGui::Spacing();
        ImGui::TextColored(Color::Heading,"Colour ranges");
        auto bandTitle=[](NorthlightTone::HueBand band){
            std::string title=NorthlightTone::bandName(band);
            if(!title.empty())title[0]=char(std::toupper(static_cast<unsigned char>(title[0])));
            return title;
        };
        // Red, Green and Blue are also channel names above: the ranges need their own ID scope.
        ImGui::PushID("ranges");
        int index=0;
        for(const auto band:HueBands){if(index)ImGui::SameLine();ImGui::RadioButton(bandTitle(band).c_str(),&selectedBand,index);++index;}
        ImGui::PopID();
        index=0;
        for(const auto band:HueBands){
            if(index++!=selectedBand)continue;
            const Field* values[3]{};
            bool canReset=false,any=false;
            for(unsigned i=0;i<SelectiveProperties.size();++i){
                const auto key=NorthlightTone::selectiveKey(time,band,SelectiveProperties[i]);
                values[i]=draft.field(D::Celestial,appearance,key);
                if(values[i]&&values[i]->available){any=true;canReset|=D::canInherit(*values[i]);}
            }
            if(!any)continue;
            ImGui::PushID(int(band));
            if(beginRows("selective-adjustments")){
                for(unsigned i=0;i<SelectiveProperties.size();++i)if(values[i]){
                    std::string label=NorthlightTone::propertyName(SelectiveProperties[i]);
                    std::replace(label.begin(),label.end(),'_',' ');
                    if(!label.empty())label[0]=char(std::toupper(static_cast<unsigned char>(label[0])));
                    if(SelectiveProperties[i]==NorthlightTone::SelectiveProperty::HueShift)label+=" (degrees)";
                    row(*values[i],label.c_str());
                }
                ImGui::EndTable();
            }
            ImGui::BeginDisabled(!canReset||locked());
            if(ImGui::SmallButton("Inherit range"))for(const Field* f:values)if(f&&f->available&&D::canInherit(*f))inherit(*f);
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        W::hint("Ranges affect nearby hues after the curve. Ranges and vibrance require filterable 16-bit colour volumes.");
    }
    // A regional strength as one table row. It has three states: follow the parent region, pinned off here, or tuned here.
    void regionalRow(const Field& f,const char* title){
        if(!f.available)return;
        ImGui::PushID(f.id().c_str());
        ImGui::TableNextRow();ImGui::TableSetColumnIndex(0);
        marker(f);ImGui::AlignTextToFramePadding();
        ImGui::PushTextWrapPos(0);
        if(!searchField.empty()&&searchField==f.id())ImGui::TextColored(Color::Accent,"%s",title);
        else if(draft.edited(f))ImGui::TextColored(Color::Edited,"%s",title);else ImGui::TextUnformatted(title);
        ImGui::PopTextWrapPos();
        jumpTo(f);
        ImGui::TableSetColumnIndex(1);
        const auto value=draft.effective(f);
        const std::string mode=!draft.overrides(f)?"Inherit":number(value)==0?"Off":"Tuned";
        ImGui::BeginDisabled(locked());
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x*0.36f);
        if(ImGui::BeginCombo("##mode",mode.c_str())){
            for(const char* choice:{"Inherit","Off","Tuned"})if(ImGui::Selectable(choice,mode==choice)){
                if(std::string(choice)=="Inherit")inherit(f);
                else{draft.pin(f,std::string(choice)=="Off"?"0":number(value)>0?value:"0.5");edited(f);}
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if(mode=="Tuned")control(f);
        else{
            ImGui::AlignTextToFramePadding();
            if(mode=="Inherit")ImGui::TextDisabled("follows parent: %s",value.c_str());else ImGui::TextDisabled("off in this region");
        }
        ImGui::EndDisabled();
        ImGui::TableSetColumnIndex(2);
        Index::pinButton(navigation,f.id());
        ImGui::PopID();
    }
    void celestialTab(const std::string& appearance){
        std::vector<const Field*> controls;
        const auto* local=draft.field(D::Celestial,appearance,Index::LocalHighlight);
        if(local&&local->available&&navigation.advanced)controls.push_back(local);
        loose("celestial-controls",controls);
        ImGui::Spacing();
        if(appearance.empty())return;
        const auto sky=skyByRegion.find(appearance);
        if(sky==skyByRegion.end())return;
        std::map<std::string,const Field*> byKey;
        for(const auto* f:sky->second)byKey[f->key]=f;
        std::map<std::string,bool> used;
        for(const auto& key:NorthlightSettings::AppearanceKeys)used[key]=true;
        used[Index::LocalHighlight]=true;
        ImGui::PushID(appearance.c_str());
        for(const auto& g:CelestialGroups)group(g,byKey,used);
        std::vector<const Field*> rest;for(auto& k:byKey)if(!used[k.first])rest.push_back(k.second);
        if(navigation.advanced)loose("rest",rest);
        ImGui::PopID();
    }
    void shadowRangeTab(){
        W::hint("Save and restart to apply shadow range changes.");
        if(const Field* base=draft.field(D::ShadowRange,"default","terrain_radius")){
            if(beginRows("default-range")){row(*base,"Default reach (yards)");ImGui::EndTable();}
        }

        const auto* scope=selectedRegion();
        if(!scope||scope->shadow.empty())W::hint("Showing the shared shadow range for this region.");
        else if(scope->shadow!="default")if(const auto* field=draft.field(D::ShadowRange,scope->shadow,"terrain_radius")){
            if(beginRows("zone-range")){row(*field,scope->label.c_str());ImGui::EndTable();}
            W::hint("Right-click a zone to restore the default.");
        }
    }

    // ---- Footer ----
    std::size_t restartPending()const{
        std::size_t n=0;if(!snapshot)return n;
        for(auto i:restartFields)if(draft.restartPending(snapshot->fields[i]))++n;
        return n;
    }
    void statusLine(){
        using S=NorthlightSettings::Status::State;
        if(!service){ImGui::TextColored(Color::Bad,"Settings are unavailable (see northlight-renderer.log).");return;}
        if(!note.empty()){ImGui::TextColored(Color::Bad,"%s",note.c_str());return;}
        if(!snapshot){ImGui::TextColored(Color::Muted,status.state==S::Error?"%s":"Loading settings...",status.message.c_str());return;}
        if(saving||status.state==S::Busy)ImGui::TextColored(Color::Edited,"%s",saving?"Saving...":"Working...");
        else if(status.state==S::Error)ImGui::TextColored(Color::Bad,"%s",status.message.empty()?"The last request failed.":status.message.c_str());
        else if(!savedLook.empty())ImGui::TextColored(Color::Good,"%s",savedLook.c_str());
        else if(!draft.empty())ImGui::TextColored(Color::Edited,"%u unsaved change%s%s",unsigned(draft.size()),draft.size()==1?"":"s",previewing?" (previewing)":"");
        else if(status.state==S::Saved)ImGui::TextColored(Color::Good,"%s",status.message.empty()?"Saved.":status.message.c_str());
        else ImGui::TextColored(Color::Muted,"No unsaved changes.");
        if(status.restartRequired||restartPending()){ImGui::SameLine();ImGui::TextColored(Color::Restart,"  R: restart required");}
    }
    void compareSaved(bool held){
        if(held==comparingSaved)return;
        comparingSaved=held;
        wantClear=held;
        wantPreview=!held;
    }
    void footer(){
        ImGui::Separator();
        statusLine();
        const bool available=!locked()&&service;
        ImGui::BeginDisabled(!available||navigation.page==Page::Performance||searchText[0]);
        if(ImGui::Button("Defaults..."))confirm=Confirm::Factory;
        ImGui::EndDisabled();
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)&&!searchText[0])ImGui::SetTooltip("%s",factoryScope().c_str());
        ImGui::SameLine();
        ImGui::BeginDisabled(!available);
        std::size_t hidden=0;
        if(snapshot)draft.forEachEdit([&](std::size_t i){if(!visibleSetting(snapshot->fields[i]))++hidden;});
        Index::review(draft.size(),hidden,[&]{
            const Field* undo=nullptr;
            draft.forEachEdit([&](std::size_t i){
                const auto& f=snapshot->fields[i];
                if(!visibleSetting(f))return;
                const auto where=f.section=="RegionalSlime"?slimeRegionLabel(f.key):regionLabel(f.section);
                if(Index::undoRow(f.id().c_str(),fieldLabel(f).c_str(),where+" / "+f.key,
                    optionLabel(f,draft.saved(f)),optionLabel(f,draft.effective(f))))undo=&f;
            });
            if(undo){draft.discard(*undo);live.erase(undo->id());edited(*undo);}
        });
        ImGui::EndDisabled();
        ImGui::SameLine();
        bool liveChanges=false;
        if(snapshot)draft.forEachEdit([&](std::size_t i){liveChanges|=snapshot->fields[i].apply==ApplyMode::FrameBoundary;});
        ImGui::BeginDisabled(!available||!liveChanges);
        ImGui::Button("Compare");
        compareSaved(ImGui::IsItemActive());
        ImGui::EndDisabled();
        Index::hint("Hold to see saved settings. Release to restore the live preview.");
        const float actions=buttonWidth("Revert")+buttonWidth("Save")+ImGui::GetStyle().ItemSpacing.x;
        alignRight(actions);
        ImGui::BeginDisabled(!available||(draft.empty()&&!previewing));
        if(ImGui::Button("Revert"))revert();
        ImGui::EndDisabled();
        Index::hint("Discard all unsaved changes and restore the saved settings.");
        ImGui::SameLine();
        // Let queued previews finish before submitting the commit.
        const bool idle=status.state!=NorthlightSettings::Status::State::Busy;
        if(Index::saveButton("Save",available&&!draft.empty()&&idle,hidden))save();
        Index::hint("Write changes to the INI files. Settings marked R apply after a restart.");
    }
    void compareOverlay(){
        if(!comparingSaved)return;
        // Submit the panel first to keep the Compare button active.
        // Hide this window tree only. Other overlays and the game keep rendering.
        ImGui::SetWindowHiddenAndSkipItemsForCurrentFrame(ImGui::GetCurrentWindow());
        calibrationPatches.clear();
        const auto* view=ImGui::GetMainViewport();
        const char* label="Saved settings";
        const auto size=ImGui::CalcTextSize(label);
        const float pad=ImGui::GetFontSize()*.7f;
        const ImVec2 origin(view->WorkPos.x+(view->WorkSize.x-size.x)*.5f,view->WorkPos.y+view->WorkSize.y-4*pad-size.y);
        auto* draw=ImGui::GetForegroundDrawList();
        draw->AddRectFilled({origin.x-pad,origin.y-pad},{origin.x+size.x+pad,origin.y+size.y+pad},u32(Index::Ink),pad*.5f);
        draw->AddText(origin,u32(Index::Ice),label);
    }
    std::string factoryScope()const{
        const Page page=navigation.page;
        if(page==Page::Overview)return "Reset effects and presets. Keep engine mode, pins and shortcuts.";
        auto text=std::string("Restore the visible settings on ")+Index::info(page).title+".";
        if(page==Page::Atmosphere||page==Page::Grading||
           (navigation.advanced&&(page==Page::Water||page==Page::Lighting)))
            text+=" Regional changes apply only to "+regionLabel(region)+".";
        return text;
    }
    void factoryDefaults(){
        const auto page=navigation.page;
        const auto* scope=selectedRegion();
        const auto appearance=appearanceRegion();
        const auto* engine=engineMode();
        for(const auto* f:pageFields(page)){
            if(!visibleField(page,*f)||f==engine)continue;
            if(f->file==D::Celestial&&f->section!="Appearance"&&f->section!=appearance)continue;
            if(f->file==D::ShadowRange&&(!scope||f->section!=scope->shadow))continue;
            if(f->section=="RegionalSlime"&&(!scope||scope->slime!=f->key))continue;
            draft.factory(*f);live.erase(f->id());edited(*f);
        }
    }
    // The sky style has a separate onboarding step. Keep it and non-visual
    // controls intact when changing the rendering budget.
    template<class Apply> void presetEdits(const std::string& choice,Apply apply){
        for(const Field* f:fields(D::Quality)){
            if(!D::canInherit(*f)||Index::configOnly(f->key)||f->key=="Preset"||f->key=="CelestialStyle"||
               f->key=="Effects"||f->key=="Diagnostics"||f->key=="RenderProfile"||f->key=="NameMaskDebug")continue;
            apply(*f,"~");
        }
        draft.waterTier(choice,apply);
    }
    void choosePreset(){
        const Field* preset=draft.quality("Preset");if(!preset)return;
        presetEdits(presetChoice,[&](const Field& f,const char* value){
            if(f.file==D::Quality)inherit(f);else set(f,value);
        });
        if(presetCelestial)for(const Field* f:pageFields(Page::Atmosphere))if(f->file==D::Celestial&&!NorthlightAppearancePresets::visualKey(f->key)){draft.factory(*f);live.erase(f->id());edited(*f);}
        if(presetRange)for(const Field* f:fields(D::ShadowRange))if(f->available){draft.factory(*f);live.erase(f->id());edited(*f);}
        set(*preset,presetChoice);
    }
    void modals(){
        if(confirm==Confirm::Preset)ImGui::OpenPopup("Choose preset?");
        if(confirm==Confirm::Factory)ImGui::OpenPopup("Restore defaults?");
        if(appearancePresetDeleteModal){ImGui::OpenPopup("Delete preset?");appearancePresetDeleteModal=false;}
        confirm=Confirm::None;
        const ImVec2 centre=ImGui::GetMainViewport()->GetCenter();
        auto ask=[&](const char* title,const char* body,const char* yes,auto&& accept){
            ImGui::SetNextWindowPos(centre,ImGuiCond_Appearing,ImVec2(0.5f,0.5f));
            if(!ImGui::BeginPopupModal(title,nullptr,ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoSavedSettings))return;
            ImGui::PushTextWrapPos(ImGui::GetFontSize()*26);ImGui::TextWrapped("%s",body);ImGui::PopTextWrapPos();
            ImGui::TextColored(Color::Muted,"Nothing is written until you press Save.");
            ImGui::Spacing();
            if(ImGui::Button(yes)){accept();ImGui::CloseCurrentPopup();}
            ImGui::SameLine();
            if(ImGui::Button("Cancel")||ImGui::IsKeyPressed(ImGuiKey_Escape))ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        };
        ImGui::SetNextWindowPos(centre,ImGuiCond_Appearing,ImVec2(0.5f,0.5f));
        if(ImGui::BeginPopupModal("Choose preset?",nullptr,ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoSavedSettings)){
            ImGui::PushTextWrapPos(ImGui::GetFontSize()*26);
            ImGui::TextWrapped("Use %s for effects and supported water reflections? This clears custom effect settings.",presetChoice.c_str());
            ImGui::PopTextWrapPos();
            ImGui::Checkbox("Reset sun, moon and local highlights in all regions",&presetCelestial);
            ImGui::Checkbox("Reset shadow range in all regions",&presetRange);
            ImGui::TextColored(Color::Muted,"Display and engine settings are kept. Nothing is written until you press Save.");
            ImGui::Spacing();
            if(ImGui::Button("Choose preset")){choosePreset();ImGui::CloseCurrentPopup();}
            ImGui::SameLine();
            if(ImGui::Button("Cancel")||ImGui::IsKeyPressed(ImGuiKey_Escape))ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        const std::string scope=factoryScope();
        ask("Restore defaults?",scope.c_str(),"Restore",[&]{factoryDefaults();});
        ImGui::SetNextWindowPos(centre,ImGuiCond_Appearing,ImVec2(0.5f,0.5f));
        ImGui::SetNextWindowSizeConstraints(ImVec2(440*scale,0),ImVec2(440*scale,FLT_MAX));
        if(ImGui::BeginPopupModal("Delete preset?",nullptr,ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoSavedSettings)){
            ImGui::TextWrapped("Delete your preset %s? Its file is removed from appearance-presets at once and Revert does not bring it back. If it is the look in use, the world returns to Default.",appearancePresetToDelete.c_str());
            ImGui::Spacing();
            ImGui::BeginDisabled(locked()||status.state==NorthlightSettings::Status::State::Busy);
            if(ImGui::Button("Delete preset")){deleteAppearancePreset();if(deletingAppearancePreset)ImGui::CloseCurrentPopup();}
            ImGui::EndDisabled();ImGui::SameLine();
            if(ImGui::Button("Cancel")||ImGui::IsKeyPressed(ImGuiKey_Escape))ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
    }
};

SettingsPanel::SettingsPanel(std::shared_ptr<NorthlightSettings::Service> service,std::string hotkey,CalibrationDraw calibration,bool vulkan,const char* unavailableReason,void (*diagnostics)(float scale),void (*lightEmitters)(float scale)):s(std::make_unique<State>()){s->service=std::move(service);s->hotkey=std::move(hotkey);s->calibrationDraw=std::move(calibration);s->vulkan=vulkan;if(unavailableReason)s->hostUnavailableReason=unavailableReason;s->hostDiagnostics=diagnostics;s->hostLightEmitters=lightEmitters;}
SettingsPanel::~SettingsPanel(){s->cancelIntroductionPreview();}
void SettingsPanel::opened(){s->cancelIntroductionPreview();s->wantSnapshot=true;}
bool SettingsPanel::needsWelcomeFont()const{return s->service&&s->service->needsIntroduction();}
void SettingsPanel::welcomeFont(ImFont* font){s->introduction.headingFont=font;}
void SettingsPanel::poll(){s->cancelIntroductionPreview();s->compareSaved(false);if(s->comparing){s->comparing=false;s->wantPreview=true;}s->poll();}
bool SettingsPanel::pending()const{return s->service&&(s->wantSnapshot||s->wantPreview||s->wantClear||s->saving||s->awaitingSnapshot||s->deletingAppearancePreset||s->previewingIntroduction);}
bool SettingsPanel::unsaved()const{return !s->draft.empty();}
void SettingsPanel::performanceDevice(IDirect3DDevice9* device){
    NorthlightPerformance::Adapter info;info.owner=reinterpret_cast<uintptr_t>(device);D3DDEVICE_CREATION_PARAMETERS cp{};
    if(device&&SUCCEEDED(device->GetCreationParameters(&cp))){info.window=cp.hFocusWindow;IDirect3D9* api=nullptr;
        if(SUCCEEDED(device->GetDirect3D(&api))&&api){D3DADAPTER_IDENTIFIER9 id{};if(SUCCEEDED(api->GetAdapterIdentifier(cp.AdapterOrdinal,0,&id))){info.vendor=id.VendorId;info.device=id.DeviceId;std::snprintf(info.name,sizeof info.name,"%s",id.Description);}
            IDirect3D9Ex* ex=nullptr;if(SUCCEEDED(api->QueryInterface(__uuidof(IDirect3D9Ex),reinterpret_cast<void**>(&ex)))&&ex){LUID luid{};if(SUCCEEDED(ex->GetAdapterLUID(cp.AdapterOrdinal,&luid)))info.luid=uint64_t(uint32_t(luid.HighPart))<<32|luid.LowPart;ex->Release();}api->Release();}
        IDirect3DSwapChain9* chain=nullptr;if(SUCCEEDED(device->GetSwapChain(0,&chain))&&chain){D3DPRESENT_PARAMETERS pp{};if(SUCCEEDED(chain->GetPresentParameters(&pp))){info.interval=pp.PresentationInterval;if(pp.hDeviceWindow)info.window=pp.hDeviceWindow;}chain->Release();}}
    performanceAdapter(info);
}
void SettingsPanel::performanceAdapter(const NorthlightPerformance::Adapter& info){
    if(s->monitorAdapter.owner==info.owner&&s->monitorAdapter.luid==info.luid&&s->monitorAdapter.vendor==info.vendor&&s->monitorAdapter.device==info.device&&s->monitorAdapter.window==info.window){s->monitorAdapter=info;return;}
    s->hardwareSampler.reset();s->monitorAdapter=info;s->monitorReadAt=0;s->hardware={};s->timing={};
}
bool SettingsPanel::hudEnabled()const{return s->monitoringHud;}
void SettingsPanel::calibrationAvailable(bool available){s->calibrationBackendReady=available;}
void SettingsPanel::graphicsApi(const char* name){s->graphicsApi=name?name:"";}
void SettingsPanel::drawHud(float scale){
    const auto* view=ImGui::GetMainViewport();s->scale=scale;
    ImGui::SetNextWindowPos(ImVec2(view->WorkPos.x+12*scale,view->WorkPos.y+12*scale),ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(350*scale,0),ImGuiCond_Always);ImGui::SetNextWindowBgAlpha(.78f);
    const auto flags=ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoInputs|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoFocusOnAppearing|ImGuiWindowFlags_NoNav|ImGuiWindowFlags_AlwaysAutoResize;
    if(ImGui::Begin("##NorthlightPerformanceHUD",nullptr,flags)){ImGui::SetWindowFontScale(.82f);s->monitorContents(true);}ImGui::End();
}
void SettingsPanel::notice(float scale){
    const ImGuiViewport* view=ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(view->WorkPos.x+12*scale,view->WorkPos.y+view->WorkSize.y-12*scale),ImGuiCond_Always,ImVec2(0,1));
    ImGui::SetNextWindowBgAlpha(0.55f);
    const ImGuiWindowFlags flags=ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoInputs|ImGuiWindowFlags_AlwaysAutoResize|ImGuiWindowFlags_NoSavedSettings|
        ImGuiWindowFlags_NoFocusOnAppearing|ImGuiWindowFlags_NoNav;
    if(ImGui::Begin("##NorthlightUnsaved",nullptr,flags))
        ImGui::TextColored(Color::Edited,"Northlight: unsaved settings%s (%s)",s->previewing?" preview":"",s->hotkey.c_str());
    ImGui::End();
}

bool SettingsPanel::draw(float scale){
    s->calibrationPatches.clear();
    State& st=*s;st.scale=scale;
    st.poll();
    st.compareRequested=false;
    Index::Theme theme(scale);
    bool open=true;
    const auto* view=ImGui::GetMainViewport();
    const float margin=12*scale;
    const ImVec2 maximum(std::max(1.f,view->WorkSize.x-2*margin),std::max(1.f,view->WorkSize.y-2*margin));
    if(st.welcome(view,maximum))return true;
    const ImVec2 initial(std::min(792*scale,maximum.x),std::min(724*scale,maximum.y));
    ImGui::SetNextWindowPos(ImVec2(view->WorkPos.x+std::clamp(view->WorkSize.x-initial.x-margin,0.f,48*scale),
                                  view->WorkPos.y+std::clamp(view->WorkSize.y-initial.y-margin,0.f,96*scale)),ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(initial,ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(560*scale,maximum.x),std::min(360*scale,maximum.y)),maximum);
    char title[96];std::snprintf(title,sizeof title,"Northlight settings | %s | build %.12s###NorthlightSettings",st.graphicsApi.empty()?(st.vulkan?"VULKAN":"D3D9"):st.graphicsApi.c_str(),NORTHLIGHT_SOURCE_ID);
    if(!ImGui::Begin(title,&open,ImGuiWindowFlags_NoCollapse)){
        st.compareSaved(false);
        if(st.comparing){st.comparing=false;st.wantPreview=true;}
        ImGui::End();
        return open;
    }
    const auto& style=ImGui::GetStyle();
    const float footer=ImGui::GetTextLineHeightWithSpacing()+ImGui::GetFrameHeightWithSpacing()+style.ItemSpacing.y*2+style.SeparatorTextBorderSize+2;
    if(st.searchHeader()){
        if(ImGui::BeginChild("search-results",ImVec2(0,-footer)))st.drawSearch();
        ImGui::EndChild();
    }else st.body(footer);
    st.footer();
    st.modals();
    st.compareOverlay();
    ImGui::End();
    if(st.comparing!=st.compareRequested){st.comparing=st.compareRequested;st.wantPreview=true;}
    return open;
}
} // namespace NorthlightOverlay
