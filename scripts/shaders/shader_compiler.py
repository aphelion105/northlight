"""Offline HLSL toolchain: Microsoft d3dcompiler_47 10.0.26100.9457 (x64), IEEE strict.

compile_shaders.cpp runs under Wine on macOS (natively on Windows) next to a pinned copy of
Microsoft's redistributable DLL; WINEDLLOVERRIDES and the tool's own module check make Wine's
builtin d3dcompiler_47 impossible. The DLL is not in git: put it in
<tools>/d3dcompiler_47-10.0.26100.9457-x64/ (northlight.local.ini [paths] tools).
Never loads WoW, a game DLL or a graphics device.
"""
from pathlib import Path
import hashlib
import os
import re
import shutil
import struct
import subprocess
import sys
import time
import uuid
sys.path[:0] = [str(Path(__file__).resolve().parents[2]), str(Path(__file__).resolve().parents[1])]  # repo root, scripts/
import northlight_paths as fp  # noqa: E402

HERE = Path(__file__).resolve().parent   # compile_shaders.cpp
DLL_VERSION = "10.0.26100.9457"
DLL_SHA256 = "1da540a0ddbc54de4142570c8ec4a4566ef610fce72c181efb55a9332c480790"
COMPATIBLE_DLL_SHA256 = "4432bbd1a390874f3f0a503d45cc48d346abc3a8c0213c289f4b615bf0ee84f3"
# D3DCOMPILE_ENABLE_BACKWARDS_COMPATIBILITY | D3DCOMPILE_IEEE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3
COMPILER = f"Microsoft d3dcompiler_47 {DLL_VERSION} IEEE strict"
PROVENANCE = {"compiler": COMPILER, "compiler_sha256": DLL_SHA256}


def __getattr__(name):
    if name == 'DLL':
        return fp.tools() / f'd3dcompiler_47-{DLL_VERSION}-x64/d3dcompiler_47.dll'
    raise AttributeError(name)


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def read_text(path):
    try:
        return Path(path).read_text()
    except OSError:
        return None


def install(tmp, dest, already):
    """os.replace tmp over dest; on a Windows sharing violation accept another process's equivalent install."""
    for attempt in range(10):
        try:
            return os.replace(tmp, dest)
        except PermissionError:
            if already():
                return
            if attempt == 9:
                raise
            time.sleep(0.5)


class Compiler:
    """Builds compile_shaders.exe beside a verified copy of the DLL in out/shader-compiler/."""

    def __init__(self, allow_compatible_binary=False):
        from build_environment import wine_build_prefix, zig_env, ZIG
        dll = __getattr__('DLL')
        version, expected_hash = DLL_VERSION, DLL_SHA256
        if allow_compatible_binary and not dll.is_file():
            legacy = dll.parent.with_name('d3dcompiler_47-10.0.17134.12-x64') / dll.name
            if legacy.is_file():
                dll = legacy
                version, expected_hash = "10.0.17134.12", COMPATIBLE_DLL_SHA256
        if not dll.is_file():
            raise SystemExit(f"Microsoft d3dcompiler_47.dll {version} (x64) missing: expected {dll}")
        actual_hash = sha256(dll)
        if actual_hash != expected_hash:
            hint = ''
            if actual_hash == DLL_SHA256 and version != DLL_VERSION:
                hint = f": this is the pinned {DLL_VERSION} DLL; move it to {__getattr__('DLL')}"
            raise SystemExit(f"{dll}: SHA-256 {actual_hash} is not the pinned {expected_hash}{hint}")
        self.provenance = {"compiler": f"Microsoft d3dcompiler_47 {version} IEEE strict",
                           "compiler_sha256": actual_hash}
        self.dir = fp.out() / "shader-compiler"
        self.dir.mkdir(parents=True, exist_ok=True)
        self.exe = self.dir / "compile_shaders.exe"
        self.env = zig_env()
        build, revision = version.split(".")[2:]
        source = HERE / "compile_shaders.cpp"
        digest = hashlib.sha256(source.read_bytes() + f"\0{ZIG}\0{build}\0{revision}".encode()).hexdigest()
        stamp = self.exe.with_name(self.exe.name + ".stamp")
        stamped = lambda: self.exe.is_file() and read_text(stamp) == digest
        if not stamped():
            tmp = self.dir / f"compile_shaders.{uuid.uuid4().hex}.tmp.exe"
            try:
                subprocess.run([str(ZIG), "c++", "-target", "x86_64-windows-gnu", "-O2", "-s", "-static",
                                f"-DNL_SHADER_COMPILER_BUILD={build}", f"-DNL_SHADER_COMPILER_REVISION={revision}",
                                str(source), "-o", str(tmp)], env=self.env, check=True)
                install(tmp, self.exe, stamped)
                stamp_tmp = stamp.with_name(f"{stamp.name}.{uuid.uuid4().hex}.tmp")
                try:
                    stamp_tmp.write_text(digest)
                    install(stamp_tmp, stamp, lambda: read_text(stamp) == digest)
                finally:
                    stamp_tmp.unlink(missing_ok=True)
            finally:
                tmp.unlink(missing_ok=True)
        local = self.dir / "d3dcompiler_47.dll"
        good = lambda: local.is_file() and sha256(local) == actual_hash
        if not good():
            tmp = self.dir / f"d3dcompiler_47.{uuid.uuid4().hex}.tmp.dll"
            try:
                shutil.copyfile(dll, tmp)
                install(tmp, local, good)
            finally:
                tmp.unlink(missing_ok=True)
        if sha256(local) != actual_hash:
            raise RuntimeError(f"{local}: copy does not match the pinned SHA-256")
        self.command = [str(self.exe)]
        if os.name != "nt":
            from build_environment import WINE_ROOT
            self.env.update(WINEPREFIX=str(wine_build_prefix()), WINEDEBUG="-all", WINEDLLOVERRIDES="d3dcompiler_47=n",
                            DYLD_LIBRARY_PATH=str(WINE_ROOT / "lib/external"))
            self.command.insert(0, str(WINE_ROOT / "bin/wine"))

    def compile(self, source, entry, target, output):
        """Writes output and output.asm, then returns the bytecode checked for SM version and END."""
        asm = Path(f"{output}.asm")
        asm.unlink(missing_ok=True)
        # D3D_COMPILE_STANDARD_FILE_INCLUDE searches beside the including file
        # first, then the working directory for the shared shader library.
        subprocess.run([*self.command, str(Path(source).resolve()), entry, target, str(Path(output).resolve())],
                       cwd=fp.SHADERS, env=self.env, check=True, timeout=120)
        if not asm.read_text().startswith("//\n// Generated by Microsoft (R) HLSL Shader Compiler 10.1\n"):
            raise RuntimeError(f"{asm.name}: not disassembled by Microsoft's compiler")
        return bytecode(output, target)

    def disassemble(self, output, target):
        """Re-disassemble a validated offline bytecode transform with the pinned DLL."""
        bytecode(output, target)
        Path(f"{output}.asm").unlink(missing_ok=True)
        subprocess.run([*self.command, str(output), '--disassemble', target, str(output)],
                       env=self.env, check=True, timeout=120)
        if not Path(f"{output}.asm").read_text().startswith("//\n// Generated by Microsoft (R) HLSL Shader Compiler 10.1\n"):
            raise RuntimeError(f"{output}: missing Microsoft disassembly")


def bytecode(path, target):
    data = Path(path).read_bytes()
    if len(data) % 4: raise ValueError(f"{Path(path).name}: non-DWORD size")
    words = struct.unpack(f"<{len(data)//4}I", data)
    major, minor = target[3], target[5]
    expected = (0xfffe0000 if target.startswith("vs") else 0xffff0000) | int(major) << 8 | int(minor)
    if words[0] != expected or words[-1] != 0xffff: raise ValueError(f"{Path(path).name}: invalid {target} bytecode markers")
    return data, words


def rows(words):
    return ["    " + ", ".join(f"0x{w:08x}" for w in words[i:i+8]) + "," for i in range(0, len(words), 8)]


def instructions(path):
    """D3DDisassemble text without comments, blank lines and the /* n */ or n: instruction numbers."""
    lines = (re.sub(r"^(?:/\*.*?\*/|\d+:)\s*", "", line.split("//", 1)[0].strip()) for line in Path(path).read_text().rstrip("\0").splitlines())
    return [line for line in lines if line]


def validate_assembly(path, target, slot_limit=512, register_limit=32):
    """Baseline SM3 (or ps_2_0 with smaller limits) instruction slots and register limits.

    Cost references: Microsoft dx9-graphics-reference-asm-{ps,vs}-instructions-
    {ps,vs}-3-0. Only 2D texture instructions are costed here; compile_local_light_shaders.py
    adds the cube surcharge. A break_ne/lt/gt with identical operands can never exit its loop.
    """
    assembly = path.read_text().rstrip("\0")
    costs = dict.fromkeys("abs add break cmp dp3 dp4 else endif exp expp frc log logp mad max min mov mova mul nop rcp ret rsq setp sge slt sub texld".split(), 1)
    costs.update(dict.fromkeys("call crs dp2add dsx dsy endloop endrep lrp m3x2 texkill texldl".split(), 2))
    costs.update(dict.fromkeys("breakp callnz if ifc loop m3x3 m4x3 nrm pow rep texldd texldp lit sgn".split(), 3))
    costs.update(m3x4=4, m4x4=4, texldb=6, sincos=8)
    slots = 0; counts = {}
    for line in instructions(path):
        tokens = line.split()
        if tokens[0] in {"break_ne", "break_lt", "break_gt"}:
            operands = [s.strip() for s in line[len(tokens[0]):].split(",")]
            if len(operands) == 2 and operands[0] == operands[1]:
                raise ValueError(f"{path.name}: non-exiting loop branch: {line}")
        op = tokens[0].split("_")[0]
        if op in {"ps", "vs", "def", "defi", "defb", "dcl", "label"}: continue
        if op not in costs: raise ValueError(f"{path.name}: unknown opcode {tokens[0]}")
        slots += 3 if op == "break" and "_" in tokens[0] else costs[op]
        counts[op] = counts.get(op, 0) + 1
    if slots > slot_limit: raise ValueError(f"{path.name}: {slots} static slots exceeds {target} {slot_limit}")
    temps = [int(n) for n in re.findall(r"\br(\d+)\b", assembly)]
    if max(temps, default=-1) >= register_limit: raise ValueError(f"{path.name}: temporary register limit")
    samplers = sorted({int(n) for n in re.findall(r"\bs(\d+)\b", assembly)})
    if samplers and max(samplers) >= (4 if target.startswith("vs") else 16):
        raise ValueError(f"{path.name}: sampler register limit")
    return {"static_instruction_slots": slots, "temporary_registers": max(temps, default=-1) + 1,
            "samplers": samplers, "instructions": counts}
