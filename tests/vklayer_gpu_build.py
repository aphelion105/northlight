"""Compile the Vulkan layer and synthetic scene once per test run."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer  # noqa: E402
from vklayer_fixture_files import BOUNDARY_MANIFEST, scene_command  # noqa: E402

out = fp.output_dir()
layer_dir = out / 'layer'
production = layer.object_commands(layer_dir)
for name in ('directional_shadow', 'directional_UnifiedDirectionalShadow', 'directional_DirectionalShadow',
             'directional_HardDirectionalShadow', 'directional_ActorShadow', 'directional_ActorShadowUniform',
             'directional_ActorTiles', 'directional_ActorTilesWide', 'directional_DirectionalShadowTransitionCurrent',
             'directional_DirectionalShadowTransitionPrevious',
             'stock_terrain_weatherRainNoShadow_frag', 'stock_terrain_weatherSnowNoShadow_frag',
             'stock_terrain_weatherAutoNoShadow_frag'):
    assert (layer_dir / 'generated' / (name + '.h')).is_file(), f'build_vulkan_layer.py did not emit {name}.h'
# The fixture build also reads the NORTHLIGHT_TEST_* knobs, including the settings root.
fixture_dir = out / 'haze-layer'
fixture = layer.object_commands(
    fixture_dir, cxx_flags=('-DNORTHLIGHT_VKLAYER_GPU_FIXTURE', '-I', str(fp.TESTS)),
    generated_dir=layer_dir / 'generated', shared_obj_dir=layer_dir / 'obj', opt_level='-O0')
# Start both large translation units first. Each support object has one producer,
# and neither link runs until all its inputs have been published.
compiles = {}
for cmd, obj, needed in [production[0], *fixture, *production[1:]]:
    if needed:
        existing = compiles.setdefault(obj, cmd)
        if existing != cmd:
            raise ValueError(f'Conflicting build flags for {obj}')

exe = out / 'vklayer-gpu.exe'

# The mask quads' shaders, and a manifest that names the liquid pixel shader like the client's psLiquid.
shaders = out / 'vklayer-shaders'
shaders.mkdir(exist_ok=True)
_glslang = str(layer.glslang(None))
_setup_commands = [
    (scene_command(fp, layer.headers(None), exe), fp.zig_env(), False),
    *[([_glslang, '-V', '--target-env', 'vulkan1.2', '-o', str(shaders / name), str(fp.TESTS / source)], None, True)
      for source, name in (('vklayer_quad.vert', 'quad.vert.spv'), ('vklayer_quad.frag', 'quad.frag.spv'),
                           ('vklayer_actor.frag', 'actor.frag.spv'),
                           ('vklayer_hdr_surface.frag', 'hdr-surface.frag.spv'),
                           ('vklayer_hdr_material.vert', 'hdr-material.vert.spv'),
                           ('vklayer_reflection_water.vert', 'reflection_water.vert.spv'),
                           ('vklayer_liquid.frag', 'liquid.frag.spv'))],
    ([_glslang, '-V', '--target-env', 'vulkan1.2', '-DSELF_LIT=1',
      '-o', str(shaders / 'hdr-self.vert.spv'), str(fp.TESTS / 'vklayer_hdr_material.vert')], None, True),
    ([_glslang, '-V', '--target-env', 'vulkan1.2', '-DCOVER=1',
      '-o', str(shaders / 'hdr-cover.vert.spv'), str(fp.TESTS / 'vklayer_hdr_material.vert')], None, True),
    ([_glslang, '-V', '--target-env', 'vulkan1.2', '-DNORTHLIGHT_TEST_RESTART=1',
      '-o', str(shaders / 'restart.vert.spv'), str(fp.TESTS / 'vklayer_quad.vert')], None, True),
    *[([_glslang, '-V', '--target-env', 'vulkan1.2', f'-DBOUNDARY_DEPTH={depth}',
        '-o', str(shaders / f'{name}.vert.spv'), str(fp.TESTS / 'vklayer_quad.vert')], None, True)
      for name, depth in (('boundary-ui', '0.25'), ('boundary-world', '0.75'))],
    # Give models and ripples distinct SPIR-V identities while retaining the quad's geometry.
    ([_glslang, '-V', '-g', '--target-env', 'vulkan1.1', '-o', str(shaders / 'ripples.vert.spv'),
      str(fp.TESTS / 'vklayer_quad.vert')], None, True),
    ([_glslang, '-V', '-g', '--target-env', 'vulkan1.2', '-o', str(shaders / 'model.vert.spv'),
      str(fp.TESTS / 'vklayer_quad.vert')], None, True),
    ([_glslang, '-V', '-g', '--target-env', 'vulkan1.2', '-o', str(shaders / 'detail.frag.spv'),
      str(fp.TESTS / 'vklayer_quad.frag')], None, True),
    ([_glslang, '-V', '--target-env', 'vulkan1.2', '-DNORTHLIGHT_TEST_SURFACE=1',
      '-o', str(shaders / 'liquid_surface.frag.spv'), str(fp.TESTS / 'vklayer_liquid.frag')], None, True),
    *[([_glslang, '-V', '--target-env', 'vulkan1.2', '-DNORTHLIGHT_TEST_MAGMA=1',
        '-o', str(shaders / name), str(fp.TESTS / source)], None, True)
      for source, name in (('vklayer_quad.vert', 'magma.vert.spv'), ('vklayer_liquid.frag', 'magma.frag.spv'))],
    ([_glslang, '-V', '-g', '--target-env', 'vulkan1.2', '-o', str(shaders / 'magma_pool.vert.spv'),
      str(fp.TESTS / 'vklayer_reflection_water.vert')], None, True),
    *[([_glslang, '-V', '--target-env', 'vulkan1.0', '-DNORTHLIGHT_TEST_INDIRECT_ACTOR=1',
        '-o', str(shaders / name), str(fp.TESTS / source)], None, True)
      for source, name in (('vklayer_quad.vert', 'indirect.vert.spv'), ('vklayer_actor.frag', 'indirect.frag.spv'))],
    ([_glslang, '-V', '--target-env', 'vulkan1.0', '-DNORTHLIGHT_TEST_INDIRECT_ACTOR=1',
      '-DNORTHLIGHT_TEST_SHADOW_ACTOR=1', '-o', str(shaders / 'actor-shadow.vert.spv'),
      str(fp.TESTS / 'vklayer_quad.vert')], None, True),
    ([_glslang, '-V', '-g', '--target-env', 'vulkan1.2', '-o', str(shaders / 'shore_terrain.vert.spv'),
      str(fp.TESTS / 'vklayer_shore_world.vert')], None, True),
    ([_glslang, '-V', '--target-env', 'vulkan1.1', '-o', str(shaders / 'shore_world.vert.spv'),
      str(fp.TESTS / 'vklayer_shore_world.vert')], None, True),
    ([_glslang, '-V', '--target-env', 'vulkan1.0', '-o', str(shaders / 'shore_actor.vert.spv'),
      str(fp.TESTS / 'vklayer_shore_world.vert')], None, True),
]
with ThreadPoolExecutor(max_workers=min(len(compiles) + len(_setup_commands), os.cpu_count() or 4)) as pool:
    builds = [pool.submit(fp.build_fixture, cmd) for cmd in compiles.values()]
    setup = [pool.submit(subprocess.run, cmd, env=env, check=True, capture_output=quiet)
             for cmd, env, quiet in _setup_commands]
    for future in builds:
        future.result()
    links = [pool.submit(layer.link_layer, folder, tasks, fp.zig_env())
             for folder, tasks in ((layer_dir, production), (fixture_dir, fixture))]
    for future in setup + links:
        future.result()
(shaders / 'manifest.txt').write_text(BOUNDARY_MANIFEST +
                                      'record 0123456789abcdef0123456789abcdef pixel ps_3_0 liquid.frag.spv\n'
                                      'name psLiquidWater:0\n'
                                      'record 123456789abcdef0123456789abcdef0 pixel ps_3_0 liquid_surface.frag.spv\n'
                                      'name psLiquidWater:0\n'
                                      'record 23456789abcdef0123456789abcdef01 vertex vs_3_0 magma.vert.spv\n'
                                      'name vsLiquidMagma:0\n'
                                      'record 2456789abcdef0123456789abcdef012 vertex vs_3_0 magma_pool.vert.spv\n'
                                      'name vsLiquidMagma:0\n'
                                      'record 3456789abcdef0123456789abcdef012 pixel ps_3_0 magma.frag.spv\n'
                                      'name psLiquidMagma:0\n'
                                      'record 11223344556677889900aabbccddeeff pixel ps_3_0 detail.frag.spv\n'
                                      'name DetailDoodad:3\n'
                                      'record 00112233445566778899aabbccddeeff vertex vs_3_0 model.vert.spv\n'
                                      'name Diffuse_T1:0\n'
                                      'record 312233445566778899aabbccddeeff00 vertex vs_3_0 ripples.vert.spv\n'
                                      'name WaterRipples:0\n'
                                      'record 112233445566778899aabbccddeeff00 vertex vs_3_0 indirect.vert.spv\n'
                                      'name Diffuse_T1:1\n'
                                      'record 112233445566778899aabbccddeeff01 vertex vs_3_0 actor-shadow.vert.spv\n'
                                      'name Diffuse_T1:2\n'
                                      'record 2233445566778899aabbccddeeff0011 pixel ps_3_0 indirect.frag.spv\n'
                                      'name Combiners_Mod:0\n'
                                      # The SpellFog layer cases: a stock particle vertex shader and the stock-shaped pixel shaders
                                      # (files written by check_spell_fog_gpu; a record whose file is missing is skipped).
                                      'record 445566778899aabbccddeeff00112233 vertex vs_3_0 spell_fog_consumer.vert.spv\n'
                                      'name CDiffuse_T1:0\n'
                                      'record 5566778899aabbccddeeff0011223344 pixel ps_3_0 SpellFogStockFallback.spv\n'
                                      'name Combiners_Mod:0\n'
                                      'record 66778899aabbccddeeff001122334455 pixel ps_3_0 SpellFogInstalledStock.spv\n'
                                      'name Combiners_Mod:0\n'
                                      'record 778899aabbccddeeff00112233445566 vertex vs_3_0 shore_terrain.vert.spv\n'
                                      'name Terrain:0\n'
                                      'record 8899aabbccddeeff0011223344556677 vertex vs_3_0 shore_actor.vert.spv\n'
                                      'name Diffuse_T1:3\n', encoding='ascii')
