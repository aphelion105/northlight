"""Offscreen Vulkan GPU checks for the Fog and atmosphere slice: spell fog folded into stock translucent shaders."""
import os
import subprocess
from pathlib import Path

import northlight_paths as fp
import build_vulkan_layer as layer


def _fnv1a64(code):
    checksum = 14695981039346656037
    for byte in code:
        checksum = ((checksum ^ byte) * 1099511628211) & 0xffffffffffffffff
    return checksum


def _near(a, b):
    # The fog atlas reprojects its history on a second recording; half-float rounding moves a level by at most one.
    return len(a) == len(b) and all(abs(x - y) <= 1 for x, y in zip(a, b))


def _frames_near(a, b):
    return all(_near(p, q) for row, control in zip(a, b) for p, q in zip(row, control))


def check_spell_fog_gpu(out, shaders, fog_frame, width, height):
    """The layer rewrites the stock fragment module of every admitted translucent pipeline (SpellFogDonor's nlFogSpell is
    imported into a copy of it), draws it with the frame's published medium, and keeps the stock pipeline otherwise."""
    W, H = width, height
    tool = layer.glslang(None)
    # A particle vertex shader and a stock-shaped Combiners_Mod pixel shader. The manifest names them CDiffuse_T1:0 and
    # Combiners_Mod:0, so the layer classes the pipeline as a particle and keeps the pixel module's SPIR-V.
    for name, source in (('spell_fog_consumer.vert.spv', 'vklayer_spell_fog_consumer.vert'),
                         ('SpellFogStockFallback.spv', 'vklayer_spell_stock_fixture.glsl')):
        subprocess.run([str(tool), '-V', '-S', 'frag' if name.endswith('Fallback.spv') else 'vert', '--target-env', 'vulkan1.2', '--spirv-val', '-o', str(shaders / name),
                        str(fp.TESTS / source)], check=True, capture_output=True)
    installed = shaders / 'SpellFogInstalledStock.spv'
    installed.unlink(missing_ok=True)
    if original_fragment := os.environ.get('NORTHLIGHT_TEST_STOCK_SPELL_FRAGMENT'):
        stock_code = Path(original_fragment).read_bytes()
        stock_hash = _fnv1a64(stock_code)
        assert stock_hash == 0xc9cc426dc6d7b5eb, f'unverified stock spell fragment {stock_hash:016x}'
        installed.write_bytes(stock_code)

    # The owning primary publishes the medium; the recorded secondary leased a slot before it. The next recording reuses
    # the lease without a compatible resume and must read zeros.
    options = dict(fogterrain=0, fognoise=0)
    before_lease, _ = fog_frame('level', spell_fog='consumer-layer', **options)
    before_lease_bytes = (out / 'frame-mode3.bgra').read_bytes()
    leased, lease_log = fog_frame('level', spell_fog='consumer-layer-reuse', spell_fog_layer=True, **options)
    assert 'SPELLFOG stock additive pipeline matched' in lease_log and 'SPELLFOG rewrite refused' not in lease_log, lease_log[-2400:]
    assert 'SPELLFOG fixture additive lease bound slot=0' in lease_log
    assert 'SPELLFOG medium published' in lease_log and 'no compatible LOAD render pass' in lease_log, lease_log[-2800:]
    assert _near((out / 'frame-mode3.bgra.neutral').read_bytes(), before_lease_bytes), 'a reused lease kept the prior medium'
    assert leased[H*3//4][W//4][2] < before_lease[H*3//4][W//4][2], 'the folded draw did not sample its current lease'
    assert _near(leased[H//2][W//2], before_lease[H//2][W//2]), 'the folded draw crossed earlier opaque depth'
    assert _near(leased[H//2][3*W//16], before_lease[H//2][3*W//16]), 'the folded draw crossed the later opaque colour'
    assert _near(leased[H//4][W//4], before_lease[H//4][W//4]), 'the folded draw changed the stock alpha test'
    assert all(a[3] == b[3] for row, control in zip(leased, before_lease) for a, b in zip(row, control))
    simultaneous, log = fog_frame('level', spell_fog='consumer-layer-simultaneous', spell_fog_layer=True, **options)
    assert _frames_near(simultaneous, before_lease) and 'SPELLFOG fixture additive lease bound' not in log
    assert 'SPELLFOG early curve recorded' not in log
    # SpellLayerClasses applies live: with the additive class off the stock pipeline stays bound.
    off, log = fog_frame('level', spell_fog='consumer-layer-reuse', spell_fog_layer=True, spell_classes=2, **options)
    assert _frames_near(off, before_lease) and 'SPELLFOG fixture additive lease bound' not in log, log[-2400:]
    print('SpellFog layer: the rewritten stock module sampled the published lease; reuse, simultaneous recording and '
          'a disabled class kept the stock output')

    for blend in (2, 4, 5):
        controls = dict(options, spell_fog_blend=blend)
        unshaded, _ = fog_frame('level', spell_fog='consumer-layer', **controls)
        stock_bytes = (out / 'frame-mode3.bgra').read_bytes()
        shaded, log = fog_frame('level', spell_fog='consumer-layer-reuse', spell_fog_layer=True, **controls)
        assert f'SPELLFOG stock draw leased blend={blend}' in log and 'SPELLFOG medium published' in log, log[-2400:]
        assert _near((out / 'frame-mode3.bgra.neutral').read_bytes(), stock_bytes), blend
        assert shaded[H*3//4][W//4][:3] != unshaded[H*3//4][W//4][:3], blend
        assert _near(shaded[H//2][W//2], unshaded[H//2][W//2]) and _near(shaded[H//2][3*W//16], unshaded[H//2][3*W//16]), blend
        assert all(a[3] == b[3] for row, control in zip(shaded, unshaded) for a, b in zip(row, control)), blend
    print('SpellFog layer: alpha, modulate and double modulate preserve alpha, depth and stock fallback')
