"""Build the complete Northlight Vulkan shader set, including Retail reflection glow."""

import argparse
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
RELIEF_SOURCE = HERE / "shaders" / "MaterialRelief.glsl"
sys.path.insert(0, str(HERE.parents[2]))
import northlight_paths as fp


def validate_package(directory):
    """Check the manifest capabilities used by the native Vulkan menu."""
    manifest = (directory / "manifest.txt").read_text(encoding="utf-8")
    relief = {"relief", "terrain_relief", "grass_relief", "model_relief"}
    required = {*(("geometry", kind) for kind in relief),
                *((key, kind) for key in ("native_lights", "native_point_shadow")
                  for kind in ("model", "building", "terrain")),
                ("canopy",), ("spell_fog",), ("relief_normals",),
                ("model_normal", "vertex"), ("model_normal", "pixel"), ("terrain_shadow",)}
    supported = set()
    modules = set()
    hashes = set()
    for block in re.split(r"\n\s*\n", manifest):
        rows = defaultdict(list)
        for line in block.splitlines():
            if line.strip() and not line.startswith("#"):
                key, *parts = line.split()
                rows[key].append(parts)
        if not rows["record"]:
            continue
        if len(rows["record"]) != 1:
            raise ValueError("Expected one shader per manifest record")
        md5, kind, _, path, *_ = rows["record"][0]
        if md5 in hashes:
            raise ValueError(f"Duplicate Vulkan shader record {md5}")
        hashes.add(md5)
        modules.add(path)
        if rows["hdr_emission"]:
            if kind != "pixel" or rows["hdr_emission"] != [[]]:
                raise ValueError(f"Invalid HDR emission marker on {md5}")
            modules.add(f"pixel/{md5}-emission.spv")
            if rows["spell_fog"]:
                modules.add(f"pixel/{md5}-spell-emission.spv")
        for key in (*relief, "canopy", "spell_fog", "geometry"):
            for paths in rows[key]:
                modules.update(paths)
        if rows["geometry"]:
            supported.update(("geometry", key) for key in relief if rows[key])
        for key in ("relief_normals", "canopy", "spell_fog"):
            if rows[key]:
                supported.add((key,))
        if kind == "pixel" and ["terrain_shadow"] in rows["flag"]:
            supported.add(("terrain_shadow",))
        supported.update(("native_lights", name) for name, in rows["native_lights"])
        if rows["native_point_shadow"]:
            if kind != "vertex" or len(rows["native_lights"]) != 1 or rows["native_point_shadow"] != [[]]:
                raise ValueError(f"Invalid native point shadow record {md5}")
            supported.add(("native_point_shadow", rows["native_lights"][0][0]))
            modules.add(f"vertex/{md5}-point-shadow.spv")
            if ["base"] in rows["model_normal"]:
                modules.add(f"vertex/{md5}-point-shadow-model-normal.spv")
        for variant, in rows["model_normal"]:
            if variant == "base":
                supported.add(("model_normal", kind))
            suffix = {"base": "", "geometry": "-relief"}.get(variant, f"-{variant}")
            modules.add(f"{kind}/{md5}{suffix}-model-normal.spv")
            if variant == "geometry":
                modules.update(f"pixel/{md5}-model-normal-{stage}.spv" for stage in ("tesc", "tese"))
    missing = required - supported
    if missing:
        raise ValueError("Incomplete Vulkan shader set: " + ", ".join(" ".join(key) for key in sorted(missing)))
    for module in sorted(modules):
        file = directory / module
        if not file.is_file() or file.stat().st_size < 20:
            raise ValueError(f"Missing or truncated Vulkan module: {module}")
        with file.open("rb") as stream:
            if stream.read(4) != b"\x03\x02\x23\x07":
                raise ValueError(f"Invalid SPIR-V module: {module}")
    return modules


def compile_modules(glslang, plan, jobs):
    """Compile each output once. Only the standalone translator needs disassembly."""
    def compile_one(item):
        output, (source, stage) = item
        result = subprocess.run([str(glslang), "-V", "--target-env", "vulkan1.0", "--spirv-val",
                                 "-S", stage, "-o", output, source], capture_output=True, text=True)
        if result.returncode or not Path(output).is_file():
            raise RuntimeError(f"Vulkan shader compilation failed for {source}\n{result.stdout}{result.stderr}")

    if not plan:
        raise RuntimeError("The Vulkan translator produced no shader modules")
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        for _ in pool.map(compile_one, plan.items()):
            pass


def build(engine, client, shaders, output, glslang, jobs=None):
    if output.exists():
        raise FileExistsError(output)
    sys.path.insert(0, str(engine / "Tools" / "VulkanShaders"))
    from bls import archive, translate

    data = client / "Data"
    _, container = archive.grab(archive.archives(data), r"Shaders\Pixel\ps_3_0\Combiners_Opaque_Mod2xNA_Alpha.bls")
    if not container:
        raise ValueError("The client has no SM3 reflection combiner")
    magic, version, permutations, records, end = archive.split(container)
    if (magic, version, permutations, end) != (0x47585348, 0x10003, 16, len(container)):
        raise ValueError("Unexpected reflection combiner container")

    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="retail-glow-", dir=output.parent) as folder:
        work = Path(folder)
        original, patched, translated = (work / name for name in ("original", "patched", "translated"))
        original.mkdir()
        patched.mkdir()
        names = []
        for record in records:
            name = f"Combiners_Opaque_Mod2xNA_Glow{record['i']:02}"
            names.append(name)
            (original / f"{name}.bin").write_bytes(record["code"])

        patcher = work / ("patch.exe" if sys.platform == "win32" else "patch")
        subprocess.run([str(fp.zig()), "c++", "-std=c++17", "-O2", "-I", str(engine),
                        str(HERE / "patch_retail_glow.cpp"), str(engine / "Engine/Source/Retail/RetailShader.cpp"),
                        "-o", str(patcher)], check=True, env=fp.zig_env())
        subprocess.run([str(patcher), str(original), str(patched)], check=True)
        args = ["--data", str(data), "--out", str(translated), "--glslang", str(glslang),
                "--extra-pixel", str(patched), "--material-relief", str(RELIEF_SOURCE)]
        if shaders:
            validate_package(shaders)
            args += ["--names", ",".join(names)]
        plan = {}
        result = translate.main(args, compile_plan=plan)
        if result:
            raise RuntimeError(f"Retail glow translation failed ({result})")

        compile_modules(glslang, plan, jobs if jobs is not None else min(6, os.cpu_count() or 1))
        expected = {hashlib.md5((patched / f"{name}.bin").read_bytes()).hexdigest() for name in names}
        manifest = (translated / "manifest.txt").read_text(encoding="utf-8")
        pixel_hashes = set(re.findall(r"^record ([0-9a-f]{32}) pixel ps_3_0 ", manifest, re.M))
        if not expected <= pixel_hashes:
            raise ValueError("Missing reflected glow shader bytecode or SPIR-V")
        staged = work / "shaders"
        staged.mkdir()
        (staged / "pixel").mkdir()
        (staged / "vertex").mkdir()
        if shaders:
            base_manifest = (shaders / "manifest.txt").read_text(encoding="utf-8")
            for block in re.split(r"\n\s*\n", manifest):
                record = re.search(r"^record ([0-9a-f]{32}) ", block, re.M)
                if record and not re.search(rf"^record {record[1]} ", base_manifest, re.M):
                    base_manifest += "\n" + block + "\n"
            manifest = base_manifest
        for source in (shaders, translated):
            if source:
                for kind in ("pixel", "vertex"):
                    for file in (source / kind).glob("*.spv"):
                        shutil.copy2(file, staged / kind / file.name)
        shutil.copy2((shaders or translated) / "index.txt", staged / "index.txt")
        (staged / "manifest.txt").write_text(manifest, encoding="utf-8", newline="\n")
        modules = validate_package(staged)
        staged.rename(output)
        print(f"{output}\n{len(modules)} Vulkan modules, {len(expected)} Retail glow programs for {len(names)} permutations")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for flag in ("engine", "client", "out", "glslang"):
        parser.add_argument("--" + flag, type=Path, required=True)
    parser.add_argument("--shaders", type=Path, help="reuse an already validated full base shader set")
    parser.add_argument("--jobs", type=int, help="parallel shader compilers (default up to six)")
    a = parser.parse_args()
    if a.jobs is not None and a.jobs < 1:
        parser.error("--jobs must be positive")
    build(a.engine.resolve(), a.client.resolve(), a.shaders.resolve() if a.shaders else None,
          a.out.resolve(), a.glslang.resolve(), a.jobs)
