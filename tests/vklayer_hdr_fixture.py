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
        (stock / 'stock_hdr_resolve.frag', 'stock_hdr_resolve.frag.spv'),
        (stock / 'stock_hdr_output.frag', 'stock_hdr_output.frag.spv'),
        (native / 'HdrInterfaceTransmission.frag', 'hdr_transmission.frag.spv'),
        (native / 'HdrInterfaceComposite.frag', 'hdr_composite.frag.spv'),
        (native / 'HdrLegacyTranslucency.frag', 'hdr_legacy.frag.spv'),
        (native / 'HdrLegacyEmission.frag', 'hdr_legacy_emission.frag.spv'),
        (repo / 'tests/vklayer_hdr_layer.frag', 'hdr_layer.frag.spv'),
    )
    common = [str(tool), '-I' + str(repo / 'shaders'), '-I' + str(native), '-V', '--target-env', 'vulkan1.2', '--spirv-val', '-Os']
    for source, binary in glsl:
        subprocess.run([*common, '-o', str(output / binary), str(source)], check=True)
    subprocess.run([*common, '-DPREPARE_LEGACY_LAYER=1', '-o', str(output / 'hdr_legacy_prepare.frag.spv'),
                    str(native / 'HdrLegacyTranslucency.frag')], check=True)

    effects = (repo / 'shaders/hdr_effects.hlsl').read_text(encoding='utf-8')
    effects = effects.replace('#include "hdr_output.hlsli"', (repo / 'shaders/hdr_output.hlsli').read_text(encoding='utf-8'))
    decode = (repo / 'shaders/world_effects_transfer.hlsl').read_text(encoding='utf-8')
    bindings = '''
[[vk::binding(0,0)]] sampler2D HdrScene;
[[vk::binding(1,0)]] sampler2D HdrAux;
[[vk::binding(2,0)]] sampler2D HdrExtra;
[[vk::binding(16,0)]] cbuffer Constants {
    float4 HdrColor : packoffset(c0);
    float4 HdrGrade : packoffset(c1);
    float4 HdrParams : packoffset(c2);
    float4 HdrAdaptation : packoffset(c3);
    float4 HdrLegacyTexel : packoffset(c7);
};
'''
    bloom = (repo / 'shaders/wide_bloom.hlsl').read_text(encoding='utf-8')
    fragments = (
        ('hdr_decode.frag.spv', 'HdrDecodeWorld', decode, 'float4 HdrDecodeWorld(', 'float4 HdrCopy('),
        ('hdr_grade.frag.spv', 'HdrWorldLinearOnly', decode + bloom[bloom.index('float4 hdrWideGradient('):], 'struct HdrPresentationOutput ', 'float4 HdrLegacyEncode('),
    )
    for binary, entry, helpers, start, end in fragments:
        wrapper = f'float4 main([[vk::location(0)]] float2 uv : TEXCOORD0) : SV_Target0 {{ return {entry}(uv); }}'
        source = bindings + helpers + effects[effects.index(start):effects.index(end)] + wrapper
        subprocess.run([*common, '--stdin', '-D', '-S', 'frag', '-e', 'main', '--hlsl-dx9-compatible',
                        '-o', str(output / binary)], input=source, text=True, check=True)


def decode(value):
    value /= 255
    return value / 12.92 if value < .04045 else ((value + .055) / 1.055)**2.4


def half_overlay(world, ink, white):
    """The game blends half-opacity artwork against the encoded world at UI white."""
    def blend(value):
        linear = value / white
        encoded = linear * 12.92 if linear < .0031308 else 1.055 * linear**(1/2.4) - .055
        return white * decode(255 * (encoded + ink) / 2)

    return tuple(map(blend, world))


def check_hdr_fixture(read_frame, width, height):
    """read_frame returns (unchanged BGRA capture, RGBA FP16 presentation) as bytes."""
    points = {'world': (15*width//16, height//2), 'emissive': (width//2, 3*height//4),
              'opaque_ui': (3*width//40, height//2), 'half_ui': (width//2, height//2),
              'dark_panel': (7*width//20, height//2)}

    def at(data, x, y):
        return struct.unpack_from('<4e', data, 8*(y*width+x))

    def close(actual, expected, tolerance=.008):
        return all(abs(a-e) <= tolerance for a, e in zip(actual, expected))

    stock, base_frame = read_frame('base')
    world_stock, world_frame = read_frame('world')
    ui_stock, ui_frame = read_frame('ui')
    assert len(stock) == width*height*4 and stock == world_stock == ui_stock, 'HDR changed the captured stock image'
    values = {}
    x, y = points['world']
    blue, green, red, alpha = stock[4*(y*width+x):4*(y*width+x)+4]
    linear = tuple(decode(c) for c in (red, green, blue))
    assert 0 < red < green < blue < 255, 'missing colored stock BGRA source'
    for profile, frame, paper_white, ui_white in (('base', base_frame, 2, 1), ('world', world_frame, 3, 1),
                                                   ('ui', ui_frame, 2, 2)):
        assert len(frame) == width*height*8
        pixels = {name: at(frame, *xy) for name, xy in points.items()}
        assert close(pixels['world'], (*(c*paper_white for c in linear), 1)), (profile, pixels)
        expected_emission = tuple(paper_white*(c+e) for c, e in zip(linear, (1.8, .55, .22)))
        span = 1000 / 80 - paper_white
        peak = max(expected_emission)
        shoulder = paper_white + span * (1 - math.exp(-(peak-paper_white)/span))
        expected_emission = tuple(c * shoulder/peak for c in expected_emission)
        assert paper_white < pixels['emissive'][0] < peak, (profile, pixels)
        assert close(pixels['emissive'], (*expected_emission, 1)), (profile, pixels)
        assert close(pixels['opaque_ui'], (ui_white, ui_white, ui_white, 1)), (profile, pixels)
        for key, ink in (('half_ui', 1), ('dark_panel', 0)):
            expected = half_overlay(expected_emission, ink, ui_white)
            assert close(pixels[key], (*expected, 1), .035), (profile, pixels, key, expected)
        assert close(at(frame, 41*width//64, y), (0, 0, 0, 1)), profile
        tint = at(frame, 45*width//64, y)
        assert tint[0] == tint[2] == 0 and tint[1] >= ui_white - .002 and tint[3] == 1, (profile, tint)
        values[profile] = pixels
    assert values['base']['opaque_ui'] == values['world']['opaque_ui'], values
    assert values['base']['emissive'] == values['ui']['emissive'], values
    # The legacy-layer shader receives encoded FP16 data. The same test pattern
    # supplies known values above one, with a 50% darkening draw over all of it.
    legacy_stock, legacy = read_frame('legacy')
    assert legacy_stock == stock and len(legacy) == width*height*8
    for key, extra in (('world', (0, 0, 0)), ('emissive', (1.8, .55, .22))):
        expected = tuple((c+e)*.5 for c, e in zip(linear, extra))
        observed = at(legacy, *points[key])
        assert close(observed, (*expected, alpha/255)), (key, observed, expected)
    assert close(at(legacy, 7*width//20, height//2), (0, 0, 0, alpha/255))
    assert close(at(legacy, 3*width//20, height//2), (2, 1, 1, alpha/255))
    core = at(legacy, 4*width//5, height//2)
    assert close(core, (*[c*.5+e for c,e in zip(linear, (1.5, .5, .1))], alpha/255)), core

    # Exercise the native split shader, both attachment blends and the final
    # resolve together. A 3x-white light over white must produce 4x.
    mrt_stock, mrt = read_frame('legacy-emission')
    assert mrt_stock == stock and len(mrt) == width * height * 8

    def lit(scale):
        return tuple(1.055 * (decode(255 * c * scale) + 3 * scale)**(1 / 2.4) - .055
                     for c in (3, 1, .25))

    for column, rgb in enumerate((lit(1), lit(1), lit(.5), (.5, .5, .5), (3, 1, .25))):
        observed = at(mrt, (2 * column + 1) * width // 10, height // 2)
        assert close(observed, (*rgb, .375)), (column, observed, rgb)

    print(f'Stock BGRA to HDR FP16 composition (80 nits per 1.0): {values}')
    return values


def check_stock_hdr(read_frame, width, height):
    """Run the layer's real SDR proxy round trip and UI selection shaders offscreen."""
    frames = [read_frame('stock-' + name) for name in ('resolve', 'world', 'menu')]
    stock = frames[0][0]
    assert len(stock) == width*height*4
    assert all(src == stock and len(frame) == width*height*8 for src, frame in frames)
    resolve, world, menu = (frame for _, frame in frames)
    background = (15*width//16, height//2)
    emitter = (width//2, 3*height//4)
    overlay = (width//2, height//2)
    panel = (7*width//20, height//2)

    def at(frame, point):
        x, y = point
        return struct.unpack_from('<4e', frame, 8*(y*width+x))

    def expect(frame, point, rgb, alpha, tolerance=.009):
        pixel = at(frame, point)
        assert all(abs(a-e) < tolerance for a, e in zip(pixel, rgb)), (point, pixel, rgb)
        assert abs(pixel[3]-alpha) < .001, (point, pixel, alpha)

    b, g, r, a = stock[:4]
    base = tuple(map(decode, (r, g, b)))
    bright = tuple(c+add for c, add in zip(base, (1.8, .55, .22)))
    expect(resolve, background, base, a/255)
    expect(resolve, (3*width//20, height//2), (base[0]+2, base[1], base[2]), a/255)
    expect(resolve, (width//4, height//2), (base[0]+3, base[1], base[2]), a/255)
    expect(resolve, emitter, bright, a/255)
    dark = decode(102)
    expect(resolve, overlay, (bright[0]*dark, dark, dark), .6)
    # The unmasked emitter still has headroom, but opaque white text must
    # never acquire that excess. A half-covered stroke retains half of it.
    expect(resolve, panel, (1, 1, 1), .6)
    expect(resolve, (13*width//20, height//2), tuple(1 + .5*(max(c-1, 0)+e) for c,e in zip(bright,(2,0,0))), .6)

    # Unchanged proxy pixels select the graded world, including the highlight shoulder.
    peak = 2*max(bright)
    span = 1000/80 - 2
    mapped = 2 + span * (1-math.exp(-(peak-2)/span))
    expect(world, background, tuple(2*c for c in base), a/255)
    graded = tuple(2*c*mapped/peak for c in bright)
    expect(world, emitter, graded, a/255)
    # Stock estimates coverage from quantized RGB changes. Its framebuffer
    # alpha is independent and keeps the original destination blend.
    expect(world, panel, half_overlay(graded, 0, 2.5), round(a*.5)/255, .025)
    # A changed HUD pixel uses UI white even over the emitter. Without a world,
    # the whole proxy must follow UI white, including pixels equal to the reference.
    for frame in (world, menu):
        expect(frame, overlay, tuple(2.5*decode(c) for c in (255, 51, 153)), .6)
    for point in (background, emitter):
        expect(menu, point, tuple(2.5*c for c in base), a/255)
    def pq10(sc_rgb):
        r, g, b = sc_rgb[:3]
        matrix = ((.627404, .329283, .043313), (.069097, .919541, .011362), (.016391, .088014, .895595))
        luminance = [max(0., min(1., (r*x + g*y + b*z)*80/10000)) for x, y, z in matrix]
        lms = [value**(2610/16384) for value in luminance]
        return [1023*((3424/4096 + (2413/128)*v)/(1 + (2392/128)*v))**(2523/32) for v in lms]

    for mode, reference in (('world', world), ('menu', menu)):
        src, packed = read_frame('stock-' + mode + '-pq')
        assert src == stock and len(packed) == width*height*4
        for point in (background, emitter, overlay, panel, (7, 7), (8, 7), (15, 7), (16, 7), (8, 8)):
            x, y = point
            bits, = struct.unpack_from('<I', packed, 4*(y*width+x))
            assert bits >> 30 == 3
            channels = [(bits >> shift) & 1023 for shift in (0, 10, 20)]
            calibration = y < 8 and x < 16
            expected = pq10((1. if x < 8 else 12.5,)*3 if calibration else at(reference, point))
            if calibration:
                assert channels[0] == channels[1] == channels[2], (mode, point, channels)
            assert all(abs(a-e) <= 1.15 for a, e in zip(channels, expected)), (mode, point, channels, expected)
    print(f'Stock HDR emitter round trip {at(resolve, emitter)}, attenuated {at(resolve, overlay)}, graded {at(world, emitter)}')
