"""Translate Northlight's compiled fullscreen effects for the native GxEffects ABI."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "shaders"))
from shader_sources import source_hashes, VBAO_ONLY_ENTRIES, vbao_source_text


EFFECTS = (
    "AO", "AOOnly",
    "HDAOOnly", "HDAOOnlyMedium", "HDAOOnlyLow",
    "HBAOPlusOnly", "HBAOPlusOnlyMedium", "HBAOPlusOnlyLow",
    "GTAOOnly", "GTAOOnlyMedium", "GTAOOnlyLow",
    "ASSAOOnly", "ASSAOOnlyMedium", "ASSAOOnlyLow",
    "AOBlurNoWater", "Composite", "ContactBloom",
)
ACTOR_AO = ("AOActorPrepare", "HBAOActorOnly", "GTAOActorOnly")
WORLD_NORMALS = ("WorldNormalsNoDistance", "WorldNormalsView")
HDR = (
    "HdrMeter", "HdrReduceLinear", "HdrDecodeWorld", "HdrAdapt", "HdrBloomHorizontal", "HdrBloomVertical",
    "HdrBloomWideHorizontal", "HdrBloomWideVertical", "HdrBloomWideResolve", "HdrWorldLinearOnly", "HdrCalibration",
)

def effect_glsl(binary, emitter, pixel_constant_rows, *, vertex_inputs=None):
    allowed = ([], ["texcoord0"]) if vertex_inputs is None else (vertex_inputs,)
    if emitter.reads not in allowed or any(x not in ("2d", "cube") for x in emitter.samplers.values()):
        raise ValueError(f"{binary.name}: shader requires an unsupported effect input")
    # Fullscreen effects have no draw registers or material blend state.
    emitter.is_effect = True
    source = emitter.text()
    if vertex_inputs is None:
        source, varying_count = re.subn(
            r"layout\(location = \d+\) in vec4 texcoord0;",
            "layout(location = 0) in vec2 effectUV;\n#define texcoord0 vec4(effectUV, 0.0, 1.0)",
            source,
        )
        if varying_count != len(emitter.reads):
            raise ValueError(f"{binary.name}: wowdecomp varying ABI changed")
    source, uniform_count = re.subn(
        r"layout\(std140, set = 1, binding = 0\) uniform Regs \{.*?\} regs;",
        "layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;",
        source,
        flags=re.DOTALL,
    )
    if uniform_count != 1:
        raise ValueError(f"{binary.name}: wowdecomp translator ABI changed")
    source = re.sub(r"regs\.x\[(\d+)\]", lambda m: f"regs.c[{int(m[1]) + pixel_constant_rows}]", source)
    source = source.replace("regs.p[", "regs.c[")
    source = source.replace("    if (regs.misc.x > 0.0 && oC0.a < regs.misc.x) discard;\n", "")
    if re.search(r"regs\.(x|v|p|misc)\b", source):
        raise ValueError(f"{binary.name}: unhandled translated register")
    return source


def vbao_sources(shader_root):
    """Bind the shared VBAO shader to the linked client's register bank and depth slot."""
    effects = (shader_root / "effects.hlsl").read_text(encoding="utf-8")
    # GxEffects binds the register bank at 16 and samplers at their slot numbers.
    # Opaque lighting precedes liquids, so there is no water mask to sample.
    effects = re.sub(r"sampler2D (\w+)\s*:\s*register\(s(\d+)\);", r"[[vk::binding(\2, 0)]] sampler2D \1;", effects)
    effects = re.sub(r"float4 (\w+)\s*:\s*register\(c(\d+)\);",
                     lambda m: "#define WaterInfo float4(0,0,0,0)" if m[1] == "WaterInfo"
                     else f"#define {m[1]} nativeRegs[{m[2]}]", effects)
    bank = "[[vk::binding(16, 0)]] cbuffer Registers { float4 nativeRegs[256]; };\n"
    source = vbao_source_text(shader_root, bank + effects)
    entry = "\nfloat4 main([[vk::location(0)]] float2 uv : TEXCOORD0) : SV_Target0"
    return {name: source + entry + f" {{ return {name}(uv); }}\n"
            for name in VBAO_ONLY_ENTRIES}


def shore_swash_source(tideglass, scratch):
    """Use the shared wave model with the native GxEffects descriptor layout."""
    from d3d11_shader_sources import materialize

    inputs = ("water_common.hlsli", "water_palette.hlsli", "common.hlsli", "water_registers.hlsli",
              "reflection_common.hlsli", "rain_rings.hlsli")
    materialize((tideglass / "shaders" / name for name in inputs), scratch)
    for name in inputs:
        path = scratch / name
        data = path.read_text(encoding="utf-8").replace("cbuffer NorthlightRegisters : register(b0)",
                                                       "[[vk::binding(16, 0)]] cbuffer NorthlightRegisters")
        data = re.sub(r"sampler2D (\w+)\s*:\s*register\(s(\d+)\);", r"[[vk::binding(\2, 0)]] sampler2D \1;", data)
        path.write_text(data, encoding="utf-8")
    model = Path(__file__).resolve().parents[3] / "src" / "water" / "tideglass_shore_swash.hlsli"
    (scratch / model.name).write_bytes(model.read_bytes())
    return (Path(__file__).resolve().parent / "shaders" / "NativeShoreSwash.hlsl").read_text(encoding="utf-8")


def projected_cloud_source(shader_root):
    """Adapt only the syntax of the shared surface and fog projection."""
    geometry = (shader_root / "world_effects_geometry.hlsl").read_text(encoding="utf-8")
    begin = geometry.index("float moonCloudTransmission(")
    end = geometry.index("float moonCloudVisibility(", begin)
    kernel = geometry[begin:end]
    sample = "tex2Dlod(atlas,float4(uv,0,0))"
    if kernel.count(sample) != 1:
        raise ValueError("Unexpected cloud atlas sample in world_effects_geometry.hlsl")
    return (kernel.replace(sample, "textureLod(atlas,uv,0.0)")
            .replace("float3", "vec3").replace("float2", "vec2")
            .replace("MoonCloudLayer", "regs.c[127]")
            .replace("saturate(", "projectedCloudUnit(").replace("mad(", "fma("))


def build(args):
    sys.path.insert(0, str(args.wowdecomp / "Tools" / "VulkanShaders"))
    from bls import dx9ir
    from bls.emitter import Emitter, PCONST

    class PixelPositionEmitter(Emitter):
        def dcl(self, instruction):
            if instruction.dst.rtype == dx9ir.RT_MISCTYPE and instruction.dst.index == 0:
                return
            super().dcl(instruction)

        def base_expr(self, operand):
            if operand.rtype == dx9ir.RT_MISCTYPE and operand.index == 0:
                return "vec4(gl_FragCoord.xy - vec2(0.5), 0.0, 1.0)"
            return super().base_expr(operand)

    class EffectPixelEmitter(PixelPositionEmitter):
        def const_expr(self, operand):
            if operand.rel:
                register, index, component = operand.rel
                if (register, index, component) != (dx9ir.RT_LOOP, 0, 0):
                    raise ValueError(f"unsupported effect relative constant c{operand.index}")
                return f"regs.c[{operand.index} + aL]"
            if operand.index in self.defs:
                return super().const_expr(operand)
            if operand.index >= 256:
                raise ValueError(f"effect constant c{operand.index} exceeds the effect register file")
            return f"regs.c[{operand.index}]"

    class LiquidEmitter(EffectPixelEmitter):
        def __init__(self, record, output):
            super().__init__(record)
            self.output = output

        def dest_name(self, dest):
            if dest.rtype == dx9ir.RT_COLOROUT:
                if self.output in ("wake", "pair"):
                    if dest.index not in (0, 1):
                        raise ValueError("unexpected Tideglass paired output")
                    return "oC0" if dest.index == 0 else ("wakeWay" if self.output == "wake" else "oC1")
                return "oC0" if dest.index == self.output else "unusedColour"
            if dest.rtype == dx9ir.RT_DEPTHOUT:
                return "unusedDepth"
            return super().dest_name(dest)

        def emit(self, instruction):
            if instruction.op != dx9ir.OP_TEXLDD:
                return super().emit(instruction)
            coord, sampler, dx, dy = instruction.srcs
            if instruction.predicated or instruction.pred is not None or self.samplers.get(sampler.index) != "2d":
                raise ValueError("unsupported Tideglass texture gradient")
            uv, gradient_x, gradient_y = (self.src_sw(register, [0, 1]) for register in (coord, dx, dy))
            self.assign(instruction.dst, full=f"textureGrad(s{sampler.index}, {uv}, {gradient_x}, {gradient_y})")

    def tideglass_glsl(export, name, output=None, column_mask=None, clip_material=True, mask_slot=0, ripple_plane=False,
                       late_scene_depth=False, custom_vertex=False):
        header = tideglass / "generated" / (export + ".h")
        payload = header.read_bytes()
        if hashlib.sha256(payload).hexdigest() != water_manifest["files"][f"generated/{export}.h"]:
            raise ValueError(f"{header}: generated shader differs from the reviewed Tideglass export")
        code = b"".join(struct.pack("<I", int(word, 16)) for word in re.findall(rb"0x[0-9A-Fa-f]{8}", payload))
        record = SimpleNamespace(kind="pixel", code=code, sh=dx9ir.decode(code), names=[name], md5=hashlib.md5(code).hexdigest())
        emitter = PixelPositionEmitter(record) if output is None else LiquidEmitter(record, output)
        emitter.run()
        source = effect_glsl(header, emitter, PCONST, vertex_inputs=["texcoord0"] if custom_vertex else None)
        if output == "wake":
            if emitter.reads or "discard" in source or "texture(" in source or "textureGrad(" in source:
                raise ValueError("Tideglass wake map requires fullscreen inputs or fragment-only instructions")
            source = source.replace("layout(location = 0) out vec4 oC0;",
                                    "vec4 oC0;\nvec4 wakeWay;\nvec2 wakeTexel;", 1)
            source = source.replace("gl_FragCoord.xy - vec2(0.5)", "wakeTexel")
            source = source.replace("void main()", "void traceWake()", 1) + """
layout(local_size_x = 8, local_size_y = 8) in;
layout(set = 0, binding = 17, rgba32f) uniform writeonly image2D wakePlaceMap;
layout(set = 0, binding = 18, rgba32f) uniform writeonly image2D wakeWayMap;

void main()
{
    ivec2 texel = ivec2(gl_GlobalInvocationID.xy);
    wakeTexel = vec2(texel);
    wakeWay = vec4(0.0);
    traceWake();
    imageStore(wakePlaceMap, texel, oC0);
    imageStore(wakeWayMap, texel, wakeWay);
}
"""
        elif output is not None:
            secondary = "oC1" if output == "pair" else "unusedColour"
            source = source.replace("void main()", f"vec4 {secondary};\nvec4 unusedDepth;\n\nvoid main()", 1)
        if column_mask:
            # Neighbours of another liquid type are dry for this material's depth and refraction calculations.
            source, reads = re.subn(rf"textureLod\(s{mask_slot}, ", "nativeLiquidDepth(", source)
            if reads == 0:
                raise ValueError(f"{header}: liquid depth sampler ABI changed")
            if column_mask == "magma":
                depth = "surface.y == 3.0 ? surface.x : surface.y == 5.0 ? -surface.x : 1.0"
            elif column_mask == "all":
                depth = "surface.y > 0.0 ? surface.x : 1.0"
            else:
                depth = "surface.y >= regs.c[92].x && surface.y <= regs.c[92].y ? surface.x : 1.0"
            source = source.replace("void main()", f"""vec4 nativeLiquidDepth(vec2 uv, float lod)
{{
    vec2 surface = textureLod(s{mask_slot}, uv, lod).rg;
    surface.y = floor(surface.y);
    return vec4({depth});
}}

void main()""", 1)
        if column_mask and clip_material:
            allowed = "surface.y == 3.0 || surface.y == 5.0" if column_mask == "magma" else (
                "surface.y >= regs.c[92].x && surface.y <= regs.c[92].y"
            )
            source, entries = re.subn(
                r"void main\(\)\s*\{",
                f"""void main()
{{
    vec2 surface = texelFetch(s0, ivec2(gl_FragCoord.xy), 0).rg;
    surface.y = floor(surface.y);
    if (!({allowed})) discard;""",
                source, count=1,
            )
            if entries != 1:
                raise ValueError(f"{header}: liquid entry point ABI changed")
        if late_scene_depth:
            if re.search(r"\bbinding\s*=\s*10\b", source):
                raise ValueError(f"{header}: sampler 10 is needed for late slime depth")
            source = source.replace("void main()", "layout(set = 0, binding = 10) uniform sampler2D lateSceneDepth;\n\nvoid main()", 1)
            material_clip = f"if (!({allowed})) discard;"
            source = source.replace(material_clip, material_clip + """
    const float depthTolerance = 2.4e-7; // Four D24 steps for the stock and mask rasterizations.
    if (surface.x > texelFetch(lateSceneDepth, ivec2(gl_FragCoord.xy), 0).r + depthTolerance) discard;""", 1)
        if ripple_plane:
            # Guard the simulation on draws of other floors which share the same material.
            # The depth-to-world-Z mapping matches Tideglass ViewPoint and ToWorld.
            source, reads = re.subn(r"textureLod\(s6, ", "nativeRippleState(", source)
            if reads == 0 or "vec2 surface = texelFetch(s0, ivec2(gl_FragCoord.xy), 0).rg;" not in source:
                raise ValueError(f"{header}: ripple sampler or material mask ABI changed")
            source = source.replace("void main()", """bool nativeRipplePlane;

vec4 nativeRippleState(vec2 uv, float lod)
{
    return nativeRipplePlane ? textureLod(s6, uv, lod) : vec4(0.0);
}

void main()""", 1)
            guard = """
    nativeRipplePlane = false;
    if (regs.c[26].w > 0.0)
    {
        vec2 uv = gl_FragCoord.xy / regs.c[0].zw;
        vec2 ndc = uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0);
        vec2 viewRay = (ndc - regs.c[2].zw) / regs.c[2].xy;
        float viewZ = regs.c[3].y / (surface.x - regs.c[3].x);
        float height = dot(vec3(viewRay, 1.0), vec3(regs.c[4].z, regs.c[5].z, regs.c[6].z)) * viewZ + regs.c[7].z;
        nativeRipplePlane = abs(height - regs.c[93].x) <= 0.6;
    }"""
            material_clip = f"if (!({allowed})) discard;"
            source = source.replace(material_clip, material_clip + guard, 1)
        return source

    def tideglass_compute_pair(source, name, *, restrict_ripples=False, reflection=False, masked=True):
        if any(token in source for token in (" in vec", "texture(", "textureGrad(", "dFdx(", "dFdy(")):
            raise ValueError(f"{name}: expected explicit-LOD fullscreen bytecode for the compute pass")
        source = source.replace("layout(location = 0) out vec4 oC0;", "vec4 oC0;\nvec2 nativePixel;")
        source = source.replace("gl_FragCoord.xy - vec2(0.5)", "nativePixel")
        source = source.replace("discard;", "{ oC0 = vec4(0.0); oC1 = vec4(0.0); return; }")
        source = source.replace("void main()", "void shadeLiquid()", 1)
        receiver_pick = ""
        if reflection and tideglass_020:
            # Resolve ownership for the same native texel the SM3 shader would
            # sample. Run its ray on that texel at native scale.
            source = source.replace("regs.c[79]", "(vec4(0.0, 0.0, regs.c[79].zw))")
            # An enclosed receiver has no lower-sky fog tint in the reflected leg.
            source = source.replace("regs.c[45]", "vec4(regs.c[45].x, nativeIndoorReceiver ? 0.0 : regs.c[45].y, regs.c[45].zw)")
            source = source.replace("void shadeLiquid()", """bool liquidVisible(ivec2 receiver)
{
    vec2 surface = texelFetch(s0, receiver, 0).rg;
    surface.y = floor(surface.y);
    return surface.y >= regs.c[92].x && surface.y <= regs.c[92].y &&
           surface.x < texelFetch(s1, receiver, 0).r;
}

bool nativeIndoorReceiver;

void shadeLiquid()""", 1)
            receiver_pick = """
    if (any(greaterThan(regs.c[79].xy, vec2(0.0)))) {
        ivec2 first = ivec2(regs.c[0].xy);
        ivec2 last = first + ivec2(regs.c[0].zw) - 1;
        receiver = clamp(receiver, first, last);
        if (!liquidVisible(receiver)) {
            ivec2 left = receiver - 1;
            ivec2 right = receiver + 1;
            vec2 scale = regs.c[1].xy * regs.c[95].xy;
            ivec2 leftCell = ivec2(floor((vec2(left) + 0.5) * scale));
            ivec2 rightCell = ivec2(floor((vec2(right) + 0.5) * scale));
            ivec2 neighbour = mix(mix(receiver, right, equal(rightCell, pixel)), left, equal(leftCell, pixel));
            neighbour = clamp(neighbour, first, last);
            if (liquidVisible(ivec2(neighbour.x, receiver.y))) receiver.x = neighbour.x;
            else if (liquidVisible(ivec2(receiver.x, neighbour.y))) receiver.y = neighbour.y;
            else if (liquidVisible(neighbour)) receiver = neighbour;
        }
    }
    nativePixel = vec2(receiver);"""
        plane_test = """
    // The composites sample detail only at pixels accepted by the same liquid mask.
    if (surface.y < regs.c[92].x || surface.y > regs.c[92].y) return;"""
        if reflection:
            source = source.replace("regs.c[66]", "vec4(nativeReflectionHeight, regs.c[66].yzw)")
            source = source.replace("void shadeLiquid()", """layout(set = 0, binding = 15) uniform sampler2D nativeMirrorPlane;
float nativeReflectionHeight;

void shadeLiquid()""", 1)
            plane_test = """
    int count = int(regs.c[69].x);
    if (count > 0) {
        int current = int(regs.c[69].y);
        nativeReflectionHeight = regs.c[68][current];
        int owner = -1;
        if (surface.y >= regs.c[92].x && surface.y <= regs.c[92].y) {
            vec2 uv = (vec2(receiver) + 0.5) * regs.c[1].xy;
            vec2 ndc = uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0);
            vec2 ray = (ndc - regs.c[2].zw) / regs.c[2].xy;
            float viewZ = regs.c[3].y / (surface.x - regs.c[3].x);
            float height = dot(vec3(ray, 1.0), vec3(regs.c[4].z, regs.c[5].z, regs.c[6].z)) * viewZ + regs.c[7].z;
            float difference = 0.75;
            for (int plane = 0; plane < count; ++plane) {
                float error = abs(height - regs.c[68][plane]);
                if (error < difference) {
                    difference = error;
                    owner = plane;
                }
            }
        }
        if (owner != current) {
            // The first resolve clears misses. Later views only write their own pixels.
            if (current != 0) return;
            surface = vec2(1.0, 0.0);
        }
    } else {
        vec2 mirrorPlane = texelFetch(nativeMirrorPlane, ivec2(0), 0).rg;
        nativeReflectionHeight = mirrorPlane.x;
        if (mirrorPlane.y < 0.5) surface = vec2(1.0, 0.0);
    }"""
        ripple_test = ""
        if restrict_ripples:
            source, reads = re.subn(r"textureLod\(s6, ", "nativeDetailRipple(", source)
            if not reads:
                raise ValueError(f"{name}: missing ripple sampler")
            source = source.replace("void shadeLiquid()", """bool nativeRipplePlane;

vec4 nativeDetailRipple(vec2 uv, float lod)
{
    return nativeRipplePlane ? textureLod(s6, uv, lod) : vec4(0.0);
}

void shadeLiquid()""", 1)
            ripple_test = """
        vec2 uv = (vec2(receiver) + 0.5) * regs.c[1].xy;
        vec2 ndc = uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0);
        vec2 viewRay = (ndc - regs.c[2].zw) / regs.c[2].xy;
        float viewZ = regs.c[3].y / (surface.x - regs.c[3].x);
        float height = dot(vec3(viewRay, 1.0), vec3(regs.c[4].z, regs.c[5].z, regs.c[6].z)) * viewZ + regs.c[7].z;
        nativeRipplePlane = regs.c[26].w > 0.0 && abs(height - regs.c[93].x) <= 0.6;"""
        shade = "    shadeLiquid();"
        if masked:
            shade = """
    ivec2 receiver = ivec2((nativePixel + 0.5) * (1.0 + regs.c[79].xy));""" + receiver_pick + """
    vec2 surface = texelFetch(s0, receiver, 0).rg;"""
            if reflection and tideglass_020:
                shade += "\n    nativeIndoorReceiver = fract(surface.y) > 0.0;"
            shade += "\n    surface.y = floor(surface.y);" + plane_test + """
    if (surface.y >= regs.c[92].x && surface.y <= regs.c[92].y)
    {""" + ripple_test + """
        shadeLiquid();"""
            if reflection and tideglass_020:
                shade += "\n        if (nativeIndoorReceiver && oC1.r > 0.0) oC1.b = 1.0;"
            shade += "\n    }"
        return source + """
layout(local_size_x = 8, local_size_y = 8) in;
layout(set = 0, binding = 17, rgba16f) uniform writeonly image2D firstResult;
layout(set = 0, binding = 18, rgba16f) uniform writeonly image2D secondResult;

void main()
{
    ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
    if (any(greaterThanEqual(pixel, ivec2(regs.c[95].xy)))) return;
    nativePixel = vec2(pixel);
    oC0 = vec4(0.0);
    oC1 = vec4(0.0);\n""" + shade + """
    imageStore(firstResult, pixel, oC0);
    imageStore(secondResult, pixel, oC1);
}
"""

    shader_root = args.bytecode.parent
    # These two GLSL fragments are appended to translated SM3 programs.
    transfer = '\n#define NORTHLIGHT_GLSL\n' + (shader_root / "world_effects_transfer.hlsl").read_text(encoding="utf-8") + '\n'
    manifest = json.loads((shader_root / "shader-build.json").read_text(encoding="utf-8"))
    effect_source = shader_root / "effects.hlsl"
    if hashlib.sha256(effect_source.read_bytes()).hexdigest() != manifest["source_sha256"]:
        raise ValueError(f"{effect_source}: rebuild the D3D9 shaders before translating them")
    actor_source = shader_root / "ao_actor.hlsl"
    if hashlib.sha256(effect_source.read_bytes() + b"\n" + actor_source.read_bytes()).hexdigest() != manifest["actor_source_sha256"]:
        raise ValueError(f"{actor_source}: rebuild the D3D9 actor AO shaders before translating them")
    world_manifest = json.loads((shader_root / "world-shader-build.json").read_text(encoding="utf-8"))
    hdr_manifest = json.loads((shader_root / "hdr-shader-build.json").read_text(encoding="utf-8"))
    hdr_source = shader_root / "hdr_effects.hlsl"
    if (hashlib.sha256(hdr_source.read_bytes()).hexdigest() != hdr_manifest["source_sha256"] or
            hashlib.sha256((shader_root / "world_effects_transfer.hlsl").read_bytes()).hexdigest() != hdr_manifest.get("transfer_sha256") or
            hashlib.sha256((shader_root / "hdr_emission.hlsli").read_bytes()).hexdigest() != hdr_manifest.get("emission_sha256") or
            hashlib.sha256((shader_root / "hdr_output.hlsli").read_bytes()).hexdigest() != hdr_manifest.get("output_sha256") or
            hashlib.sha256((shader_root / "wide_bloom.hlsl").read_bytes()).hexdigest() != hdr_manifest.get("wide_bloom_sha256")):
        raise ValueError(f"{hdr_source}: rebuild the D3D9 HDR shaders before translating them")
    for name, expected in world_manifest["normal_sources"].items():
        source = shader_root / name
        if hashlib.sha256(source.read_bytes()).hexdigest() != expected:
            raise ValueError(f"{source}: rebuild the world-normal shaders before translating them")

    celestial_manifest = json.loads((shader_root / "celestial-disc-shader-build.json").read_text(encoding="utf-8"))
    celestial_source = shader_root / "celestial_disc_effects.hlsl"
    if (source_hashes(celestial_source) != celestial_manifest.get("sources") or
            celestial_manifest["sources"][celestial_source.name] != celestial_manifest["source_sha256"]):
        raise ValueError(f"{celestial_source}: rebuild the D3D9 celestial shaders before translating them")

    native_shaders = Path(__file__).resolve().parent / "shaders"
    sources = {"BloomComposite": (native_shaders / "BloomComposite.frag").read_text(encoding="utf-8"), "HorizonHaze": (native_shaders / "HorizonHaze.frag").read_text(encoding="utf-8")}
    field = (native_shaders / "RegionalField.glsl").read_text(encoding="utf-8")
    shadows = (native_shaders / "AtmosphereShadows.glsl").read_text(encoding="utf-8")
    kernel = (shader_root / "world_effects_shadow_kernel.hlsl").read_text(encoding="utf-8")
    contacts = (shader_root / "contact_shadows.hlsli").read_text(encoding="utf-8")
    cascade = (native_shaders / "DirectionalCascade.glsl").read_text(encoding="utf-8")
    surface = (native_shaders / "OpaqueSurface.glsl").read_text(encoding="utf-8")
    surface_weather = (native_shaders / "SurfaceWeather.glsl").read_text(encoding="utf-8")
    surface_weather = surface_weather.replace('#include "material_highlights.hlsli"',
                                              (shader_root / "material_highlights.hlsli").read_text(encoding="utf-8"))
    actor_receiver = (native_shaders / "ActorReceiver.glsl").read_text(encoding="utf-8")
    material_normals = actor_receiver + (native_shaders / "MaterialNormals.glsl").read_text(encoding="utf-8")
    coefficients = (native_shaders / "ProbeLightingCoefficients.glsl").read_text(encoding="utf-8")
    probes = coefficients + (native_shaders / "OpaqueProbeLighting.glsl").read_text(encoding="utf-8")
    fog_depth = (native_shaders / "FogReceiverDepth.glsl").read_text(encoding="utf-8")
    probe_basis = (native_shaders / "ProbeIrradianceBasis.glsl").read_text(encoding="utf-8")
    for name in ("DirectionalVisibility", "ProbeIrradiance", "ProbeComposite", "RegionalFog", "RegionalFogComposite",
                 "AtmosphereVolume", "AtmosphereComposite", "AtmosphereFroxelResolve"):
        source = (native_shaders / (name + ".frag")).read_text(encoding="utf-8")
        sources[name] = (source.replace('#include "RegionalField.glsl"', field)
                         .replace('#include "FogReceiverDepth.glsl"', fog_depth)
                         .replace('#include "world_effects_shadow_kernel.hlsl"', kernel)
                         .replace('#include "DirectionalCascade.glsl"', cascade)
                         .replace('#include "AtmosphereShadows.glsl"', shadows)
                         .replace('#include "ProbeIrradianceBasis.glsl"', probe_basis)
                         .replace('#include "MaterialNormals.glsl"', material_normals))
    sources["AtmosphereFroxelCompute"] = sources["AtmosphereVolume"].replace(
        "#version 450", "#version 450\n#define ATMOSPHERE_FROXEL 1", 1)
    sources["AtmosphereFroxelInjectCompute"] = sources["AtmosphereFroxelCompute"].replace(
        "#version 450", "#version 450\n#define ATMOSPHERE_COEFFICIENTS 1", 1)
    sources["AtmosphereFroxelReprojectCompute"] = (native_shaders / "AtmosphereFroxelHistory.comp").read_text(encoding="utf-8")
    sources["AtmosphereFroxelPrefixCompute"] = sources["AtmosphereFroxelReprojectCompute"].replace(
        "#version 450", "#version 450\n#define ATMOSPHERE_PREFIX 1", 1)
    sources["AtmosphereDepthBlur"] = sources["AtmosphereComposite"].replace(
        "#version 450", "#version 450\n#define ATMOSPHERE_DEPTH_BLUR 1", 1)
    sources["AtmosphereFroxelResolveWitness"] = sources["AtmosphereFroxelResolve"].replace(
        "#version 450", "#version 450\n#define ATMOSPHERE_RESOLVE_WITNESS 1", 1)
    sources["ProbeIrradianceMaterial"] = sources["ProbeIrradiance"].replace("#version 450", "#version 450\n#define MATERIAL_IRRADIANCE 1", 1)
    for name in ("ProbeIrradiance", "ProbeIrradianceMaterial"):
        sources[name + "Compute"] = sources[name].replace(
            "#version 450", "#version 450\n#define PROBE_COEFFICIENTS 1", 1).replace(
            '#include "ProbeLightingCoefficients.glsl"', coefficients)
        sources[name] = sources[name].replace('#include "ProbeLightingCoefficients.glsl"', coefficients)
    for name in ("RegionalFog", "AtmosphereVolume"):
        sources[name + "SpellCurve"] = sources[name].replace("#version 450", "#version 450\n#define SPELL_FOG_CURVE 1", 1)
    for name in ("StaticSunMap", "StaticSunMerge", "StaticSunComposite"):
        source = (native_shaders / (name + ".frag")).read_text(encoding="utf-8")
        sources[name] = (source.replace('#include "DirectionalCascade.glsl"', cascade)
                         .replace('#include "world_effects_shadow_kernel.hlsl"', kernel)
                         .replace('#include "contact_shadows.hlsli"', contacts))
    sources["StaticSunComposite"] = (sources["StaticSunComposite"]
        .replace("#version 450", "#version 450\n#define PROJECTED_CLOUDS 1", 1)
        .replace('#include "world_effects_geometry.hlsl"', projected_cloud_source(shader_root)))
    for name in ("ProbeComposite", "StaticSunComposite"):
        sources[name] = (sources[name].replace('#include "OpaqueSurface.glsl"', surface)
                         .replace('#include "SurfaceWeather.glsl"', surface_weather)
                         .replace('#include "MaterialNormals.glsl"', material_normals)
                         .replace('#include "OpaqueProbeLighting.glsl"', probes))
        sources[name + "Receivers"] = sources[name].replace("#version 450", "#version 450\n#define AUTHORED_RECEIVERS 1", 1)
    sources["StaticSunInspection"] = sources["StaticSunComposite"].replace(
        "#version 450", "#version 450\n#define INSPECT_SHADOWS 1", 1)
    sources["StaticSunVisibility"] = sources["StaticSunComposite"].replace(
        "#version 450", "#version 450\n#define RESOLVE_VISIBILITY 1", 1)
    sources["TideglassSurfaceVisibility"] = sources["StaticSunComposite"].replace(
        "#version 450", "#version 450\n#define WATER_SURFACE_VISIBILITY 1", 1)
    for name in ("StaticSunComposite", "StaticSunCompositeReceivers"):
        sources[name + "Probes"] = sources[name].replace("#version 450", "#version 450\n#define COMBINE_PROBES 1", 1)
    for suffix in ("", "Receivers"):
        sources["NightFloor" + suffix] = sources["ProbeComposite" + suffix].replace(
            "#version 450", "#version 450\n#define NIGHT_FLOOR_ONLY 1", 1)
    for name in ("HdrInterfaceTransmission", "HdrInterfaceComposite", "HdrLegacyOpaque", "HdrLegacyEmission", "RegionalAppearance"):
        sources[name] = (native_shaders / (name + ".frag")).read_text(encoding="utf-8")
    sources["MenuPalette"] = (shader_root / "menu_palette.frag").read_text(encoding="utf-8").replace(
        '#include "sky_dome_gradient.hlsli"', (shader_root / "sky_dome_gradient.hlsli").read_text(encoding="utf-8"))
    legacy_translucency = (native_shaders / "HdrLegacyTranslucency.frag").read_text(encoding="utf-8")
    sources["HdrLegacyTranslucency"] = legacy_translucency
    sources["HdrLegacyTranslucencyPrepare"] = legacy_translucency.replace(
        "#version 450", "#version 450\n#define PREPARE_LEGACY_LAYER", 1)
    sources["RegionalAppearanceNames"] = sources["RegionalAppearance"].replace(
        "#version 450", "#version 450\n#define PROTECT_NAME_MASK 1", 1)
    surface_manifest = json.loads((shader_root / "surface-shader-build.json").read_text(encoding="utf-8"))
    surface_source = shader_root / "surface_effects.hlsl"
    if (hashlib.sha256(surface_source.read_bytes()).hexdigest() != surface_manifest["source_sha256"] or
            hashlib.sha256((shader_root / "lens_coatings.hlsli").read_bytes()).hexdigest() != surface_manifest.get("lens_coatings_sha256") or
            hashlib.sha256((shader_root / "snow_lens.hlsli").read_bytes()).hexdigest() != surface_manifest.get("snow_lens_sha256") or
            hashlib.sha256((shader_root / "heat_shimmer.hlsli").read_bytes()).hexdigest() != surface_manifest.get("heat_shimmer_sha256") or
            hashlib.sha256((shader_root / "rain_lens.hlsli").read_bytes()).hexdigest() != surface_manifest.get("rain_lens_sha256")):
        raise ValueError(f"{surface_source}: rebuild the surface-effect shaders before translating them")
    entries = [(name, manifest) for name in (*EFFECTS, *ACTOR_AO)] + [(name, world_manifest) for name in WORLD_NORMALS]
    entries.extend((name, hdr_manifest) for name in HDR)
    celestial = ("SolarVisibilityPS", "CelestialDiscPS", "CelestialVeilPS")
    entries.extend((name, celestial_manifest) for name in celestial)
    entries.extend((name, surface_manifest) for name in (
        "SnowQuality", "SnowPerformance", "WeatherLensParticle", "FrostVignette", "SandLens"))
    for name, shader_manifest in entries:
        binary = args.bytecode / (name + ".bin")
        code = binary.read_bytes()
        if hashlib.sha256(code).hexdigest() != shader_manifest["shaders"][name]["sha256"]:
            raise ValueError(f"{binary}: bytecode does not match the shader build manifest")
        record = SimpleNamespace(kind="pixel", code=code, sh=dx9ir.decode(code), names=[name], md5=hashlib.md5(code).hexdigest())
        emitter = EffectPixelEmitter(record) if name in celestial else Emitter(record)
        emitter.run()
        vertex_inputs = ["texcoord0", "texcoord1", "texcoord2", "texcoord3"] if name == "WeatherLensParticle" else None
        source = effect_glsl(binary, emitter, PCONST, vertex_inputs=vertex_inputs)
        if name == "Composite":
            if not all(term in source for term in ("void main()", "regs.c[2].z", "uniform sampler2D s0;")):
                raise ValueError(f"{binary}: contact visibility ABI changed")
            # Compile the shared bilateral upsampler's visibility output directly into the HDR pass.
            visibility = source.replace("void main()", "void sampleContactVisibility()", 1)
            visibility = visibility.replace("regs.c[2].z", "1.0")
            contact = (shader_root / "hdr_contact_transfer.hlsli").read_text(encoding="utf-8")
            sources["HdrContactComposite"] = visibility + transfer + contact + (native_shaders / "HdrContactComposite.glsl").read_text(encoding="utf-8")
        if name in ACTOR_AO:
            source, binding = re.subn(r"uniform sampler2D s4;", "uniform usampler2D s4;", source)
            source, actor_reads = re.subn(r"textureLod\(s4, ", "sampleAOActor(", source)
            if binding != 1 or not actor_reads or re.search(r"\btexture\w*\(s4,", source):
                raise ValueError(f"{binary}: actor AO stencil binding changed")
            source = source.replace("void main()", actor_receiver + """
vec4 sampleAOActor(vec2 uv, float lod)
{
    ivec2 size = textureSize(s4, 0);
    ivec2 at = clamp(ivec2(floor(uv * vec2(size))), ivec2(0), size - 1);
    return vec4(float(actorReceiverIndex(texelFetch(s4, at, 0).r) >= 0), 0.0, 0.0, 1.0);
}

void main()""", 1)
        if name in celestial:
            source, water_reads = re.subn(r"textureLod\(s2, ", "celestialLiquid(", source)
            if not water_reads:
                raise ValueError(f"{binary}: celestial liquid binding changed")
            source = source.replace("void main()", """vec4 celestialLiquid(vec2 uv, float lod)
{
    // The native mask carries raw device depth and a nonzero liquid bank after depth testing.
    vec2 surface = textureLod(s2, uv, lod).rg;
    return vec4(surface.x, step(0.5, surface.y), 0.0, 1.0);
}

void main()""", 1)
        if name in celestial[1:]:
            source = source.replace("vec4(effectUV, 0.0, 1.0)",
                                    "vec4(gl_FragCoord.xy * regs.c[0].xy, 0.0, 1.0)", 1)
            # The proxy shader emits either its encoded SDR screen blend or linear HDR light.
            emission = (shader_root / "hdr_emission.hlsli").read_text(encoding="utf-8")
            source = source.replace("void main()", "void celestial()", 1) + transfer + emission + """
layout(set = 0, binding = 7) uniform sampler2D celestialScene;

void main()
{
    celestial();
    if (regs.c[10].x > 1.5)
    {
        vec3 light = max(oC0.rgb, vec3(0.0));
        if (!any(greaterThan(light, vec3(0.0)))) discard;
        vec4 base = texelFetch(celestialScene, ivec2(gl_FragCoord.xy), 0);
        oC0 = vec4(hdrCompositeEmission(base.rgb, light, 1.0), base.a);
    }
}
"""
            if name == "CelestialDiscPS":
                # The disk is straight alpha, glare already carries its shoulder.
                source = source.replace(
                    "    celestial();\n",
                    "    celestial();\n    if (regs.c[12].w < 0.5) oC0.rgb *= oC0.a;\n", 1)
        sources[name] = source
    tideglass = args.tideglass or shader_root.parent / "tideglass"
    water_manifest = json.loads((tideglass / "source.json").read_text(encoding="utf-8"))
    tideglass_020 = "generated/ps_water_lamps.h" in water_manifest["files"]
    sources["TideglassUnderwater"] = tideglass_glsl("ps_underwater", "TideglassUnderwater",
                                                   column_mask="water", clip_material=False, mask_slot=11)
    sources["TideglassUnderwaterShared"] = tideglass_glsl("ps_underwater_shared", "TideglassUnderwaterShared",
                                                         column_mask="water", clip_material=False, mask_slot=10)
    sources["TideglassUnderwaterFoam"] = tideglass_glsl("ps_underwater_foam", "TideglassUnderwaterFoam",
                                                       column_mask="water", clip_material=False)
    sources["TideglassUnderwaterScenery"] = tideglass_glsl("ps_underwater_scenery", "TideglassUnderwaterScenery",
                                                          column_mask="water", clip_material=False, mask_slot=10)
    # This host lights the opaque scene before refraction. COLOR1 is only
    # needed by hosts that composite lighting after the water draw.
    sources["TideglassWater"] = tideglass_glsl("ps_water", "TideglassWater", output=0, column_mask="water", ripple_plane=True)
    sources["TideglassSlime"] = tideglass_glsl("ps_slime_deferred", "TideglassSlime", output=0, column_mask="water",
                                              ripple_plane=True, late_scene_depth=True)
    sources["TideglassRipple"] = tideglass_glsl("ps_ripple", "TideglassRipple", output=0)
    sources["TideglassCausticBounce"] = tideglass_glsl("ps_caustic_bounce", "TideglassCausticBounce")
    sources["TideglassPuddles"] = tideglass_glsl("ps_puddle", "TideglassPuddles")
    sources["TideglassFxaa"] = tideglass_glsl("ps_fxaa", "TideglassFxaa")
    sources["TideglassRainRing"] = tideglass_glsl("ps_ring", "TideglassRainRing", custom_vertex=True)
    sources["TideglassRainRingVertex"] = (native_shaders / "TideglassRainRing.vert").read_text(encoding="utf-8")
    ring_input = re.search(r"^layout\(location = \d+\) in vec4 texcoord0;$", sources["TideglassRainRing"], re.MULTILINE)
    if not ring_input or ring_input[0].replace(" in ", " out ") not in sources["TideglassRainRingVertex"]:
        raise ValueError("Tideglass rain ring vertex and fragment interfaces differ")
    sky_gradient = tideglass.parent / "shaders" / "compiled" / "WaterSkyGradient.bin"
    has_water_sky = tideglass_020 and (sky_gradient.is_file() or "WaterSkyGradient" in world_manifest["shaders"])
    if has_water_sky:
        if sky_gradient.is_file():
            sky_manifest = json.loads((sky_gradient.parent.parent / "world-shader-build.json").read_text(encoding="utf-8"))
        else:
            sky_gradient = args.bytecode / sky_gradient.name
            sky_manifest = world_manifest
        code = sky_gradient.read_bytes()
        if hashlib.sha256(code).hexdigest() != sky_manifest["shaders"]["WaterSkyGradient"]["sha256"]:
            raise ValueError(f"{sky_gradient}: bytecode does not match the world shader manifest")
        record = SimpleNamespace(kind="pixel", code=code, sh=dx9ir.decode(code),
                                 names=["WaterSkyGradient"], md5=hashlib.md5(code).hexdigest())
        emitter = Emitter(record)
        emitter.run()
        sources["TideglassSkyGradient"] = effect_glsl(sky_gradient, emitter, PCONST)
        for name in ("RegionalFog", "AtmosphereVolume"):
            sources[name + "WaterDepth"] = sources[name].replace(
                "#version 450", "#version 450\n#define WATER_FOG_DEPTH 1", 1)
    if tideglass_020:
        sources["TideglassObserveAir"] = tideglass_glsl(
            "ps_sky_observed_air", "TideglassObserveAir", output=1,
            column_mask="all", clip_material=False)
        memory = tideglass_glsl("ps_sky_memory", "TideglassSkyMemory",
                                column_mask="all", clip_material=False)
        memory, reads = re.subn(r"textureLod\(s3, ", "previousSky(", memory)
        if not reads:
            raise ValueError("Tideglass sky memory sampler ABI changed")
        sources["TideglassSkyMemory"] = memory.replace("void main()", """vec4 previousSky(vec2 uv, float lod)
{
    return regs.c[46].z > 0.5 ? textureLod(s3, uv, lod) : vec4(0.0);
}

void main()""", 1)
        sources["TideglassSkyMemoryExtend"] = tideglass_glsl("ps_sky_memory_extend", "TideglassSkyMemoryExtend")
        for name, export in (("TideglassWaterFine", "ps_water_fine"),
                             ("TideglassWaterMoments", "ps_water_moments"),
                             ("TideglassWaterMomentsFine", "ps_water_moments_fine")):
            sources[name] = tideglass_glsl(export, name, output=0, column_mask="water", ripple_plane=True)
        sources["TideglassSlimeFine"] = tideglass_glsl("ps_slime_deferred_fine", "TideglassSlimeFine",
                                                        output=0, column_mask="water", ripple_plane=True, late_scene_depth=True)
        sources["TideglassSlimeReflectionView"] = tideglass_glsl(
            "ps_slime_reflection_view", "TideglassSlimeReflectionView", output=0, column_mask="water", late_scene_depth=True)
        sources["TideglassWaterLamps"] = tideglass_glsl("ps_water_lamps", "TideglassWaterLamps",
                                                         output=0, column_mask="water")
        sources["TideglassSlimeUnderwaterScenery"] = tideglass_glsl(
            "ps_slime_underwater_scenery", "TideglassSlimeUnderwaterScenery",
            column_mask="water", clip_material=False, mask_slot=11)
    paired = {
        "TideglassSurfaceDetailCompute": "ps_surface_detail",
        "TideglassReflectionCompute": "ps_reflection_scenery",
        "TideglassSlimeReflectionCompute": "ps_slime_reflection",
    }
    wave_detail = "TideglassSurfaceMomentsCompute"
    if tideglass_020:
        paired[wave_detail] = "ps_surface_detail_moments"
    for name, export in paired.items():
        sources[name] = tideglass_glsl(export, name, output="pair", column_mask="water", clip_material=False)
    if tideglass_020:
        # The reviewed shader differentiates the view position split across
        # r1.xy and r0.w. Reconstruct the two samples in each screen quad so
        # the compute pass can write both maps without fragment derivatives.
        # Register allocation changes with unrelated material instructions.
        # Require the same packed inputs and paired destinations.
        derivatives = re.compile(
            r"    (?P<dx>r\d+)\.xy = dFdx\(r1\.xy\);\n    (?P=dx)\.z = dFdx\(r0\.w\);\n"
            r"    (?P<dy>r\d+)\.xy = dFdy\(r1\.xy\);\n    (?P=dy)\.z = dFdy\(r0\.w\);")
        source = sources[wave_detail]
        pairs = derivatives.findall(source)
        if len(pairs) != 1 or pairs[0][0] == pairs[0][1]:
            raise ValueError("Tideglass wave moment view derivative ABI changed")
        dx, dy = pairs[0]
        source = derivatives.sub(f"""    vec2 pixel = floor(gl_FragCoord.xy - vec2(0.5));
    vec2 quad = floor(pixel * 0.5) * 2.0;
    {dx}.xyz = momentView(vec2(quad.x + 1.0, pixel.y)) - momentView(vec2(quad.x, pixel.y));
    {dy}.xyz = momentView(vec2(pixel.x, quad.y + 1.0)) - momentView(vec2(pixel.x, quad.y));""", source)
        sources[wave_detail] = source.replace("void main()", """vec3 momentView(vec2 pixel)
{
    float depth = nativeLiquidDepth((pixel + 0.5) * regs.c[1].xy, 0.0).r;
    float z = regs.c[3].y / (depth - regs.c[3].x);
    vec2 uv = (pixel + 0.5 - regs.c[0].xy) / regs.c[0].zw;
    vec2 ndc = uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0);
    return vec3((ndc - regs.c[2].zw) / regs.c[2].xy, 1.0) * z;
}

void main()""", 1)
    refraction_scene = "TideglassRefractionSceneCompute"
    sources[refraction_scene] = tideglass_glsl("ps_underwater_scene", refraction_scene, output="pair",
                                             column_mask="water", clip_material=False)
    water_ground = ["TideglassWater", "TideglassUnderwater", "TideglassUnderwaterShared",
                    "TideglassUnderwaterFoam", "TideglassUnderwaterScenery", refraction_scene, *paired]
    if tideglass_020:
        water_ground += ["TideglassWaterFine", "TideglassWaterMoments", "TideglassWaterMomentsFine",
                         "TideglassSlime", "TideglassSlimeFine",
                         "TideglassSlimeUnderwaterScenery"]
    for name in water_ground:
        source = sources[name]
        samplers = ((7, "TideglassGround", "vec4(0.0, 0.0, sampleValue.b, 0.0)"),
                    (8, "TideglassShore", "vec4(12.0, 12.0, 0.0, 1.0)"))
        for slot, reader, outside in samplers:
            source, replacements = re.subn(rf"textureLod\(s{slot}, ", f"{reader}(", source)
            if replacements == 0:
                if name in ("TideglassWater", "TideglassWaterFine"):
                    raise ValueError(f"{name}: seabed sampler {slot} ABI changed")
                continue
            source = source.replace("void main()", f"""vec4 {reader}(vec2 uv, float lod)
{{
    vec2 at = uv + regs.c[94].xy;
    vec4 sampleValue = textureLod(s{slot}, clamp(at, vec2(0.0), vec2(1.0)), lod);
    bool within = regs.c[94].z > 0.5 && all(greaterThanEqual(at, vec2(0.0))) && all(lessThanEqual(at, vec2(1.0)));
    return within ? sampleValue : {outside};
}}

void main()""", 1)
        sources[name] = source

    if has_water_sky:
        name = "TideglassReflectionCompute"
        source = sources[name]
        if re.search(r"binding\s*=\s*5\b", source):
            raise ValueError(f"{name}: sampler 5 is occupied")
        source, reads = re.subn(r"regs\.c\[45\]", "nativeReflectionSkyLayout", source)
        if not reads:
            raise ValueError(f"{name}: reflected-fog register ABI changed")
        sources[name] = source.replace("void main()", """layout(set = 0, binding = 5) uniform sampler2D waterFogDepth;
vec4 nativeReflectionSkyLayout;
void main()""", 1).replace(
            "void main()\n{", """void main()
{
    nativeReflectionSkyLayout = regs.c[45];
    if (nativeReflectionSkyLayout.y > 0.0)
        nativeReflectionSkyLayout.y = clamp(texelFetch(waterFogDepth, ivec2(0), 0).r / 0.16, 0.0, 1.0);""", 1)
    for name in paired:
        reflection = name in ("TideglassReflectionCompute", "TideglassSlimeReflectionCompute")
        sources[name] = tideglass_compute_pair(sources[name], name, reflection=reflection,
                                               restrict_ripples=name != "TideglassReflectionCompute")
    sources[refraction_scene] = tideglass_compute_pair(sources[refraction_scene], refraction_scene, masked=False)
    for name, export in (("TideglassRefractionPullCompute", "ps_fill_pull"), ("TideglassRefractionPushCompute", "ps_fill_push")):
        source = tideglass_glsl(export, name, output="pair")
        sources[name] = tideglass_compute_pair(source, name, masked=False)

    ripple, replacements = re.subn(r"textureLod\(s2, ", "TideglassRippleGround(", sources["TideglassRipple"])
    if replacements != 1:
        raise ValueError("TideglassRipple: seabed sampler ABI changed")
    sources["TideglassRipple"] = ripple.replace("void main()", """vec4 TideglassRippleGround(vec2 uv, float lod)
{
    vec2 at = uv + regs.c[37].xy;
    if (regs.c[37].z < 0.5 || any(lessThan(at, vec2(0.0))) || any(greaterThan(at, vec2(1.0)))) return vec4(0.0);
    return textureLod(s2, at, lod);
}

void main()""", 1)
    for name, filename in (("TideglassSeabedVertex", "TideglassSeabed.vert"),
                           ("TideglassSeabedRaster", "TideglassSeabed.frag"),
                           ("TideglassSeabedPrepare", "TideglassSeabedPrepare.frag")):
        sources[name] = (native_shaders / filename).read_text(encoding="utf-8")
    for name, filename in (("TideglassMirrorPlane", "TideglassMirrorPlane.frag"),
                           ("TideglassMirrorVertex", "TideglassMirror.vert"), ("TideglassMirrorColour", "TideglassMirror.frag"),
                           ("TideglassCascadeVertex", "TideglassCascade.vert"), ("TideglassCascadeColour", "TideglassCascade.frag")):
        sources[name] = (native_shaders / filename).read_text(encoding="utf-8")
    sources["TideglassWakeMapCompute"] = tideglass_glsl("ps_wake_map", "TideglassWakeMapCompute", output="wake")
    sources["TideglassNoiseLattice"] = tideglass_glsl("ps_noise_lattice", "TideglassNoiseLattice", output=0)
    sources["TideglassFoamPoints"] = tideglass_glsl("ps_noise_lattice", "TideglassFoamPoints", output=1)
    for material in ("Cells", "Slope", "Noise", "Foam", "Flow"):
        name = "TideglassMagma" + material
        sources[name] = tideglass_glsl("ps_lava_bake_" + material.lower(), name, output=0)
    sources["TideglassMagma"] = tideglass_glsl("ps_lava", "TideglassMagma", output=0, column_mask="magma")
    magma = sources["TideglassMagma"]
    for stage, sample in ((6, "tideglassMagmaStir"), (7, "tideglassMagmaSeabed"), (8, "tideglassMagmaShore")):
        magma, reads = re.subn(rf"textureLod\(s{stage}, ", sample + "(", magma)
        if not reads:
            raise ValueError(f"TideglassMagma: sampler {stage} ABI changed")
    sources["TideglassMagma"] = magma.replace("void main()", """layout(set = 0, binding = 4) uniform sampler2D magmaPlane;
bool nativeMagmaPlane;

vec4 tideglassMagmaStir(vec2 uv, float lod)
{
    return nativeMagmaPlane ? textureLod(s6, uv, lod) : vec4(0.0);
}

bool tideglassMagmaHasGround(vec2 uv)
{
    return regs.c[94].z > 0.5 && all(greaterThanEqual(uv, vec2(0.0))) && all(lessThan(uv, vec2(1.0)));
}

vec4 tideglassMagmaSeabed(vec2 uv, float lod)
{
    uv += regs.c[94].xy;
    return tideglassMagmaHasGround(uv) ? textureLod(s7, uv, lod) : vec4(0.0);
}

vec4 tideglassMagmaShore(vec2 uv, float lod)
{
    uv += regs.c[94].xy;
    return tideglassMagmaHasGround(uv) ? textureLod(s8, uv, lod) : vec4(12.0);
}

void main()""", 1).replace("if (!(surface.y == 3.0 || surface.y == 5.0)) discard;", """if (!(surface.y == 3.0 || surface.y == 5.0)) discard;
    nativeMagmaPlane = false;
    if (regs.c[26].w > 0.0) {
        vec2 plane = texelFetch(magmaPlane, ivec2(0), 0).rg;
        vec2 ndc = gl_FragCoord.xy * regs.c[1].xy * vec2(2.0, -2.0) + vec2(-1.0, 1.0);
        vec2 ray = (ndc - regs.c[2].zw) / regs.c[2].xy;
        float viewZ = regs.c[3].y / (surface.x - regs.c[3].x);
        float z = dot(vec3(ray, 1.0), vec3(regs.c[4].z, regs.c[5].z, regs.c[6].z)) * viewZ + regs.c[7].z;
        nativeMagmaPlane = plane.y > 0.5 && abs(plane.x - z) <= 0.6;
    }""", 1)
    sources["TideglassMagmaPlane"] = sources["TideglassMirrorPlane"].replace(
        "#version 450", "#version 450\n#define TIDEGLASS_MAGMA_PLANE 1", 1)
    contact = tideglass_glsl("ps_contact", "TideglassMagmaContact", output=0)
    contact, reads = re.subn(r"textureLod\(s7, ", "tideglassMagmaGround(", contact)
    if not reads:
        raise ValueError("TideglassMagmaContact: seabed sampler ABI changed")
    sources["TideglassMagmaContact"] = contact.replace("void main()", """vec4 tideglassMagmaGround(vec2 uv, float lod)
{
    uv += regs.c[94].xy;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThanEqual(uv, vec2(1.0)))) return vec4(0.0);
    return textureLod(s7, uv, lod);
}

void main()""", 1)
    sources["TideglassMagmaContactSpread"] = tideglass_glsl("ps_contact_spread", "TideglassMagmaContactSpread", output=0)
    stir = tideglass_glsl("ps_lava_stir", "TideglassMagmaStir", output=0)
    stir, reads = re.subn(r"textureLod\(s0, ", "previousMagmaStir(", stir)
    if not reads:
        raise ValueError("TideglassMagmaStir: history sampler ABI changed")
    sources["TideglassMagmaStir"] = stir.replace("void main()", """layout(set = 0, binding = 3) uniform sampler2D previousPlane;
bool useMagmaHistory;

vec4 previousMagmaStir(vec2 uv, float lod)
{
    return useMagmaHistory ? textureLod(s0, uv, lod) : vec4(0.0);
}

void main()""", 1).replace("void main()\n{", """void main()
{
    vec2 level = texelFetch(s2, ivec2(0), 0).rg;
    if (level.y < 0.5) { oC0 = vec4(0.0); return; }
    vec2 prior = texelFetch(previousPlane, ivec2(0), 0).rg;
    useMagmaHistory = regs.c[2].z > 0.5 && prior.y > 0.5 && abs(prior.x - level.x) <= 0.6;""", 1)
    sources["TideglassMagmaHalo"] = tideglass_glsl("ps_lava_halo", "TideglassMagmaHalo", output=0, column_mask="magma", clip_material=False)
    sources["TideglassMagmaHaloColours"] = tideglass_glsl("ps_lava_halo", "TideglassMagmaHaloColours", output=1, column_mask="magma", clip_material=False)
    sources["TideglassMagmaGlow"] = tideglass_glsl("ps_lava_glow", "TideglassMagmaGlow", output=0, column_mask="magma", clip_material=False)
    sources["HeatShimmer"] = (native_shaders / "NativeHeatShimmer.frag").read_text(encoding="utf-8").replace(
        '#include "heat_shimmer.hlsli"', (shader_root / "heat_shimmer.hlsli").read_text(encoding="utf-8"))
    sources["WeatherLensVertex"] = (native_shaders / "WeatherLens.vert").read_text(encoding="utf-8")
    sources["StaticSunMapVertex"] = (native_shaders / "StaticSunMap.vert").read_text(encoding="utf-8")
    faces = (native_shaders / "PointShadowFaces.glsl").read_text(encoding="utf-8")
    faces = faces.replace('#include "point_shadow_taps.hlsli"', (shader_root / "point_shadow_taps.hlsli").read_text(encoding="utf-8"))
    for name, filename in (("PointShadowVertex", "PointShadow.vert"), ("PointLighting", "PointLighting.frag")):
        sources[name] = (native_shaders / filename).read_text(encoding="utf-8").replace('#include "PointShadowFaces.glsl"', faces)
    sources["PointTransmissionVertex"] = sources["PointShadowVertex"].replace("#version 450", "#version 450\n#define POINT_TRANSMISSION 1", 1)
    sources["PointShadow"] = (native_shaders / "PointTransmission.frag").read_text(encoding="utf-8")
    sources["PointTransmission"] = sources["PointShadow"].replace("#version 450", "#version 450\n#define POINT_TRANSMISSION 1", 1)
    sources["PointLighting"] = sources["PointLighting"].replace('#include "MaterialNormals.glsl"', material_normals)
    sources["PointLightingMaterial"] = sources["PointLighting"].replace("#version 450", "#version 450\n#define MATERIAL_REFLECTION 1", 1)
    for name in ("PointLighting", "PointLightingMaterial"):
        sources[name + "Flash"] = sources[name].replace("#version 450", "#version 450\n#define FLASH_SHADOWS 1", 1)
    fog_common = (native_shaders / "LocalFogCommon.glsl").read_text(encoding="utf-8")
    for name in ("LocalFog", "LocalFogComposite"):
        sources[name] = (native_shaders / (name + ".frag")).read_text(encoding="utf-8").replace(
            '#include "LocalFogCommon.glsl"', fog_common)
    for name in ("DiagnosticDepth", "NameMaskDebug", "WorldInspection"):
        sources[name] = (native_shaders / (name + ".frag")).read_text(encoding="utf-8")

    sources["WorldInspectionNormals"] = sources["WorldInspection"].replace(
        "#version 450", "#version 450\n#define INSPECT_NORMALS 1", 1).replace(
        '#include "MaterialNormals.glsl"', material_normals)

    lines = ["// Generated by build_vulkan_effects.py. Do not edit.", ""]
    if tideglass_020:
        lines.extend(("#define NORTHLIGHT_TIDEGLASS_020 1", ""))
    if has_water_sky:
        lines.extend(("#define NORTHLIGHT_TIDEGLASS_SKY_GRADIENT 1", ""))
    with tempfile.TemporaryDirectory(dir=args.output.parent) as scratch:
        scratch = Path(scratch)
        vbao = vbao_sources(shader_root)
        sources.update(vbao)
        if tideglass_020:
            sources["TideglassShoreSwash"] = shore_swash_source(tideglass, scratch)
        for name, source in sources.items():
            stage = ".comp" if name.endswith("Compute") else ".vert" if name.endswith("Vertex") else ".frag"
            glsl = scratch / (name + stage)
            spirv = scratch / (name + ".spv")
            glsl.write_text(source, encoding="utf-8")
            is_hlsl = name in vbao or name == "TideglassShoreSwash"
            hlsl = ["-D", "--hlsl-dx9-compatible", "-e", "main"] if is_hlsl else []
            subprocess.run([
                str(args.glslang), "-V", "-Os", "--target-env", "vulkan1.0", "--spirv-val",
                *hlsl, "-I" + str(shader_root), str(glsl), "-o", str(spirv),
            ], check=True)
            code = spirv.read_bytes()
            if len(code) % 4 or code[:4] != b"\x03\x02\x23\x07":
                raise ValueError(f"{name}: invalid SPIR-V output")
            words = [f"0x{int.from_bytes(code[i:i + 4], 'little'):08X}" for i in range(0, len(code), 4)]
            lines.append(f"static const uint32_t k{name}[] = {{")
            for i in range(0, len(words), 8):
                lines.append("    " + ", ".join(words[i:i + 8]) + ",")
            lines.extend(("};", ""))
    source = "\n".join(lines)
    signature = hashlib.sha256(source.encode("ascii")).hexdigest()
    args.output.write_text(f'{source}\nstatic constexpr char kNativePipelineSignature[] = "{signature}";\n',
                           encoding="ascii", newline="\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--wowdecomp", type=Path, required=True)
    parser.add_argument("--bytecode", type=Path, required=True)
    parser.add_argument("--glslang", type=Path, required=True)
    parser.add_argument("--tideglass", type=Path, help="reviewed Tideglass shader export")
    parser.add_argument("--output", type=Path, required=True)
    build(parser.parse_args())
