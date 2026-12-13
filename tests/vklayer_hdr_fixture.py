"""Compile the shared HDR transforms and check an offscreen stock-style presentation."""

import math
import struct
import subprocess


def compile_hdr_fixture(tool, repo, output):
    stock = repo / 'src/vklayer'
    native = repo / 'scripts/integrations/wowdecomp/shaders'
    glsl = (
        (stock / 'effect.vert', 'hdr_fullscreen.vert.spv'),
        (stock / 'effect_copy.frag', 'hdr_copy.frag.spv'),
        (native / 'HdrInterfaceTransmission.frag', 'hdr_transmission.frag.spv'),
        (native / 'HdrInterfaceComposite.frag', 'hdr_composite.frag.spv'),
    )
    common = [str(tool), '-I' + str(repo / 'shaders'), '-V', '--target-env', 'vulkan1.2', '--spirv-val', '-Os']
    for source, binary in glsl:
        subprocess.run([*common, '-o', str(output / binary), str(source)], check=True)

    effects = (repo / 'shaders/hdr_effects.hlsl').read_text(encoding='utf-8')
    decode = (repo / 'shaders/world_effects_transfer.hlsl').read_text(encoding='utf-8')
    bindings = '''
[[vk::binding(0,0)]] sampler2D HdrScene;
[[vk::binding(1,0)]] sampler2D HdrAux;
[[vk::binding(2,0)]] sampler2D HdrExtra;
[[vk::binding(16,0)]] cbuffer Constants {
    float4 HdrColor : packoffset(c0);
    float4 HdrGrade : packoffset(c1);
    float4 HdrParams : packoffset(c2);
    float4 HdrLegacyTexel : packoffset(c7);
};
'''
    bloom = (repo / 'shaders/wide_bloom.hlsl').read_text(encoding='utf-8')
    fragments = (
        ('hdr_decode.frag.spv', 'HdrDecodeWorld', decode, 'float4 HdrDecodeWorld(', 'float4 HdrCopy('),
        ('hdr_grade.frag.spv', 'HdrWorldLinearOnly', decode + bloom[bloom.index('float3 hdrWideHalo('):], 'struct HdrPresentationOutput ', 'float4 HdrLegacyEncode('),
    )
    for binary, entry, helpers, start, end in fragments:
        wrapper = f'float4 main([[vk::location(0)]] float2 uv : TEXCOORD0) : SV_Target0 {{ return {entry}(uv); }}'
        source = bindings + helpers + effects[effects.index(start):effects.index(end)] + wrapper
        subprocess.run([*common, '--stdin', '-D', '-S', 'frag', '-e', 'main', '--hlsl-dx9-compatible',
                        '-o', str(output / binary)], input=source, text=True, check=True)


def check_hdr_fixture(read_frame, width, height):
    """read_frame returns (unchanged BGRA capture, RGBA FP16 presentation) as bytes."""
    points = {'world': (15*width//16, height//2), 'emissive': (width//2, 3*height//4),
              'opaque_ui': (3*width//40, height//2), 'half_ui': (width//2, height//2)}

    def at(data, x, y):
        return struct.unpack_from('<4e', data, 8*(y*width+x))

    def decode(value):
        value /= 255
        return value / 12.92 if value < .04045 else ((value + .055) / 1.055)**2.4

    def close(actual, expected, tolerance=.008):
        return all(abs(a-e) <= tolerance for a, e in zip(actual, expected))

    stock, base_frame = read_frame('base')
    world_stock, world_frame = read_frame('world')
    ui_stock, ui_frame = read_frame('ui')
    assert len(stock) == width*height*4 and stock == world_stock == ui_stock, 'HDR changed the captured stock image'
    values = {}
    for profile, frame, paper_white, ui_white in (('base', base_frame, 2, 1), ('world', world_frame, 3, 1),
                                                   ('ui', ui_frame, 2, 2)):
        assert len(frame) == width*height*8
        pixels = {name: at(frame, *xy) for name, xy in points.items()}
        x, y = points['world']
        blue, green, red, _ = stock[4*(y*width+x):4*(y*width+x)+4]
        linear = tuple(decode(c) for c in (red, green, blue))
        assert 0 < red < green < blue < 255, 'missing colored stock BGRA source'
        assert close(pixels['world'], (*(c*paper_white for c in linear), 1)), (profile, pixels)
        expected_emission = tuple(paper_white*(c+e) for c, e in zip(linear, (1.8, .55, .22)))
        span = 1000 / 80 - paper_white
        peak = max(expected_emission)
        shoulder = paper_white + span * (1 - math.exp(-(peak-paper_white)/span))
        expected_emission = tuple(c * shoulder/peak for c in expected_emission)
        assert paper_white < pixels['emissive'][0] < peak, (profile, pixels)
        assert close(pixels['emissive'], (*expected_emission, 1)), (profile, pixels)
        assert close(pixels['opaque_ui'], (ui_white, ui_white, ui_white, 1)), (profile, pixels)
        assert close(pixels['half_ui'], (*((c+ui_white)*.5 for c in expected_emission), 1), .025), (profile, pixels)
        values[profile] = pixels
    assert values['base']['opaque_ui'] == values['world']['opaque_ui'], values
    assert values['base']['emissive'] == values['ui']['emissive'], values
    print(f'Stock BGRA to HDR FP16 composition (80 nits per 1.0): {values}')
    return values
