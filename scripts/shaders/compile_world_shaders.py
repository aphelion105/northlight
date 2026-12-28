#!/usr/bin/env python3
"""Compile standalone HLSL with the pinned Microsoft compiler (shader_compiler.py).

Does not load WoW, a game DLL, or a graphics device. The generated header and
manifest are published only after every entry passes the Shader Model 3 gate.
--entries=WorldNormals,RemovalSmooth retains other verified binaries and their source hashes.
"""
from pathlib import Path
import hashlib
import json
import sys
sys.path[:0] = [str(Path(__file__).resolve().parents[2]), str(Path(__file__).resolve().parent)]  # repo root, scripts/shaders/
import northlight_paths as fp  # noqa: E402
from shader_compiler import Compiler, DLL_SHA256, COMPATIBLE_DLL_SHA256, bytecode, rows, validate_assembly
from shader_sources import WORLD_PART, source_hashes, world_source_bytes

ENTRIES = (("WorldAOCompositeHdr", "ps_3_0"), ("FogCloudsAmbient", "ps_3_0"), ("ForeverFogNoNoise", "ps_3_0"), ("ForeverFogActorNoNoise", "ps_3_0"), ("ForeverFogActorTiled", "ps_3_0"), ("ForeverFogActorTiledNoNoise", "ps_3_0"), ("WorldDistance", "ps_3_0"), ("ForeverFog", "ps_3_0"), ("ForeverFogActor", "ps_3_0"), ("DirectionalShadow", "ps_3_0"), ("DirectionalHardShadow", "ps_3_0"), ("WorldContactVisibility", "ps_3_0"), ("WorldLightingSoft", "ps_3_0"), ("ActorShadowUniform", "ps_3_0"), ("WorldNormals", "ps_3_0"), ("WorldNormalsNoDistance", "ps_3_0"), ("WorldNormalsView", "ps_3_0"), ("WorldLighting", "ps_3_0"), ("WorldLightingUnshadowed", "ps_3_0"), ("WorldLightingUnshadowedGI", "ps_3_0"), ("ActorShadow", "ps_3_0"), ("ActorTiles", "ps_3_0"), ("WorldGI", "ps_3_0"), ("WorldFog", "ps_3_0"), ("WorldFogAmbient", "ps_3_0"), ("WorldFogActor", "ps_3_0"), ("FogBlur", "ps_3_0"), ("FogClouds", "ps_3_0"), ("FogCloudsActor", "ps_3_0"), ("FogTemporal", "ps_3_0"), ("LocalDirect", "ps_3_0"), ("LocalDirect1", "ps_3_0"), ("LocalDirect16", "ps_3_0"), ("LocalDirectGlint", "ps_3_0"), ("LocalDirect1Glint", "ps_3_0"), ("LocalDirect16Glint", "ps_3_0"), ("LocalFlash", "ps_3_0"), ("FlashShadow", "ps_3_0"), ("RemovalSmooth", "ps_3_0"), ("TemporalLight", "ps_3_0"), ("TemporalLightMerged", "ps_3_0"), ("TemporalLightMergedZeroWeight", "ps_3_0"), ("LocalFog", "ps_3_0"), ("LocalFogCombine", "ps_3_0"), ("SourceVisibilityPS", "ps_3_0"),
           ("WorldRidgeComposite", "ps_3_0"), ("WorldRidgeCompositeHdr", "ps_3_0"), ("WorldRidgeMaterialCompositeHdr", "ps_3_0"), ("WorldDryRidgeMaterialCompositeHdr", "ps_3_0"),
           ("WorldCompositeDistance", "ps_3_0"), ("WorldRidgeCompositeDistance", "ps_3_0"),
           ("TemporalLightMergedNative", "ps_3_0"), ("WorldGIDetail", "ps_3_0"),
           ("WorldComposite", "ps_3_0"), ("WorldProbeLamps", "ps_3_0"), ("WorldUnlitComposite", "ps_3_0"), ("MaterialComposite", "ps_3_0"),
           ("WorldCompositeHdr", "ps_3_0"), ("WorldBaseCompositeHdr", "ps_3_0"), ("WorldUnlitCompositeHdr", "ps_3_0"), ("MaterialCompositeHdr", "ps_3_0"),
           ("MaterialSolarComposite", "ps_3_0"), ("MaterialSolarCompositeHdr", "ps_3_0"),
           ("WorldWaterComposite", "ps_3_0"),
           ("WorldWaterCompositeHdr", "ps_3_0"),
           ("WorldWaterPrelitComposite", "ps_3_0"),
           ("WorldWaterPrelitCompositeHdr", "ps_3_0"),
           ("WorldWaterMaterialCompositeHdr", "ps_3_0"),
           ("WorldMaterialCompositeHdr", "ps_3_0"), ("WorldDryMaterialCompositeHdr", "ps_3_0"), ("WorldPrelitComposite", "ps_3_0"), ("WorldPrelitCompositeDistance", "ps_3_0"), ("WorldPrelitCompositeHdr", "ps_3_0"),
           ("MaterialAudit", "ps_3_0"), ("ShadowVS", "vs_3_0"), ("ShadowCacheVS", "vs_3_0"),
           ("ShadowPS", "ps_3_0"), ("ShadowReplayPS", "ps_3_0"), ("ShadowUnion", "ps_3_0"),
           ("ActorTilesWide", "ps_3_0"), ("WorldFogActorTiled", "ps_3_0"), ("FogCloudsActorTiled", "ps_3_0"), ("MoonFloorFog", "ps_3_0"), ("MoonFloorFogActor", "ps_3_0"), ("MoonFloorFogActorTiled", "ps_3_0"),
           ("UnifiedDirectionalShadow", "ps_3_0"), ("WorldLightingShared", "ps_3_0"), ("WorldMoonCloudSky", "ps_3_0"), ("WorldLightingMoonCloud", "ps_3_0"))


NORMAL_ENTRIES = {"WorldNormals", "WorldNormalsNoDistance", "WorldNormalsView"}

def normal_sources():
    return source_hashes(fp.SHADERS/"world_normals.hlsl")


def main():
    selected=next((a.split("=",1)[1].split(",") for a in sys.argv[1:] if a.startswith("--entries=")),None)
    if selected and not set(selected)<=set(e for e,_ in ENTRIES):raise SystemExit("Unknown entry")
    previous=json.loads((fp.SHADERS/"world-shader-build.json").read_text()) if selected else None
    compatible='--compatible-compiler' in sys.argv
    # Only the entries kept as they are must come from an accepted compiler; the top level is the fallback for entries without their own record.
    retained={s.get("compiler_sha256",previous["compiler_sha256"]) for e,s in previous["shaders"].items() if e not in selected} if previous else set()
    if not retained<=({DLL_SHA256,COMPATIBLE_DLL_SHA256} if compatible else {DLL_SHA256}):raise SystemExit("Retained shaders used another compiler: rebuild all entries")
    source=fp.SHADERS/"world_effects.hlsl"
    inputs=source_hashes(source)
    before=hashlib.sha256(world_source_bytes(source)).hexdigest()
    normal_inputs=normal_sources()
    if selected and normal_inputs["world_view.hlsl"]!=previous.get("normal_sources",{}).get("world_view.hlsl"):
        raise SystemExit("Shared world view changed: rebuild all world shaders")
    if selected and not NORMAL_ENTRIES<=set(selected) and normal_inputs!=previous.get("normal_sources"):
        raise SystemExit("World normal inputs changed: rebuild all normal entries")
    if selected and {entry for entry, _ in ENTRIES} - NORMAL_ENTRIES - set(selected):
        # The expanded digest covers edits to pass modules. Retained entries
        # cannot share a new manifest when an external include has changed.
        expanded_names = {source.name, *(name.decode('ascii') for name in WORLD_PART.findall(source.read_bytes()))}
        previous_inputs = previous.get("sources", {
            "world_view.hlsl": previous.get("normal_sources", {}).get("world_view.hlsl"),
            "auto_bump_normal.hlsl": previous["bump_include_sha256"],
        })
        shared = (inputs.keys() | previous_inputs.keys()) - expanded_names
        if any(inputs.get(name) != previous_inputs.get(name) for name in shared):
            raise SystemExit("Shared world shader include changed: rebuild all non-normal world entries")
    compiler=Compiler(allow_compatible_binary=compatible)
    header=["// Generated by compile_world_shaders.py; do not edit.","#pragma once","#include <windows.h>"]
    manifest={"normal_sources":normal_inputs,"sources":inputs,"bump_include_sha256":inputs["auto_bump_normal.hlsl"],"source_sha256":before,**compiler.provenance,"game_launched":False,"shaders":{}}
    for entry,target in ENTRIES:
        output=fp.COMPILED/f"{entry}.bin";asm=fp.COMPILED/f"{entry}.bin.asm"
        compile_entry=not selected or entry in selected
        if compile_entry:
            entry_source=fp.SHADERS/"world_normals.hlsl" if entry in NORMAL_ENTRIES else source
            if entry in {"WorldDryMaterialCompositeHdr","WorldDryRidgeMaterialCompositeHdr"}:
                # Other shader compilers stage private include copies in compiler.dir.
                # Resolve this wrapper's includes against the live shader tree.
                entry_source=compiler.dir/"world-dry"/"world_dry_material.hlsl"
                entry_source.parent.mkdir(exist_ok=True)
                entry_source.write_bytes(b"#define NORTHLIGHT_DRY_COMBINED_TENT 1\n"+source.read_bytes())
            data,words=compiler.compile(entry_source,entry,target,output)
        else:
            data,words=bytecode(output,target)
            if hashlib.sha256(data).hexdigest()!=previous["shaders"][entry]["sha256"]:
                raise ValueError(f"{entry}: retained bytecode differs from its previous manifest")
        extended=entry in {"ForeverFogActor","ForeverFogActorNoNoise","WorldFogActor","FogCloudsActor",
                           "TemporalLightMerged","TemporalLightMergedZeroWeight"}
        tiled=entry.startswith(("WorldWater","MoonFloorFog","ForeverFogActorTiled")) or entry in {"WorldFogActorTiled","FogCloudsActorTiled","WorldMaterialCompositeHdr","WorldRidgeMaterialCompositeHdr","WorldFogActor","FogCloudsActor"}
        tiled|=entry in {"TemporalLightMergedNative","WorldGIDetail","WorldDryMaterialCompositeHdr","WorldDryRidgeMaterialCompositeHdr"}
        extended|=entry in {"WorldLightingMoonCloud","WorldFog","FogClouds"}
        shared=entry in {"UnifiedDirectionalShadow","WorldWaterMaterialCompositeHdr"}
        stats=validate_assembly(asm,target,slot_limit=1024 if shared else 768 if tiled else 600 if extended else 512)
        if extended or tiled or shared:header.append(f"static constexpr unsigned k{entry}ShaderSlots = {stats['static_instruction_slots']};")
        header.append(f"static const DWORD k{entry}Shader[] = {{\n"+"\n".join(rows(words))+"\n};")
        manifest["shaders"][entry]={"target":target,"bytes":len(data),"sha256":hashlib.sha256(data).hexdigest(),**stats,
            "compiler_sha256":compiler.provenance["compiler_sha256"] if compile_entry else previous["shaders"][entry].get("compiler_sha256",previous["compiler_sha256"]),
            "source_sha256":(normal_inputs["world_normals.hlsl"] if entry in NORMAL_ENTRIES else before) if compile_entry else previous["shaders"][entry].get("source_sha256",previous["source_sha256"])}
        print(f"Validated {entry}: {stats['static_instruction_slots']} slots, {stats['temporary_registers']} temps",flush=True)
    if normal_sources()!=normal_inputs or source_hashes(source)!=inputs:raise RuntimeError("HLSL changed while compiling")
    (fp.GENERATED/"world_compiled_shaders.h").write_text("\n\n".join(header)+"\n",encoding="utf-8",newline="\n")
    (fp.SHADERS/"world-shader-build.json").write_text(json.dumps(manifest,indent=2)+"\n",encoding="utf-8",newline="\n")
    print("Published world_compiled_shaders.h and world-shader-build.json")

if __name__=="__main__":main()
