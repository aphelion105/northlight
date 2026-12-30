"""Compile the linked Vulkan client's real VBAO fragments and check the GxEffects ABI."""

from pathlib import Path
import struct
import subprocess

from integrations.wowdecomp.build_vulkan_effects import vbao_sources


def check_native_vbao(tool, scratch):
    root = Path(__file__).resolve().parents[1] / "shaders"
    sources = vbao_sources(root)
    assert tuple(sources) == ("VBAOOnly", "VBAOOnlyMedium", "VBAOOnlyLow")
    modules = set()
    for name, source in sources.items():
        fragment = scratch / f"{name}.frag"
        spirv = scratch / f"{name}.spv"
        fragment.write_text(source, encoding="utf-8")
        subprocess.run([tool, "-V", "-Os", "--target-env", "vulkan1.0", "--spirv-val",
                        "-D", "--hlsl-dx9-compatible", "-e", "main", "-I" + str(root),
                        fragment, "-o", spirv], check=True)
        code = spirv.read_bytes()
        words = struct.unpack(f"<{len(code) // 4}I", code)
        assert words[:2] == (0x07230203, 0x00010000), name
        bindings, sets = {}, {}
        bit_count = False
        i = 5
        while i < len(words):
            length, op = words[i] >> 16, words[i] & 0xFFFF
            assert length > 0 and i + length <= len(words)
            if op == 71 and words[i + 2] in (33, 34):  # OpDecorate Binding / DescriptorSet
                dst = bindings if words[i + 2] == 33 else sets
                dst[words[i + 1]] = words[i + 3]
            bit_count |= op == 205  # OpBitCount
            i += length
        # Liquid masks are unavailable at opaque contact lighting time.
        assert sorted(bindings.values()) == [1, 16] and sets == dict.fromkeys(bindings, 0), name
        assert bit_count, name
        modules.add(code)
    assert len(modules) == 3, "Distinct Native VBAO quality levels required"
