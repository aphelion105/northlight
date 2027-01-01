#!/usr/bin/env python3
"""A native Vulkan runtime package must carry the variants the settings panel requires."""

import ast
from fnmatch import fnmatchcase
import importlib.util
from pathlib import Path
import re
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

script = fp.SCRIPTS / "integrations/wowdecomp/build_vulkan_retail_glow.py"
spec = importlib.util.spec_from_file_location("vulkan_shader_package", script)
package = importlib.util.module_from_spec(spec)
spec.loader.exec_module(package)


def rejected(path, expected):
    try:
        package.validate_package(path)
    except ValueError as error:
        assert expected in str(error), str(error)
    else:
        raise AssertionError(f"Package should have been rejected for {expected}")


with tempfile.TemporaryDirectory(prefix="vulkan-package-", dir=fp.output_dir()) as folder:
    root = Path(folder)
    manifest = root / "manifest.txt"
    base = ["# spell_fog pixel/comment-only.spv", "record " + "0" * 32 + " vertex vs_3_0 vertex/base.spv"]
    manifest.write_text("\n".join(base), encoding="utf-8")
    rejected(root, "spell_fog")

    records = []
    modules = {"pixel/canopy.spv", "pixel/fog.spv", "pixel/relief.spv", "pixel/a.spv", "pixel/b.spv"}
    for i, kind in enumerate(("model", "building", "terrain")):
        md5 = f"{i:032x}"
        records.append(f"record {md5} vertex vs_3_0 vertex/{md5}.spv\nnative_lights {kind}\nmodel_normal base\nnative_point_shadow")
        modules.update(f"vertex/{md5}{suffix}.spv" for suffix in
                       ("", "-model-normal", "-point-shadow", "-point-shadow-model-normal"))
    for i, kind in enumerate(("relief", "terrain_relief", "grass_relief", "model_relief"), start=4):
        md5 = f"{i:032x}"
        records.append(f"record {md5} pixel ps_3_0 pixel/{md5}.spv\n{kind} pixel/relief.spv\n"
                       "geometry pixel/a.spv pixel/b.spv\nmodel_normal base")
        modules.update((f"pixel/{md5}.spv", f"pixel/{md5}-model-normal.spv"))
    records[-1] += "\nhdr_emission\nspell_fog pixel/fog.spv\ncanopy pixel/canopy.spv\nmodel_normal canopy\nmodel_normal geometry"
    modules.update((f"pixel/{md5}-canopy-model-normal.spv", f"pixel/{md5}-relief-model-normal.spv",
                    f"pixel/{md5}-model-normal-tesc.spv", f"pixel/{md5}-model-normal-tese.spv"))
    modules.update((f"pixel/{md5}-emission.spv", f"pixel/{md5}-spell-emission.spv"))
    records[-4] += "\nrelief_normals"
    records[-3] += "\nflag terrain_shadow"
    manifest.write_text("\n\n".join(records), encoding="utf-8")
    for folder in ("vertex", "pixel"):
        (root / folder).mkdir()
    for module in modules:
        (root / module).write_bytes(b"\x03\x02\x23\x07" + b"\0" * 16)
    assert package.validate_package(root) == modules
    for suffix in ("emission", "spell-emission"):
        variant = root / f"pixel/{md5}-{suffix}.spv"
        contents = variant.read_bytes()
        variant.unlink()
        rejected(root, f"Missing or truncated Vulkan module: pixel/{variant.name}")
        variant.write_bytes(contents)
    valid = manifest.read_text(encoding="utf-8")
    manifest.write_text(valid.replace("hdr_emission", "hdr_emission bad"), encoding="utf-8")
    rejected(root, "Invalid HDR emission marker")
    manifest.write_text(valid, encoding="utf-8")

    manifest.write_text("\n\n".join(records).replace("\nflag terrain_shadow", ""), encoding="utf-8")
    rejected(root, "terrain_shadow")
    manifest.write_text("\n\n".join(records), encoding="utf-8")

    shadow = root / "vertex" / f"{0:032x}-point-shadow-model-normal.spv"
    shadow.unlink()
    rejected(root, f"Missing or truncated Vulkan module: vertex/{shadow.name}")
    shadow.write_bytes(b"\x03\x02\x23\x07" + b"\0" * 16)

    variant = root / f"pixel/{md5}-model-normal-tese.spv"
    variant.unlink()
    rejected(root, "Missing or truncated Vulkan module")
    variant.write_bytes(b"\0" * 20)
    rejected(root, "Invalid SPIR-V module")

print("Vulkan shader package capability and missing-module checks passed")

integration = script.parent
engine_patch = (integration / "northlight-x64.patch").read_text(encoding="utf-8")
shadow_shader = (integration / "shaders/StaticSunComposite.frag").read_text(encoding="utf-8")
assert "replacementShadows && frameStaticSun.regionalMap.map" in engine_patch
assert "ShadowsEnabled(), replacesTerrain" in engine_patch
terrain_bias = re.search(r"constexpr float regionalTerrainBias = ([0-9.]+)f;", engine_patch)
assert terrain_bias and 0.0 < float(terrain_bias[1]) <= 1.0
assert "constants[83][3] = regionalTerrainBias *" in engine_patch
assert "constexpr float bias[] = {0.14f, 0.20f, regionalTerrainBias};" in engine_patch
assert 'captureCascade("sun-shadow-regional", frameStaticSun.regionalMap)' in engine_patch
assert "std::copy(moon.begin(), moon.end(), rows[106]);" in engine_patch
assert "std::copy(sun.begin(), sun.end(), rows[107]);" in engine_patch
assert "primaryMoon ? moonNdotL : sunNdotL" in shadow_shader

effects = (integration / "build_vulkan_effects.py").read_text(encoding="utf-8")

# A clean build can succeed even when a shader edit leaves NorthlightVulkanShaders.inc stale.
# Match both explicit filenames and pass names used to construct shader paths.
generator = ast.parse(effects)
literals = {node.value for node in ast.walk(generator) if isinstance(node, ast.Constant) and isinstance(node.value, str)}
cmake = engine_patch.split("file(GLOB NORTHLIGHT_TIDEGLASS_OPTIONAL", 1)[1].split("VERBATIM)", 1)[0]
patterns = re.findall(r'"(\$\{NORTHLIGHT_[A-Z_]+\}/[^"]+)"', cmake)
required = set()
for folder, prefix in (
    (integration / "shaders", "${NORTHLIGHT_SOURCE_DIR}/scripts/integrations/wowdecomp/shaders"),
    (fp.REPO / "tideglass/generated", "${NORTHLIGHT_TIDEGLASS_SHADER_DIR}/generated"),
):
    for path in folder.iterdir():
        if path.is_file() and (path.name in literals or path.stem in literals):
            required.add(f"{prefix}/{path.name}")
for node in generator.body:
    if isinstance(node, ast.Assign) and isinstance(node.targets[0], ast.Name):
        if node.targets[0].id in ("EFFECTS", "ACTOR_AO", "WORLD_NORMALS", "HDR"):
            required.update("${NORTHLIGHT_BYTECODE}/" + name + ".bin" for name in ast.literal_eval(node.value))
missing = sorted(path for path in required if not any(fnmatchcase(path, pattern) for pattern in patterns))
assert not missing, f"Native Vulkan shader dependencies missing from CMake: {missing}"

# Linked AO uses the method's one-based setting for the zero-based table.
# A missing row silently falls back to SSAO even when the setting is valid.
ambient = engine_patch.split("constexpr Module ambientMethods[][3] = {", 1)[1].split("};", 1)[0]
variants = re.findall(r"NORTHLIGHT_MODULE\((\w+)\)", ambient)
assert variants[12:15] == ["VBAOOnly", "VBAOOnlyMedium", "VBAOOnlyLow"], variants
assert "quality.aoMethod <= std::size(ambientMethods)" in engine_patch
assert "quality.aoMethod - 1" in engine_patch and "ambientMethods[method][tier]" in engine_patch
assert 'shaders/ao_vbao.hlsl' in engine_patch

# Resolve contact shadows against fresh full-size opaque depth. The liquid
# pass and the half-resolution visibility field must never bake them in.
assert "frameStaticSun.nearMap.map && NorthlightQuality::contactShadowWork(quality)" in engine_patch
assert engine_patch.index("NorthlightVulkan::DrawOpaqueEffects(") < engine_patch.index("CWorldScene::RenderLiquidPass();")
assert 'shaders/contact_shadows.hlsli' in engine_patch
assert 'shader_root / "contact_shadows.hlsli"' in effects
assert '#include "contact_shadows.hlsli"' in shadow_shader and 'nlContactTrace(' in shadow_shader
main = shadow_shader.split("void main() {", 1)[1]
visibility, opaque_pass = main.split("uint material = 0u;", 1)
assert "applyContact(" not in visibility and "contactVisibility(" not in visibility
assert opaque_pass.index("readShadowVisibility(") < opaque_pass.index("applyContact(shadow,")
assert "skinnedNormals = (sunlight ||" in engine_patch
assert "hasSkinnedNormal(receiver) && readMaterialNormal(uv, posed)" in opaque_pass
assert "useCache = useCache && !posedReceiver" in opaque_pass
assert "bias += scale * max(abs(slope.x), abs(slope.y))" in shadow_shader
assert opaque_pass.index("applyContact(second,") < opaque_pass.index("visibleDirect = fill +")
assert "regs.c[76].w > 0.5" in opaque_pass
assert "primaryMoon ? regs.c[106].xyz : regs.c[107].xyz" in opaque_pass
assert "primaryMoon ? regs.c[107].xyz : regs.c[106].xyz" in opaque_pass

# The water mask contains the surface depth. Preserve its sun and moon
# responses when the opaque receiver lies in a different shadow.
assert "capture.mask, capture.opaqueDepth" in engine_patch
water = engine_patch.split("bool ResolveWaterVisibility(", 1)[1].split("\n+}", 1)[0]
assert "Format::RGBA16F" in water and "pass.textures[0].texture = opaque" in water
assert "pass.textures[1].texture = mask" in water and "BindAlternateDirectional(" in water
assert "colour.rg = waterVisibility(surface," in visibility
assert "colour.ba = waterVisibility(bottom," in visibility
assert "bedDepth > surfaceDepth" in visibility and "bedDepth < 0.99999" in visibility
assert "submergedCasters = CShadowQuery::RenderNorthlightCasters(" in engine_patch
assert "submergedCasters : empty" in water
assert "ResolveWaterVisibility(device, nullptr, state.underwaterDepth" in engine_patch
assert "pass.textures[5].engine = casters.texture" in engine_patch
assert "WATER_SLOT_cSurfaceVisibility][2] = opaque" in engine_patch

# Native has its own effect device. Keep both PSO types and both GI cascades
# connected to the same cache and compact visibility representation.
assert 'kNativePipelineSignature' in effects
assert 'OpenEffectCache(kNativePipelineSignature)' in engine_patch
for kind in ('Graphics', 'Compute'):
    assert f'Create{kind}Pipelines(s.device, s.effectCache,' in engine_patch
assert 'slot->lastUpload.reuse(constants, rowCount)' in engine_patch
assert 'slot.lastUpload.reset()' in engine_patch
assert engine_patch.count('visibility->writeTile(') == 2
assert 'tile.texel(row * tileSide + col)' in engine_patch
assert 'tile.texels.data()' not in engine_patch
# The sky palette is a frame input even when atmospheric fog is disabled.
sky_update = engine_patch.split("void NorthlightVulkan::UpdateAtmosphere(", 1)[1].split("void NorthlightVulkan::ApplyCelestialPalette", 1)[0]
assert (sky_update.index("framePaletteValid = !submerged && day.m_showSky && worldPosition;")
        < sky_update.index("UpdateRegionalPalette(map, eye, framePaletteValid)")
        < sky_update.index("if (!framePaletteValid || (!atmosphericFog && !foreverSky))"))
body = engine_patch.split("bool NorthlightVulkan::BeginCelestialBody(", 1)[1].split("\n+}", 1)[0]
assert "quality.celestialEffects" in body and "FogEnabled" not in body and "worldFog" not in body
opaque = engine_patch.split("void NorthlightVulkan::DrawOpaqueEffects(", 1)[1].split("bool NorthlightVulkan::DrawWorldInspection", 1)[0]
passes = ("DrawAtmosphereVolume(*volumeDevice, map, true", "if (!importedDraw.drawn) depthReady |= DrawHorizonHaze",
          "DrawRegionalFog(*device, map", "DrawAtmosphereVolume(*volumeDevice, map, false", "DrawLocalFog(*lightingDevice")
indices = [opaque.index(call) for call in passes]
assert indices == sorted(indices)
haze = engine_patch.split("bool DrawHorizonHaze(", 1)[1].split("return copied;", 1)[0]
assert haze.index("if (!(haze.haze[3] > 0.0f))") < haze.index("CopyWorld(*device, depthReady)")
assert "if (amount <= 0.0) discard;" in (integration / "shaders/HorizonHaze.frag").read_text(encoding="utf-8")
# Packed mirror vertices and HDR lookup tables use four 16-bit normalized channels.
assert re.search(r'case VK_FORMAT_R16G16B16A16_UNORM:\s+return \{ 8,\s+false, "R16G16B16A16_UNORM" \}', engine_patch)
# A cascade matrix occupies rows 20–22. Late water sampling also needs the original air densities in row 32.
fog_row = int(re.search(r"constexpr unsigned FogMediumRow = (\d+);", engine_patch)[1])
assert "const auto medium = NorthlightImportedFog::medium(framePalette, night);" in engine_patch
assert fog_row == 111 and "NorthlightAtmosphere::air(night, medium.airDensity, medium.heightScale, constants[32], constants[FogMediumRow][0]," in engine_patch
assert "NorthlightImportedFog::ownsWorldGlow(" in engine_patch
assert "FFX::s_effect == CGWorldFrame::ffxEffectGlow" in engine_patch
assert "!static_cast<EffectGlow*>(FFX::s_effect)->m_mode && NorthlightVulkan::OwnsWorldGlow()" in engine_patch
assert "mediumFromRows(constants, constants[FogMediumRow][0], constants[59][3]);" in engine_patch and "rows[FogMediumRow][1] = 1.0f;" in engine_patch
assert f"regs.c[{fog_row}].x, generalForest" in (integration / "shaders/RegionalField.glsl").read_text(encoding="utf-8")
assert f"regs.c[{fog_row}].y < 0.5" in (integration / "shaders/FogReceiverDepth.glsl").read_text(encoding="utf-8")
for module, source in (
    ("TideglassMagmaContact", "ps_contact"),
    ("TideglassMagmaContactSpread", "ps_contact_spread"),
    ("TideglassMagmaStir", "ps_lava_stir"),
):
    assert f'tideglass_glsl("{source}", "{module}"' in effects
    assert f'NORTHLIGHT_MODULE({module})' in engine_patch
    assert f'/generated/{source}.h' in engine_patch
assert 'pass.target = magma.stir[next];' in engine_patch
assert 'history ? magma.stir[magma.history] : nullptr' in engine_patch
assert 'abs(prior.x - level.x) <= 0.6' in effects
assert 'SetFixedSpellDraw(previous)' in engine_patch
assert engine_patch.count('FixedSpellScope spell(g_theGxDevicePtr->DeviceApi() == GxApi_Vulkan)') == 5

print("Vulkan magma history and fixed spell draw scope checks passed")
