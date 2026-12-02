"""Translate VS 3.0 overrides of shipped vertex programs for the November 30 stock x64 Vulkan client."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from contextlib import ExitStack

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import client_archives
import mpq
import northlight_paths as fp

INTEGRATION = ROOT / "scripts/integrations/wowdecomp"
# This distribution supplies the set-3 high-register offset and the 16-row pixel register prefix.
STOCK_MANIFEST = "b229327ca3cca87f59f566f1dfccf938c89b5fa8c463f63bacaa49e4d8470a67"
STOCK_MODULES = "a66475bf512acd1412d17c98f091009bf6012ba06b32bcdac68ebf6ef7fbd79e"
EMITTER_SOURCES = "8734bb38063acb782ecfc4a7abc41839f3788fb75b047d48acaf527336aacc73"
# Byte identities of the inspected MoreLight VS3 containers. Other authored programs can
# legitimately use the same registers and must retain them.
MORE_LIGHT_CONTAINERS = frozenset("""
d58b8da1a2a6468d156b034ea702b151c16065a497b9522fd66d5f535693af3a
fed1b9cd276f5abd9ebc7e82df4edba74bc931000d4747b6b620ca18e664ea45
d5d4f7865f62b1c5a412dc4fdf05a38e7e73122d11cfea1afc5705d258f9ec1d
90f8983159aea8158813983ed2d49f9c48999cfd6840526ecc687fa62dba9384
209c42bd08059a28f74ad4b0d8b4e1ed52abd98a754ca2510f132c8f340f1f38
b641457e24d894a3b5eadd79067709efe243c9355880403bc8452e058a01974e
f85bf94b7a3a6f264afe37657086d93669cfff37abb72e365ddf8dc270b92abb
f8e6af0ff4830db0ee82edd474def36a5a650264e1f37047cbd8566f01d2a2b5
384887602950bcdd6921614793582aae2d93ca25bebeb5e3384df64395042f65
bb051a6d54849af5494d11e983deb16a9a333cd51191aaa7d3386e239233758c
dcda389b3f702df5ab3ac0840a5b40ff2f0b4ab7263f8c760d3e8c1a2bc41cde
5992e566dc1a31bcf5bbea34d3066d43dc73e6fcb9818285f2d3f4c01f275fb2
2abe32389c43e96d56895f2dc01498a1b917ea0e5aeb1094374fb9feeeb24a14
089bebd7e78265a2e6d2cac516b64ff1401d01d60282b96512dc8eafa44b203b
91db0486b7e5f5c0ac2fe198de5afad7b8c79e73ce2365f2601eda652b9c3bc9
a2c9a763422e34fb27fba38ad15cbe34e4c177518b615c864ce9d5db2a19b808
7825dfdf28e001d1a054b486f29094658f55d1dcb63d8667e2aba399f55dfd3f
""".split())


def fingerprint(directory, names, source=False):
    digest = hashlib.sha256()
    for name in sorted(names):
        data = (directory / name).read_bytes()
        if source:
            data = data.replace(b"\r\n", b"\n")
        digest.update(name.encode() + b"\0" + hashlib.sha256(data).digest())
    return digest.hexdigest()


def collect(client, locale, manifest, archive, dx9ir):
    known = set(re.findall(r"^record ([0-9a-f]{32}) ", manifest, re.M))
    families = set()
    for block in re.split(r"\n\s*\n", manifest):
        if re.search(r"^record \w+ vertex ", block, re.M):
            families.update(re.findall(r"^name ([^:\n]+)(?=:\d+$|$)", block, re.M))
    records = {}
    recognized = set()
    with ExitStack() as stack:
        archives = [stack.enter_context(mpq.Archive(path)) for path in client_archives.chain(client, locale=locale)]
        for family in sorted(families):
            name = rf"Shaders\Vertex\vs_3_0\{family}.bls"
            source = next((a for a in reversed(archives) if a.has(name)), None)
            if not source:
                continue
            data = source.read(name)
            more_light_container = hashlib.sha256(data).hexdigest() in MORE_LIGHT_CONTAINERS
            magic, version, count, permutations, consumed = archive.split(data)
            if (magic, version) != (0x47585348, 0x10003) or count != len(permutations) or consumed != len(data):
                raise ValueError(f"Invalid vertex shader container {name}")
            for entry in permutations:
                code = entry["code"]
                digest = hashlib.md5(code).hexdigest()
                if digest in known:
                    continue
                if more_light_container:
                    recognized.add(digest)
                if digest not in records:
                    record = archive.Record()
                    record.md5, record.code, record.sh = digest, code, dx9ir.decode(code)
                    record.name, record.perm, record.kind = family, entry["i"], "vertex"
                    record.names = []
                    if record.sh.profile != "vs_3_0":
                        raise ValueError(f"Unsupported vertex profile in {name}")
                    records[digest] = record
                records[digest].names.append(f"{family}:{entry['i']}")
                if entry["i"] == 0:
                    records[digest].names.append(family)
    return list(records.values()), recognized


def more_light(records, work):
    classifier = work / ("classify.exe" if os.name == "nt" else "classify")
    subprocess.run([str(fp.zig()), "c++", "-std=c++17", "-O2", str(INTEGRATION / "classify_more_light.cpp"),
                    "-o", str(classifier)], env=fp.zig_env(), check=True)
    with (work / "classify.bin").open("wb") as request:
        for record in records:
            request.write(struct.pack("<II", record.name.lower() == "terrain", len(record.code) // 4))
            request.write(record.code)
    lines = subprocess.check_output([str(classifier)], cwd=work, text=True).splitlines()
    if len(lines) != len(records) or set(lines) - {"MoreLight", "native"}:
        raise ValueError("Incomplete MoreLight shader classification")
    return [line == "MoreLight" for line in lines]


def disable_extra_lights(record):
    """Retain the accumulator and its original saturation when no extension light is supplied."""
    terrain = record.name.lower() == "terrain"
    registers = range(238, 251, 3) if terrain else range(236, 240)
    instructions = record.sh.insts
    for register in registers:
        reads = [i for i, ins in enumerate(instructions) if any(
            src.rtype == 2 and src.index == register and not src.rel for src in ins.srcs)]
        if not reads:
            raise ValueError(f"Missing MoreLight input c{register} in {record.md5}")
        index = reads[-1]
        if terrain:
            if [ins.op for ins in instructions[index + 1:index + 4]] != [11, 6, 4]:
                raise ValueError(f"Unknown terrain attenuation in {record.md5}")
            index += 3
        add = instructions[index]
        if (add.op != 4 or len(add.srcs) != 3 or add.dst.mask != 7
                or (add.srcs[2].rtype, add.srcs[2].index) != (add.dst.rtype, add.dst.index)):
            raise ValueError(f"Unknown MoreLight accumulation in {record.md5}")
        # MOV keeps the destination write mask and saturation. The attenuation can be
        # undefined for coincident positions and must never be multiplied by a zero colour.
        add.op, add.name, add.srcs = 1, "mov", [add.srcs[2]]


def stock_vertex(source, registers, inactive_bank):
    header, body = source.split("} regs;", 1)
    # Only direct reads of the positively identified extension inputs are inactive. Indexed
    # bone reads and the program's own DEF immediates keep their original DX9 semantics.
    reads = re.compile(r"regs\.v\[([0-9]+|index)\]")
    high = any(row.isdecimal() and int(row) >= 224 and int(row) not in inactive_bank for row in reads.findall(body))

    def load(match):
        row = match[1]
        if row.isdecimal() and int(row) in inactive_bank:
            return "vec4(0.0)"
        return f"ReadVertexReg({row})"

    body = reads.sub(load, body)
    main = "void main()\n{"
    if main not in body or "regs.v[" in body:
        raise ValueError("Unsupported upstream vertex register expression")
    body = body.replace(main, main + "\n    vDrawIndex = uint(gl_InstanceIndex);", 1)
    define = "#define STOCK_HIGH_REGISTERS\n" if high else ""
    return header + "} regs;\n" + define + registers + "\n" + body, high


def build(client, engine, glslang, output, base=None, locale=None):
    base = (base or client / "VulkanShaders").resolve()
    output = output.resolve()
    if output.exists() or output.is_relative_to(base):
        raise ValueError("Choose a new output directory outside the source shader pack")
    raw = (base / "manifest.txt").read_bytes()
    if hashlib.sha256(raw).hexdigest() != STOCK_MANIFEST:
        raise ValueError("Expected the original November 30 stock Vulkan shader manifest")
    manifest = raw.decode("utf-8").replace("\r\n", "\n")
    modules = re.findall(r"^record \w+ \w+ \w+ (\S+\.spv) ", manifest, re.M)
    if fingerprint(base, modules) != STOCK_MODULES:
        raise ValueError("Stock SPIR-V modules differ from the November 30 shader distribution")
    translator = engine / "Tools/VulkanShaders"
    if not (translator / "bls/emitter.py").is_file():
        raise ValueError("Pass --engine with the dc9d0a5 wowdecomp source directory")
    sources = ("__init__.py", "archive.py", "dx9ir.py", "emitter.py", "mpq_extract.py")
    if fingerprint(translator / "bls", sources, source=True) != EMITTER_SOURCES:
        raise ValueError("Expected the wowdecomp dc9d0a5 vertex translator")
    sys.path.insert(0, str(translator))
    from bls import archive, dx9ir, emitter

    records, recognized = collect(client, locale, manifest, archive, dx9ir)
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        work = Path(temp)
        staged = work / "shaders"
        shutil.copytree(base, staged)
        candidates = [record for record in records if record.md5 in recognized]
        flags = more_light(candidates, work) if candidates else []
        inactive = {record.md5 for record, flag in zip(candidates, flags) if flag}
        registers = (INTEGRATION / "shaders/StockVertexRegisters.glsl").read_text(encoding="utf-8")
        limits = emitter.PCONST, emitter.VCONST_LARGE, emitter.VCONST_XL
        try:
            emitter.PCONST, emitter.VCONST_LARGE, emitter.VCONST_XL = 16, 256, 256
            with (staged / "manifest.txt").open("ab") as file:
                for record in records:
                    if record.md5 in inactive:
                        disable_extra_lights(record)
                    program = emitter.Emitter(record)
                    bank = range(236, 251 if record.name.lower() == "terrain" else 247) if record.md5 in inactive else ()
                    source, high = stock_vertex(program.run(), registers, bank)
                    program.flags.add("shadow_regs")
                    if "relative_const" in program.helpers:
                        program.flags.add("bone_palette")
                    if high:
                        program.flags.add("shadow_high")
                    src = work / "program.vert"
                    src.write_text(source, encoding="utf-8")
                    target = f"vertex/{record.md5}.spv"
                    compiled = subprocess.run([str(glslang), "-V", "--target-env", "vulkan1.2", "--spirv-val", "-o",
                                               str(staged / target), str(src)], stdout=subprocess.PIPE,
                                              stderr=subprocess.STDOUT, text=True)
                    if compiled.returncode:
                        raise ValueError(f"Cannot compile {record.name}:{record.perm} ({record.md5}):\n{compiled.stdout}")
                    block = emitter.manifest_block(program, record, target)
                    file.write(("\n\n" + block + "\n").encode("utf-8"))
        finally:
            emitter.PCONST, emitter.VCONST_LARGE, emitter.VCONST_XL = limits
        staged.rename(output)
    print(f"Prepared {output} with {len(records)} added vertex programs, including {len(inactive)} MoreLight programs")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--client", type=Path, required=True)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--base", type=Path, help="Original stock VulkanShaders directory")
    parser.add_argument("--glslang", type=Path, required=True)
    parser.add_argument("--output", type=Path, default=fp.out() / "stock-vulkan-shaders")
    parser.add_argument("--locale")
    args = parser.parse_args()
    build(args.client, args.engine, args.glslang.resolve(), args.output, args.base, args.locale)
