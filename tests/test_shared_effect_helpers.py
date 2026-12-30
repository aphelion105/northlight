#!/usr/bin/env python3
# northlight-test:
"""Check that effect hosts consume the common calibration and shader inputs."""
import hashlib
import json
import re
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from scripts.shaders.shader_sources import VBAO_ENTRIES, source_hashes, vbao_source_hash, vbao_source_text

linked = (fp.SCRIPTS / "integrations/wowdecomp/northlight-x64.patch").read_text(encoding="utf-8")
paths = ("WoW/Source/WorldClient/Northlight/VulkanEffects.cpp",
         "WoW/Source/WorldClient/Northlight/VulkanHdr.cpp",
         "WoW/Source/WorldClient/Northlight/VulkanProbes.cpp",
         "WoW/Source/WorldClient/Northlight/VulkanStaticSun.cpp",
         "WoW/Source/WorldClient/Northlight/VulkanPointLights.cpp",
         "Engine/Source/Gx/CGxDeviceVulkan/Vulkan/Effects.cpp",
         "Engine/Source/Gx/CGxDeviceVulkan/CGxDeviceVulkanDraw.cpp",
         "Engine/Source/Gx/CGxDeviceVulkan/Vulkan/Pipelines/Build.cpp",
         "Engine/Source/Gx/CGxDeviceVulkan/Vulkan/Shaders.cpp",
         "Engine/Source/Gx/CGxDeviceVulkan/Vulkan/Frame/Queue.cpp")
linked = {Path(path).name: linked.split("+++ b/" + path, 1)[1].split("diff --git", 1)[0]
          for path in paths}


def consumers(symbol, *files):
    for name in files:
        source = linked[name] if name in linked else fp.src(name).read_text(encoding="utf-8")
        assert symbol in source, f"{name} must use {symbol}"


for helper in ("meterScene(", "decodeRows(", "adaptation(", "presentation(", "Layout::compact(",
               "Layout::reduced(", "NorthlightBloom::useWide(", ".horizontal(", ".vertical("):
    consumers(helper, "hdr_frame.h", "d3d11_hdr.h", "VulkanHdr.cpp", "stock_hdr_world.inl")
consumers("uiRow(", "hdr_frame.h", "d3d11_hdr.h")
consumers("NorthlightSkyComposition::starMaterial(", "renderer.cpp", "d3d11_sky_emission.h", "vk_layer_northlight.cpp")
consumers("EmitterLighting", "world_renderer.h", "d3d11_addon.cpp", "stock_hdr_world.inl",
          "VulkanPointLights.cpp", "VulkanEffects.cpp")
consumers("scatterCeiling(", "world_frame_constants.inl", "d3d11_addon.cpp", "fog_clouds.inl", "VulkanEffects.cpp")
consumers("contactOutput(", "d3d11_addon.cpp", "ao_bloom_matched.inl")
consumers("hdrEmitterRadiance(", "d3d11_spell_fog.hlsl", "d3d11_hdr_emission.hlsl", "d3d11_sky_emission.hlsl")
consumers("celestialSurfaceRadiance(", "d3d11_planets.hlsl")
consumers("skyDomeBackground(", "stock_hdr_resolve.frag")
shared_vk = fp.SCRIPTS / "integrations/wowdecomp/shaders"
for path, symbol in ((fp.SHADERS / "hdr_effects.hlsl", "hdrEmitterRadiance("),
                     (shared_vk / "HdrForwardEmission.glsl", "hdrEmitterRadiance("),
                     (shared_vk / "HdrContactComposite.glsl", "hdrContactEncoded("),
                     (fp.SHADERS / "effects.hlsl", "hdrContactEncoded("),
                     (fp.SHADERS / "celestial_disc_effects.hlsl", "celestialSurfaceRadiance("),
                     (fp.SHADERS / "celestial_disc_effects.hlsl", "skyDomeBackground("),
                     (fp.SHADERS / "aurora_emission.hlsl", "hdrAuroraRadiance("),
                     (fp.src("d3d11_sky_emission.hlsl"), "hdrAuroraRadiance("),
                     (fp.SCRIPTS / "build_vulkan_layer.py", "hdrAuroraRadiance(")):
    assert symbol in path.read_text(encoding="utf-8"), (path.name, symbol)
assert "hdrAuroraRadiance(" in (fp.SCRIPTS / "integrations/wowdecomp/northlight-x64.patch").read_text(encoding="utf-8")

consumers("NorthlightCaustics::cloudGain(", "world_renderer.h", "d3d11_water.h", "VulkanEffects.cpp")
consumers("NorthlightCaustics::cloudTransmission(", "sky_clouds.inl")
consumers("NorthlightHeat::Frame", "world_renderer.h", "d3d11_addon.cpp", "heat_shimmer.inl", "VulkanEffects.cpp")
consumers("NorthlightHeat::options(", "world_renderer.h", "d3d11_addon.cpp", "shared_quality.h", "VulkanEffects.cpp")
consumers("NorthlightHeat::Catalogue", "world_build_pipeline.inl", "d3d11_environment.h", "VulkanPointLights.cpp")
for shader in (fp.SHADERS / "surface_effects.hlsl", fp.src("d3d11_heat_shimmer.hlsl"), fp.src("heat_shimmer.frag"),
               fp.SCRIPTS / "integrations/wowdecomp/shaders/NativeHeatShimmer.frag"):
    text = shader.read_text(encoding="utf-8")
    assert 'heat_shimmer.hlsli"' in text and 'heatSample(' in text, shader

atlas_hosts = ("world_probe_atlas.h", "d3d11_probe_atlas.h", "probe_gi_upload.inl")
consumers("NorthlightImportedFog::", "world_atmospheric_fog.inl", "world_atmosphere_frame.inl", "fog_state.h")
for call in ("admit(", "reprojectRows(", "record("):
    consumers("NorthlightAtmosphereFroxels::" + call, "VulkanEffects.cpp", "fog_froxels.inl")
consumers("NorthlightProbeUpload::Layer", *atlas_hosts)
consumers("NorthlightProbeUpload::needsPatch(", *atlas_hosts)
consumers("NorthlightProbeTexels::coefficients", "probe_atlas_patch.h", "probe_texture_upload.h")
consumers("NorthlightCasterTextures::Layout", "VulkanStaticSun.cpp")
consumers("ownEmitter(", "wmo_lamp_shadow.h", "catalogue_point_shadow.inl", "point_shadow_spans.h")
consumers("NorthlightPointShadow::EmitterIndex<", "wmo_lamp_shadow.h", "static_shadow_scene.h", "catalogue_point_shadow.inl")
consumers("lampOwners.add(", "static_shadow_scene.cpp")
consumers("lampOwners.find(source)", "d3d11_shadows.h")
consumers("owners.contains({index,batch.material})", "d3d11_shadows.h")
consumers("owned.contains(t.material)", "catalogue_point_shadow.inl")
consumers("CasterRun run", "point_shadow_spans.h", "point_shadow_ownership.h")
consumers("NorthlightPointShadow::casterRuns(", "world_point_lamp_shells.inl")
consumers("NorthlightReadbackBudget::check(", "world_renderer.h", "vk_layer_northlight.cpp")
consumers("NorthlightMemoryAdmission::processSample(", "world_renderer.h", "vk_layer_northlight.cpp")
consumers("NorthlightDigest::Sha256", "diagnostic_files.h", "world_gi.cpp", "renderer_assets.cpp")
for name in ("point_shadow_ownership.h", "native_fixture_shadow.h", "capture_readback_budget.h", "diagnostic_files.h"):
    shared = fp.src(name).read_text(encoding="utf-8")
    assert not re.search(r'#include [<"](?:d3d|vulkan|backend_loader|renderer\.cpp)', shared, re.I), name
consumers("tagEmitter(material.lampSourceId", "VulkanStaticSun.cpp")
consumers("excludeEmitter(source", "VulkanPointLights.cpp")
consumers("cubeDepthScale(", "point_shadow_face_pass.h", "point_shadow_cubes.inl")
consumers("NorthlightActorShadowMap::slopeBias(", "directional_gpu_pass.h", "d3d11_actor.h",
          "actor_shadow_draw.inl", "VulkanEffects.cpp")
consumers("point_shadow_filter.hlsli", "local_light_effects.hlsl", "d3d11_world.hlsl")
directional = (fp.SCRIPTS / "integrations/wowdecomp/shaders/DirectionalVisibility.frag").read_text(encoding="utf-8")
for source in (directional, fp.src("world_effects_shadow_sampling.hlsl").read_text()):
    assert "shadowBlockerOffset(" in source and "shadowTentAxis(" in source
assert '#include "world_effects_shadow_kernel.hlsl"' in directional
linked_dir = fp.SCRIPTS / "integrations/wowdecomp"
linked_actors = (linked_dir / "shaders/StaticSunComposite.frag").read_text(encoding="utf-8")
consumers("NorthlightQuality::contactShadowWork(", "world_soft_shadows.inl", "d3d11_addon.cpp",
          "shared_quality.h", "VulkanEffects.cpp")
for source in (linked_actors, fp.src("world_effects_lighting.hlsl").read_text(),
               fp.src("d3d11_world.hlsl").read_text()):
    assert '#include "contact_shadows.hlsli"' in source and "nlContactTrace(" in source
assert "contact_shadows.hlsli" in source_hashes(fp.SHADERS / "world_effects.hlsl")
assert '#include "world_effects_shadow_kernel.hlsl"' in linked_actors
assert "world_effects_shadow_kernel.hlsl" in (linked_dir / "build_vulkan_effects.py").read_text(encoding="utf-8")
actor_path = linked_actors.split("if (!reversed && soft) {", 1)[1].split("}", 1)[0]
assert "actorVisibility(" in actor_path and "regs.c[21].y" in actor_path
for source in (linked_actors, fp.src("world_effects_actor_shadows.hlsl").read_text()):
    for helper in ("actorBlockerTap", "actorShadowReach", "actorShadowSample", "actorShadowResult"):
        assert helper + "(" in source, helper
assert "world_effects_shadow_kernel.hlsl" in source_hashes(fp.SHADERS / "world_effects.hlsl")
atlas = (fp.SCRIPTS / "integrations/wowdecomp/shaders/PointShadowFaces.glsl").read_text(encoding="utf-8")
for source in (atlas, fp.src("point_shadow_filter.hlsli").read_text()):
    assert '#include "point_shadow_taps.hlsli"' in source and "pointShadowTap(" in source
    assert "pointShadowClamp(" in source
    assert source.index("pointShadowWeights(") < source.index("pointShadowTap(")
assert atlas.index("pointShadowTap(") < atlas.index("continue;")
consumers("NorthlightPointShadow::receiverRows(", "world_point_rendering.inl", "point_shadow_cubes.inl")
consumers("roomComposite(", "world_composite.h", "world_composite.inl")
consumers("NorthlightComposite::distancePasses(", "world_composite.h", "world_composite.inl")
consumers("NorthlightJobs::parallelRanges(", "world_point_lamp_shells.inl")
consumers("NorthlightJobs::parallelFloatRanges(", "point_shadow_masks.h", "d3d11_actor_packet.h")
consumers("NorthlightPointShadow::classifyMasks(", "d3d11_shadows.h", "catalogue_point_shadow.inl")
consumers("NorthlightJobs::hostWorkerBudget(", "d3d11_addon.cpp", "shared_quality.h", "VulkanProbes.cpp")
consumers("MovingProbeGroup", "d3d11_probes.h")
consumers("findTagged(", "point_shadow_tags.h", "point_caster_library.h")
consumers("FaceClip", "point_shadow_spans.h", "d3d11_shadows.h", "catalogue_point_shadow.inl", "world_point_rendering.inl")
consumers("PointShadow::FaceClip", "VulkanPointLights.cpp")
consumers("NorthlightPointShadow::CubeNear", "world_point_rendering.inl", "point_shadow_cubes.inl")
consumers("localCasterZ(o.clip,", "local_light_effects.hlsl")
consumers("localCasterZ(clipPosition,LocalSphere.w)", "local_light_effects.hlsl")

# The hidden GPU test loads loose SM3 files. Ensure it tests the same bytes
# the D3D9 proxy actually embeds, including on CI runners without a GPU.
local = json.loads((fp.SHADERS / "local-light-shader-build.json").read_bytes())
assert source_hashes(fp.SHADERS / "local_light_effects.hlsl") == local["sources"]
assert hashlib.sha256((fp.SHADERS / "local_light_effects.hlsl").read_bytes()).hexdigest() == local["source_sha256"]
embedded = (fp.GENERATED / "local_light_compiled_shaders.h").read_text(encoding="utf-8")
for entry in ("LocalShadowVS", "LocalShadowPS", "LocalLighting", "LocalShadowResolve",
              "LocalLightingPcss", "LocalLightingGlint", "LocalLightingGlintPcss"):
    binary = (fp.COMPILED / (entry + ".bin")).read_bytes()
    assert hashlib.sha256(binary).hexdigest() == local["shaders"][entry]["sha256"], entry
    words = embedded.split(f"k{entry}Shader[] = {{", 1)[1].split("};", 1)[0]
    assert b"".join(int(w, 16).to_bytes(4, "little") for w in re.findall(r"0x[0-9a-fA-F]+", words)) == binary, entry

consumers("centeredCube(", "d3d11_shadows.h", "VulkanPointLights.cpp")
consumers("FaceClip clip(", "d3d11_shadows.h", "VulkanPointLights.cpp", "catalogue_point_shadow.inl")
consumers("pointBlocks.build(", "VulkanStaticSun.cpp")
consumers("pass.triangleRuns", "VulkanPointLights.cpp", "Effects.cpp")
consumers("staticCasterFaces(clip,", "point_light_shadow.h", "catalogue_point_shadow.inl")
consumers("coverage.projection()", "static_sun_far.inl", "terrain_shadow_casters.inl")
consumers("packRasterCasters(", "static_sun_far.inl", "terrain_shadow_casters.inl", "catalogue_point_shadow.inl")
consumers("NorthlightTextureIdentity::identify(", "d3d11_sky_emission.h", "weather_textures.inl")
consumers("NorthlightProbeTexels::planes(", "VulkanProbes.cpp")
consumers("NorthlightProbeTexels::same(", "VulkanProbes.cpp", "world_probe_atlas.h")
consumers("orderedInstances(", "model_normal_instancing.inl", "material_palette_replay.inl")
consumers("program->capacity(", "game_indexed_pair.h", "model_normal_instancing.inl")

native = "VulkanEffects.cpp"
addon = "d3d11_addon.cpp"
layer = "vk_layer_northlight.cpp"
consumers("NorthlightActorDraw::surface(", "renderer.cpp", "d3d11_actor.h",
          "actor_shadow_device.inl", "CGxDeviceVulkanDraw.cpp")
consumers("NorthlightActorDraw::surface(", "auto_bump_renderer.h", "auto_parallax_renderer.h")
consumers("NorthlightActorDraw::opaqueColor(", "device_draw_preparation.inl", "d3d11_materials.h")
consumers("NorthlightForeground::fadedModel(", "renderer.cpp", "vklayer_logic.h")
consumers("CameraDepth depth", "early_crowd_probe.h", "d3d11_materials.h", "camera_pipeline_vulkan.h")
consumers("NorthlightActorDraw::cameraModule(", layer, "Shaders.cpp")
consumers("NorthlightActorDraw::cameraStages(", "material_relief.inl", "Build.cpp")
consumers("NorthlightBenchmark::trace().present(", addon, layer, "Queue.cpp")
consumers("NorthlightBenchmark::trace().world(", addon, layer, native)
consumers("NorthlightFrameIntervals::Window", "renderer.cpp", "benchmark_present_windows.h")
consumers("NorthlightEffectRegisters::contactStrength", "world_renderer.h", addon, "shared_quality.h", native)
consumers("NorthlightEffectRegisters::contactRows", "device_frame_effects.inl", addon, native)
consumers("NorthlightDirectionalShadow::Tuning", "world_frame_constants.inl", addon,
          "static_sun.inl", "static_sun_receiver.inl", "world_lighting.inl", native)
consumers("NorthlightAtmosphere::air(", "world_atmosphere_frame.inl", addon, "spell_fog_curve.inl", "fog_clouds.inl", native)
consumers("NorthlightAtmosphere::FirstSample", "fog_volume.h", "d3d11_froxel.h")
consumers("cloudZone(", "world_atmosphere_frame.inl", "d3d11_environment.h", "fog_clouds.inl")
consumers("NorthlightMoonClouds::layer(", "world_moon_clouds.inl", addon, "sky_clouds.inl")
consumers("NorthlightCelestialGlow::emissionRow", "celestial_disc_renderer.h", "d3d11_glare.h", "celestial_veil.inl", native)
consumers("NorthlightCelestialGlow::solarCoverage", "celestial_disc_renderer.h", "celestial_veil.inl", native)
consumers("NorthlightCelestialHalo::solarPattern()", "celestial_glow.h", "d3d11_glare.h")
consumers("SolarSamples=16", "celestial_halo_visibility.h", "celestial_glare_profile.hlsli")
consumers("solarTapVisibility(", "celestial_disc_effects.hlsl", "d3d11_glare.hlsl")
consumers("solarVisibility(visible)", "celestial_disc_effects.hlsl", "d3d11_glare.hlsl")
consumers("NorthlightMaterialRelief::Parameters", "auto_bump_renderer.h", addon, native)
consumers("nlWallLimit(", "displacement_geometry.h")
for stage, symbol in (("Control", "nlWallLevel("), ("Eval", "nlWallEdge("), ("Eval", "nlWallFade(")):
    consumers(symbol, "d3d11_displacement.hlsl", "stock_wall.tesc" if stage == "Control" else "stock_wall.tese")
    shader = fp.SCRIPTS / "integrations/wowdecomp/shaders" / f"MaterialDisplacement{stage}.glsl"
    assert symbol in shader.read_text(encoding="utf-8"), f"{shader.name} must use {symbol}"
consumers("NorthlightMaterialRelief::displacement", "auto_displacement_renderer.h", addon, native)
consumers("TideglassUnderwater::lighting", "d3d11_water.h", "tideglass_underwater.inl", native)
consumers("TideglassUnderwater::skyWeight", "d3d11_water_under.h", native)
consumers("TideglassUnderwater::overcast", "tideglass_surface.inl")
consumers("TideglassUnderwater::weathered", "tideglass_surface.inl")
consumers("=tideglassWeatheredWater(", "tideglass_surface.inl", "tideglass_underwater.inl")
for file, symbol in (("renderer_sky.cpp", "skyWeight"), ("renderer_sky.cpp", "overcast"), ("renderer_sky.cpp", "weathered"),
                     ("renderer_underwater.cpp", "lighting")):
    assert "TideglassUnderwater::" + symbol in (fp.REPO / "tideglass/src/render" / file).read_text(encoding="utf-8")

manifest = json.loads((fp.SHADERS / "celestial-disc-shader-build.json").read_bytes())
assert source_hashes(fp.SHADERS / "celestial_disc_effects.hlsl") == manifest["sources"]
assert "celestial_glare_profile.hlsli" in manifest["sources"]
consumers("celestial_glare_profile.hlsli", "d3d11_glare.hlsl")
consumers("world_effects_transfer.hlsl", "d3d11_glare.hlsl", "d3d11_planets.hlsl",
          "d3d11_angular_sky.hlsl", "d3d11_spell_fog.hlsl", "d3d11_actor.hlsl", "d3d11_water_mirror.hlsl")
# GLSL shaders either include the shared transfer directly or are appended
# to a translated program by build_vulkan_effects.py.
native_dir = fp.SCRIPTS / "integrations/wowdecomp"

# Profile-specific code may adapt bindings and sector storage, never the AO trace.
vbao = vbao_source_text(fp.SHADERS, "")
assert vbao.count("float VBAOQuality(") == 1
assert "NORTHLIGHT_VBAO_SM3" not in vbao.split("float VBAOQuality(", 1)[1]
for adapter in (native_dir / "build_vulkan_effects.py", fp.SCRIPTS / "build_vulkan_layer.py"):
    assert "vbao_source_text(" in adapter.read_text(encoding="utf-8"), adapter
assert "shaders/ao_vbao.hlsl" in (fp.SRC / "d3d11/CMakeLists.txt").read_text(encoding="utf-8")
manifest = json.loads((fp.SHADERS / "shader-build.json").read_text(encoding="utf-8"))
digest = vbao_source_hash(fp.SHADERS)
assert len(VBAO_ENTRIES) == 6
for entry in VBAO_ENTRIES:
    assert f"float4 {entry}(" in vbao
    assert manifest["shaders"][entry]["source_sha256"] == digest, entry

# All renderer paths must call the same reference functions. The two
# Vulkan paths both compile the GLSL units from the native integration.
reference = "world_effects_reference.hlsl"
consumers(reference, "world_effects.hlsl")
consumers("world_effects.hlsl", "d3d11_world.hlsl", "fog_volume.hlsl")
consumers("boundedAlbedo(", reference, "world_effects_composite.hlsl", "d3d11_world.hlsl")
for unit in ("OpaqueSurface.glsl", "PointLighting.frag"):
    source = (native_dir / "shaders" / unit).read_text(encoding="utf-8")
    assert reference in source and "boundedAlbedo(" in source, unit
    assert "vulkan_receiver_fog.glsl" in source and "receiverTransmission(" in source, unit
    assert "transportedSurface(" in source, unit
# Point shadows and native receiver metadata occupy the first 143 rows.
# The HDR point pass appends three fog profile rows before the model banks.
point = (native_dir / "shaders/PointLighting.frag").read_text(encoding="utf-8")
consumers("static_assert(WorldRegisterRows == 143)", native)
consumers("SetReceiverFog(fog, constants[0][3], material)", native)
consumers("CopyModelReceiverFog(fog + 3)", native)
assert "receiver >> 4u, 143u, 146u, fog" in point and "specular *= transmission" in point
for helper in ("worldTent(", "nextWorldTap("):
    consumers(helper, reference, "world_effects_composite.hlsl", "d3d11_world.hlsl")
for unit in ("OpaqueProbeLighting.glsl", "StaticSunComposite.frag", "LocalFogComposite.frag", "AtmosphereComposite.frag"):
    source = (native_dir / "shaders" / unit).read_text(encoding="utf-8")
    setup = source.index("worldTent(")
    tap = source.index("nextWorldTap(", setup)
    assert setup < source.index("for (int ", setup) < tap, unit
    # Rejected samples must still advance both the cell and its weight.
    assert "continue;" not in source[setup:tap], unit
consumers("foreverCoverage(", "world_effects_fog_atmosphere.hlsl", "fog_volume.hlsl")
for helper in ("bakedLightingReference(", "ambientLightingShare("):
    consumers(helper, "world_effects_composite.hlsl")
# D3D11's prelit inputs are explicit room banks. Their fill must not depend
# on the outdoor sun. Test the common receiver policy and detail resolver.
consumers("removableFill(", "d3d11_probes.h", "world_composite.inl", "renderer.cpp")
consumers("DetailProbeLayer", "d3d11_probes.h", "probe_gi.inl", "world_build_pipeline.inl")
consumers("worldGIValue(", "world_effects_local_lighting.hlsl", "d3d11_world.hlsl")
for unit, helpers in (("AtmosphereVolume.frag", ("foreverCoverage(",)),
                      ("OpaqueSurface.glsl", ("bakedLightingReference(", "ambientLightingShare("))):
    source = (native_dir / "shaders" / unit).read_text(encoding="utf-8")
    assert reference in source and all(helper in source for helper in helpers), unit
for directory in (native_dir / "shaders", fp.SRC / "vklayer"):
    for path in directory.iterdir():
        if path.suffix not in (".frag", ".glsl", ".hlsli"):
            continue
        source = path.read_text(encoding="utf-8")
        assert ".04045" not in source and ".0031308" not in source, f"Use the shared sRGB transfer in {path.name}"
for name in ("AtmosphereComposite.frag", "RegionalFogComposite.frag", "PointLighting.frag",
             "LocalFogComposite.frag", "RegionalAppearance.frag", "MaterialRelief.glsl"):
    source = (native_dir / "shaders" / name).read_text(encoding="utf-8")
    assert "world_effects_transfer.hlsl" in source and "hdrDecode(" in source and "hdrEncode(" in source, name
assert "world_effects_transfer.hlsl" in (native_dir / "build_vulkan_effects.py").read_text(encoding="utf-8")
print("PASS shared effect hosts, colour transfer and glare shader dependencies")
