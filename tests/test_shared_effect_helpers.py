#!/usr/bin/env python3
# northlight-test:
"""Check that effect hosts consume the common calibration and shader inputs."""
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from scripts.shaders.shader_sources import source_hashes

linked = (fp.SCRIPTS / "integrations/wowdecomp/northlight-x64.patch").read_text(encoding="utf-8")
linked = linked.split("+++ b/WoW/Source/WorldClient/Northlight/VulkanEffects.cpp", 1)[1].split("diff --git", 1)[0]


def consumers(symbol, *files):
    for name in files:
        source = linked if name == "VulkanEffects.cpp" else fp.src(name).read_text(encoding="utf-8")
        assert symbol in source, f"{name} must use {symbol}"


native = "VulkanEffects.cpp"
addon = "d3d11_addon.cpp"
layer = "vk_layer_northlight.cpp"
consumers("NorthlightEffectRegisters::contactStrength", "world_renderer.h", addon, "shared_quality.h", native)
consumers("NorthlightEffectRegisters::contactRows", "device_frame_effects.inl", addon, native)
consumers("NorthlightDirectionalShadow::Tuning", "world_frame_constants.inl", addon,
          "static_sun.inl", "static_sun_receiver.inl", "world_lighting.inl", native)
consumers("NorthlightAtmosphere::air(", "world_atmosphere_frame.inl", addon, layer, "fog_clouds.inl", native)
consumers("NorthlightAtmosphere::FirstSample", "fog_volume.h", "d3d11_froxel.h")
consumers("cloudZone(", "world_atmosphere_frame.inl", "d3d11_environment.h", "fog_clouds.inl")
consumers("NorthlightMoonClouds::layer(", "world_moon_clouds.inl", addon, "sky_clouds.inl")
consumers("NorthlightCelestialGlow::emissionRow", "celestial_disc_renderer.h", "d3d11_glare.h", "celestial_veil.inl", native)
consumers("NorthlightMaterialRelief::Parameters", "auto_bump_renderer.h", addon, native)
consumers("NorthlightMaterialRelief::displacement", "auto_displacement_renderer.h", addon, native)
consumers("TideglassUnderwater::lighting", "d3d11_water.h", "tideglass_underwater.inl", native)
consumers("TideglassUnderwater::skyWeight", "d3d11_water_under.h", native)
for file, symbol in (("renderer_sky.cpp", "skyWeight"), ("renderer_underwater.cpp", "lighting")):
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
