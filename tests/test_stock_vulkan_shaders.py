#!/usr/bin/env python3
"""Verify stock Vulkan shader ABI adaptation and inactive MoreLight accumulation."""
import hashlib
import math
from pathlib import Path
import sys
import struct
import tempfile
from contextlib import nullcontext
from types import SimpleNamespace as NS
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from scripts import prepare_stock_vulkan_shaders as stock


def reg(kind, index, mask=15, saturated=False):
    return NS(rtype=kind, index=index, mask=mask, rel=None, sat=saturated)


def verify_inactive(terrain):
    groups = range(238, 251, 3) if terrain else range(236, 240)
    native = NS(op=4, name="mad", srcs=[reg(2, 20), reg(0, 9), reg(0, 1)])
    code = [native]
    taps = []
    for register in groups:
        accumulator = reg(0, 1, 7, saturated=(register == groups[-1]))
        inputs = [reg(2, register), reg(0, 3), reg(0, 1)]
        if terrain:
            code.extend([NS(op=4, srcs=inputs), NS(op=11, srcs=[]), NS(op=6, srcs=[])])
            inputs = [reg(0, 2), reg(0, 2), reg(0, 1)]
        tap = NS(op=4, name="mad", dst=accumulator, srcs=inputs)
        code.append(tap)
        taps.append(tap)
    record = NS(name="Terrain" if terrain else "Diffuse_T1", sh=NS(insts=code), md5="fixture")
    stock.disable_extra_lights(record)
    assert native.op == 4 and native.srcs[0].index == 20
    # A light at the vertex has an undefined normalized direction. Its contribution
    # must not reach any step in the RGB accumulator, even before the saturated step.
    rgb = 1.25
    for index, tap in enumerate(taps):
        assert (tap.op, tap.name, tap.dst.mask, tap.dst.sat) == (1, "mov", 7, index == len(taps) - 1)
        assert len(tap.srcs) == 1 and tap.srcs[0].index == tap.dst.index
        rgb = rgb if tap.op == 1 else rgb + 0.0 * math.nan
        if tap.dst.sat:
            rgb = min(max(rgb, 0.0), 1.0)
        assert math.isfinite(rgb)
    assert rgb == 1.0


verify_inactive(False)
verify_inactive(True)

# The source distribution must include the helper used for custom client archives.
assert (stock.INTEGRATION / "classify_more_light.cpp").is_file(), "Missing MoreLight shader classifier"

# Both names point to one new program. The stock record already has a translation.
known, custom = b"base", b"mod!"
known_id = hashlib.md5(known).hexdigest()
manifest = f"record {known_id} vertex vs_3_0 vertex/{known_id}.spv vconst=64 pconst=16\nname A:0\nname B:0\n"
def container(code):
    return b"HSXG" + struct.pack("<II", 0x10003, 2) + known + code


def split(data):
    magic, version, count = struct.unpack_from("<III", data)
    return magic, version, count, [dict(i=i, code=data[12+i*4:16+i*4]) for i in range(count)], len(data)


archives = {"base": container(known), "mod": container(custom)}
def open_archive(key):
    return nullcontext(NS(has=lambda name: True, read=lambda name: archives[key]))


with patch.object(stock.client_archives, "chain", return_value=["base", "mod"]), patch.object(stock.mpq, "Archive", open_archive):
    records, recognized = stock.collect(Path("."), None, manifest, NS(split=split, Record=NS),
                                        NS(decode=lambda code: NS(profile="vs_3_0")))
assert len(records) == 1 and records[0].code == custom and records[0].names == ["A:1", "B:1"]
assert not recognized

source = "} regs;\nvoid main()\n{\n vec4 v = regs.v[240] + regs.v[index] + regs.v[2];\n}"
normal, high = stock.stock_vertex(source, "REGISTER_ABI", ())
assert high and "ReadVertexReg(240)" in normal and "vDrawIndex = uint(gl_InstanceIndex)" in normal
unlit, high = stock.stock_vertex(source, "REGISTER_ABI", range(236, 247))
assert not high and "vec4(0.0) + ReadVertexReg(index) + ReadVertexReg(2)" in unlit
with tempfile.TemporaryDirectory(dir=fp.output_dir()) as tmp:
    work = Path(tmp)
    module = work / "module"
    module.write_bytes(b"a\r\nb")
    old = stock.fingerprint(work, ["module"])
    source_id = stock.fingerprint(work, ["module"], source=True)
    module.write_bytes(b"a\nb")
    assert stock.fingerprint(work, ["module"]) != old
    assert stock.fingerprint(work, ["module"], source=True) == source_id
print("Stock Vulkan register mapping, MoreLight accumulator and input identity checks passed")
