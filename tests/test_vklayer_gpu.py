#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig,vulkan
"""The Vulkan layer on a real device, without the game: loader handshake, world-pass detection, the
injected passes (off, marker, depth inset, world grid, contact AO) through the effect host, its scene copy and
pass timing, the water and effect masks on a synthetic world pass, and the\nversion.dll loader stub enabling the layer with no loader settings in the environment.
See tests/vklayer_gpu.cpp."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from shutil import copy2
import shutil
import os
import re
import struct
import subprocess
import sys
import threading
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer  # noqa: E402
import vk_validation  # noqa: E402
from vklayer_hdr_fixture import check_hdr_fixture, compile_hdr_fixture  # noqa: E402
from vklayer_terrain_weather_gpu import check_terrain_weather  # noqa: E402
from vklayer_blob_gpu import check_blob_decal  # noqa: E402
from vklayer_weather_texture_gpu import check_weather_textures  # noqa: E402
from vklayer_wmo_gpu import check_wmo_cavity  # noqa: E402
from vklayer_receiver_gpu import check_receiver_marks  # noqa: E402
from vklayer_sky_gpu import check_sky_gpu  # noqa: E402
from vklayer_water_split_gpu import check_water_split  # noqa: E402
from vklayer_tideglass_gpu import check_tideglass_liquids, check_tideglass_surface_controls, write_liquids  # noqa: E402
from vklayer_fog_gpu import check_fog_gpu, compile_spell_fog_consumer, check_spell_fog_gpu, check_spell_fog_rows, check_spell_fog_composite, check_spell_fog_flame  # noqa: E402
from vklayer_golden_gpu import check_gates_off  # noqa: E402
from vklayer_lamp_shadow_gpu import check_lamp_shadows  # noqa: E402

W, H = 320, 180
BOX = (W * 3 // 8, H * 3 // 8, W * 3 // 8 + W // 4, H * 3 // 8 + H // 3)   # x0, y0, x1, y1 (exclusive)
SKY_ROWS = H // 4

out = fp.output_dir()
layer_dir = out / 'layer'
subprocess.run([sys.executable, str(fp.REPO / 'scripts' / 'build_vulkan_layer.py'), '--out', str(layer_dir)], check=True)
for name in ('directional_shadow', 'directional_UnifiedDirectionalShadow', 'directional_DirectionalShadow',
             'directional_HardDirectionalShadow', 'directional_ActorShadow', 'directional_ActorShadowUniform',
             'directional_ActorTiles', 'directional_ActorTilesWide', 'directional_DirectionalShadowTransitionCurrent',
             'directional_DirectionalShadowTransitionPrevious',
             'stock_terrain_weatherRainNoShadow_frag', 'stock_terrain_weatherSnowNoShadow_frag',
             'stock_terrain_weatherAutoNoShadow_frag'):
    assert (layer_dir / 'generated' / (name + '.h')).is_file(), f'build_vulkan_layer.py did not emit {name}.h'
# The fixture build also reads the NORTHLIGHT_TEST_* knobs, including the settings root.
fixture_dir = out / 'haze-layer'
layer.build(fixture_dir, cxx_flags=('-DNORTHLIGHT_VKLAYER_GPU_FIXTURE', '-I', str(fp.TESTS)),
            generated_dir=layer_dir / 'generated', shared_obj_dir=layer_dir / 'obj', opt_level='-O0')
exe = out / 'vklayer-gpu.exe'

# The mask quads' shaders, and a manifest that names the liquid pixel shader like the client's psLiquid.
shaders = out / 'vklayer-shaders'
shaders.mkdir(exist_ok=True)
_glslang = str(layer.glslang(None))
_setup_commands = [
    ([str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++17', '-O1', '-Wall', '-Werror',
      '-I', str(layer.headers(None)), str(fp.TESTS / 'vklayer_gpu.cpp'), '-o', str(exe), '-lversion'],
     fp.zig_env(), False),
    *[([_glslang, '-V', '--target-env', 'vulkan1.2', '-o', str(shaders / name), str(fp.TESTS / source)], None, True)
      for source, name in (('vklayer_quad.vert', 'quad.vert.spv'), ('vklayer_quad.frag', 'quad.frag.spv'),
                           ('vklayer_actor.frag', 'actor.frag.spv'),
                           ('vklayer_reflection_water.vert', 'reflection_water.vert.spv'),
                           ('vklayer_liquid.frag', 'liquid.frag.spv'))],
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
]
with ThreadPoolExecutor(max_workers=min(len(_setup_commands), os.cpu_count() or 4)) as _setup_pool:
    list(_setup_pool.map(lambda item: subprocess.run(item[0], env=item[1], check=True, capture_output=item[2]), _setup_commands))
(shaders / 'manifest.txt').write_text('record 0123456789abcdef0123456789abcdef pixel ps_3_0 liquid.frag.spv\n'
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
                                      'name Combiners_Mod:0\n', encoding='ascii')

# Feature kwargs of run() become shared D3D9 keys in northlight-quality.ini (or fixture-only NORTHLIGHT_TEST_* knobs where
# no key exists); kwargs left in `settings` afterwards are allow-listed diagnostics (NORTHLIGHT_VKLAYER_*).
QUALITY_KEYS = {'ao_strength': 'AOStrength', 'ao_method': 'AOMethod', 'ao_quality': 'AOQuality', 'haze': 'HorizonHaze',
                'hazestart': 'HorizonHazeStart', 'hazeband': 'HorizonHazeBand', 'hazeterrain': 'HorizonHazeTerrain',
                'rainfog': 'RainFog', 'rain_lens': 'RainLens', 'snow_lens': 'SnowLens', 'snow_frost': 'SnowFrost',
                'sand_lens': 'SandLens', 'godrays': 'Godrays', 'worldfog': 'WorldFog', 'fogclouds': 'FogClouds',
                'fogclouddensity': 'FogCloudDensity', 'night_brightness': 'NightBrightness'}
GATED_QUALITY_KEYS = {'skyclouds': 'SkyClouds', 'skycloudcoverage': 'SkyCloudCoverage', 'celestialeffects': 'CelestialEffects',
                      'celestialstyle': 'CelestialStyle',
                      'actor_shadows': 'ActorShadows', 'catalogue_lamps': 'LocalLights', 'probe_gi': 'GI',
                      'probe_gi_strength': 'GIStrength', 'catalogue_lamp_limit': 'LocalLightLimit',
                      'shadow_direction_steps': 'ShadowDirectionSteps', 'far_shadow_interval': 'FarShadowInterval',
                      'near_shadow_interval': 'NearShadowInterval', 'soft_shadows': 'SoftShadows',
                      'shadow_softness': 'ShadowSoftness', 'shadow_contact': 'ShadowContactRadius',
                      'actor_radius': 'ActorShadowRadius', 'actor_budget': 'ActorShadowBudgetMiB',
                      'min_skinned': 'MinSkinnedTriangles', 'actor_cpu': 'ActorShadowCpuMs', 'actor_detail': 'ActorShadowDetail',
                      'shadow_provider': 'ShadowProvider', 'pivot_correction': 'ShadowPivotCorrection',
                      'cache_slices': 'StaticCacheSlices', 'blob_shadows': 'BlobShadows',
                      'blob_strength': 'BlobShadowStrength', 'disable_terrain_shadows': 'DisableOriginalTerrainShadows',
                      'equipment_lights': 'EquipmentLights', 'attached_light_shadows': 'AttachedLightShadows',
                      'attached_shadow_inner': 'AttachedShadowInner', 'point_shadows': 'PointShadows',
                      'point_shadow_slots': 'PointShadowLimit', 'point_shadow_distance': 'PointShadowDistance',
                      'point_shadow_refresh_ms': 'PointShadowRefreshMs', 'point_shadow_faces_per_frame': 'PointShadowFacesPerFrame',
                      'point_shadow_adaptive': 'PointShadowAdaptiveRefresh', 'shadow_refresh_cpu_ms': 'ShadowRefreshCpuMs',
                      'gi_brightness': 'GIBrightness', 'gi_chunk_radius': 'GIChunkRadius', 'gi_distance': 'GIDistance',
                      'gi_dynamic_probes': 'GIDynamicProbes', 'gi_prelit_mix': 'GIPrelitMix',
                      'gi_preserve_rigid_room_light': 'GIPreserveRigidRoomLight', 'gi_probe_ahead': 'GIProbeAhead',
                      'gi_probe_move_step': 'GIProbeMoveStep', 'gi_threads': 'GIThreads', 'gi_rays': 'GIRays',
                      'gi_bounces': 'GIBounces', 'gi_fast_bvh': 'GIFastBVH', 'spell_classes': 'SpellLayerClasses',
                      'spell_trace': 'SpellTrace'}
TEST_FLAGS = {'bloom': 'BLOOM', 'hazeedge': 'HAZE_EDGE', 'hazesolar': 'HAZE_SOLAR', 'fogterrain': 'FOG_TERRAIN',
              'fognoise': 'FOG_NOISE', 'static_shadow_far': 'STATIC_SHADOW_FAR', 'native_shadow_on': 'NATIVE_SHADOW_ON', 'actor_in_detail': 'ACTOR_IN_DETAIL',
              'skycloudvolume': 'SKYCLOUD_VOLUME', 'regional_appearance': 'REGIONAL_APPEARANCE'}
GATED_TEST_FLAGS = {'catalogue_fog': 'CATALOGUE_FOG', 'equipment_fog': 'EQUIPMENT_FOG',
                    'catalogue_point_shadows': 'CATALOGUE_POINT_SHADOWS', 'regionalfog': 'REGIONAL_FOG',
                    'tideglass_surface': 'TIDEGLASS_SURFACE', 'tideglass_underwater': 'TIDEGLASS_UNDERWATER',
                    'tideglass_magma': 'TIDEGLASS_MAGMA', 'tideglass_magma_shade': 'TIDEGLASS_MAGMA_SHADE',
                    'tideglass_magma_glow': 'TIDEGLASS_MAGMA_GLOW', 'tideglass_reflections': 'TIDEGLASS_REFLECTIONS',
                    'static_mirror': 'STATIC_MIRROR', 'tideglass_actor_mirror': 'TIDEGLASS_ACTOR_MIRROR',
                    'tideglass_wakes': 'TIDEGLASS_WAKES'}
# Per-zone Fog medium keys: they live in celestial-profiles.ini, not [Quality]; run() writes them to the settings root.
ZONE_KEYS = ('fog_strength', 'sun_fog_density', 'moon_fog_density', 'sun_fog_gain', 'moon_fog_gain',
             'sun_fog_height_scale', 'moon_fog_height_scale')
# Family token each gated kwarg needs (AO and bloom are accepted: no token); NORTHLIGHT_VKLAYER_EVIDENCE lists only these.
KWARG_FAMILIES = {'skyclouds': 'Sky', 'skycloudcoverage': 'Sky', 'celestialeffects': 'Sky', 'celestialstyle': 'Sky', 'actor_shadows': 'Shadows',
                  'static_shadows': 'Shadows', 'shadow_direction_steps': 'Shadows', 'far_shadow_interval': 'Shadows',
                  'near_shadow_interval': 'Shadows', 'soft_shadows': 'Shadows', 'shadow_softness': 'Shadows',
                  'shadow_contact': 'Shadows', 'actor_radius': 'Shadows', 'actor_budget': 'Shadows', 'min_skinned': 'Shadows',
                  'actor_cpu': 'Shadows', 'actor_detail': 'Shadows', 'shadow_provider': 'Shadows',
                  'pivot_correction': 'Shadows', 'cache_slices': 'Shadows', 'blob_shadows': 'Shadows',
                  'blob_strength': 'Shadows', 'disable_terrain_shadows': 'Shadows', 'catalogue_lamps': 'Lights', 'equipment_lights': 'Lights', 'probe_gi': 'Gi',
                  'probe_gi_strength': 'Gi', 'catalogue_lamp_limit': 'Lights', 'catalogue_fog': 'Fog,Lights',
                  'attached_light_shadows': 'Lights', 'attached_shadow_inner': 'Lights', 'point_shadows': 'Lights,Shadows',
                  'point_shadow_slots': 'Lights', 'point_shadow_distance': 'Lights', 'point_shadow_refresh_ms': 'Lights',
                  'point_shadow_faces_per_frame': 'Lights', 'point_shadow_adaptive': 'Lights', 'shadow_refresh_cpu_ms': 'Lights',
                  'gi_brightness': 'Gi', 'gi_chunk_radius': 'Gi', 'gi_distance': 'Gi', 'gi_dynamic_probes': 'Gi',
                  'gi_prelit_mix': 'Gi', 'gi_preserve_rigid_room_light': 'Gi', 'gi_probe_ahead': 'Gi', 'gi_probe_move_step': 'Gi',
                  'gi_threads': 'Gi', 'gi_rays': 'Gi', 'gi_bounces': 'Gi', 'gi_fast_bvh': 'Gi',
                  'equipment_fog': 'Fog,Lights', 'regionalfog': 'Fog', 'regional_appearance': 'Fog,Sky',
                  'spell_classes': 'Fog', 'spell_trace': 'Fog', **{key: 'Fog' for key in ZONE_KEYS},
                  'catalogue_point_shadows': 'Lights,Shadows', 'static_mirror': 'Tideglass'}
# Gated families switch on with the evidence variable; keep every gated pass off unless a case asks for it.
GATED_OFF = {'WorldShadows': 0, 'LocalLights': 0, 'GI': 0, 'SkyClouds': 0, 'AuroraStrength': 0, 'CelestialEffects': 0,
             'AutoCavity': 0, 'SpellFog': 0}


def shared_settings(settings, env, spell_fog_layer=False):
    """Pop the feature kwargs out of `settings`; return ([Quality] keys, evidence?) and fill fixture-only env knobs."""
    quality, evidence = {}, False
    families = set()
    for kwarg, tokens in KWARG_FAMILIES.items():
        if kwarg in settings:
            families.update(tokens.split(','))
    if spell_fog_layer:
        families.add('Fog')
    if any(kwarg.startswith('tideglass') for kwarg in settings):
        families.add('Tideglass')
    env['_FAMILIES'] = ','.join(sorted(families))
    if 'haze' in settings and not int(settings.get('worldfog', 0)):
        env['NORTHLIGHT_TEST_HAZE'] = str(settings['haze'])   # D3D9 gates haze on WorldFog; keep the fog pass off
    if not int(settings.get('worldfog', 0)):   # fog clouds and godrays follow WorldFog on D3D9; isolate them
        for kwarg, name in (('fogclouds', 'FOG_CLOUDS'), ('godrays', 'GODRAYS')):
            if kwarg in settings:
                env[f'NORTHLIGHT_TEST_{name}'] = str(settings[kwarg])
    for kwarg, key in QUALITY_KEYS.items():
        if kwarg in settings:
            quality[key] = settings.pop(kwarg)
    zone = {key: settings.pop(key) for key in ZONE_KEYS if key in settings}
    if zone:   # only gated keys, gated flags and regional_appearance set evidence otherwise
        env['_ZONE'] = '\n'.join(f'{key} = {value}' for key, value in zone.items())
        evidence = True
    gated = {}
    for kwarg, key in GATED_QUALITY_KEYS.items():
        if kwarg in settings:
            gated[key] = settings.pop(kwarg)
    if 'static_shadows' in settings:
        strength = int(settings.pop('static_shadows'))
        gated['WorldShadows'] = int(strength > 0)
        if strength > 0:
            gated['ShadowStrength'] = strength
    if 'ActorShadows' in gated or 'PointShadows' in gated or 'catalogue_point_shadows' in settings:
        gated.setdefault('WorldShadows', 1)
        gated.setdefault('ShadowStrength', 0)
    for kwarg, name in (('point_shadow_limit', 'POINT_SHADOW_LIMIT'), ('point_shadow_faces', 'POINT_SHADOW_FACES')):
        if kwarg in settings:
            env[f'NORTHLIGHT_TEST_{name}'] = str(int(settings.pop(kwarg)))
    if spell_fog_layer:
        gated.update(SpellLayer=1, SpellFog=1)
    for kwarg, name in TEST_FLAGS.items():
        if kwarg in settings:
            value = settings.pop(kwarg)
            if value is not None:   # None leaves the setting to the shared quality files
                env[f'NORTHLIGHT_TEST_{name}'] = str(int(value))
            evidence = evidence or kwarg == 'regional_appearance'
    if 'SkyClouds' in gated:   # the mapping ties the volume to SkyClouds; the plain-cloud cases keep it off
        env.setdefault('NORTHLIGHT_TEST_SKYCLOUD_VOLUME', '0')
    tideglass = False
    for kwarg, name in GATED_TEST_FLAGS.items():
        if kwarg in settings:
            env[f'NORTHLIGHT_TEST_{name}'] = str(int(settings.pop(kwarg)))
            evidence = True
            tideglass = tideglass or kwarg.startswith(('tideglass', 'static_mirror'))
    if tideglass or 'tideglass_magma_bracket' in settings:
        for name in ('SURFACE', 'UNDERWATER', 'MAGMA', 'MAGMA_SHADE', 'MAGMA_GLOW', 'REFLECTIONS', 'STATIC_MIRROR',
                     'ACTOR_MIRROR', 'WAKES'):
            env.setdefault('NORTHLIGHT_TEST_TIDEGLASS_' + name if name != 'STATIC_MIRROR' else 'NORTHLIGHT_TEST_STATIC_MIRROR', '0')
    # Fog is accepted, so its passes no longer wait for evidence: keep spell fog and regional fog off unless a case asks for them.
    quality.setdefault('SpellFog', 0)
    env.setdefault('NORTHLIGHT_TEST_REGIONAL_FOG', '0')
    if gated or evidence:
        evidence = True
        for key, value in GATED_OFF.items():
            quality.setdefault(key, value)
        quality.update(gated)
        env.setdefault('NORTHLIGHT_TEST_REGIONAL_APPEARANCE', '0')
        env.setdefault('NORTHLIGHT_TEST_TERRAIN_WEATHER_MODE', 'none')
    return quality, evidence


def write_quality_ini(root, keys):
    lines = ['[Quality]'] + [f'{key}={value}' for key, value in keys.items()]
    (root / 'northlight-quality.ini').write_text('\n'.join(lines) + '\n', encoding='ascii')


sun_frames = {}   # the extra frames of the last run(sun_step=...), by file suffix
_run_seq = 0
_run_lock = threading.Lock()
_run_pool = ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 4))
validation_logs = []


def run(mode, quads=False, color_only=False, recreate=False, *, directory=fixture_dir, settings_root=None, attachment_only_view=False, haze_scene=None, reuse_world=None, world_secondaries=None, world_inline=False, bloom_scene=False, overlay_draw=False, ao_groove=False, frost_warmup=False, actor_scene=False, water_scene=None, water_view=None, underwater_medium=None, spell_fog=None, spell_fog_layer=False, actor_mirror=False, hdr_presentation=None, receiver_plane=False, actor_occlusion=None, catalogue_point_shadow=False, world_ready=None, name_mask=False, quality=None, write_quality=True, sun_step=None, actor_distance=None, sun_direction=None, sky_band=None, sun_hash=None, extra_frames=None, test_env=None, _isolated=False, **settings):
    """Render the Vulkan scene with NORTHLIGHT_VKLAYER_MARKER=mode and optional mask quads. Return
    (pixels as (b, g, r, a) rows, layer log)."""
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(('NORTHLIGHT_VKLAYER_', 'NORTHLIGHT_TEST_')) and k not in ('VK_INSTANCE_LAYERS', 'VK_LOADER_LAYERS_ENABLE')}
    env.update(VK_ADD_LAYER_PATH=str(directory), VK_LOADER_LAYERS_ENABLE='VK_LAYER_NORTHLIGHT',
               VK_LOADER_LAYERS_DISABLE='~implicit~',   # ReShade and other implicit layers stay out
               NORTHLIGHT_VKLAYER_MARKER=str(mode), GX_VULKAN_SHADERS=str(shaders))
    vk_validation.from_knob(env, logs=validation_logs)
    if _isolated:
        with _run_lock:
            global _run_seq
            _run_seq += 1
            slot_dir = out / 'run-tmp' / f'r{_run_seq}'
        slot_dir.mkdir(parents=True, exist_ok=True)
        root = Path(settings_root) if settings_root else slot_dir
        if settings_root is None and directory != fixture_dir:
            for aux in ('water.ini', 'northlight-liquids-d3d11.bin'):
                src_aux = directory.parent / aux
                if src_aux.is_file():
                    copy2(src_aux, slot_dir / aux)
        log_path = slot_dir / 'northlight.vulkan.log'
        env['NORTHLIGHT_TEST_LOG_PATH'] = str(log_path)
    else:
        slot_dir = None
        root = Path(settings_root) if settings_root else directory.parent
        log_path = directory / 'northlight.vulkan.log'
    root.mkdir(parents=True, exist_ok=True)
    env['NORTHLIGHT_TEST_SETTINGS_ROOT'] = str(root)
    settings.setdefault('bloom', 0)
    settings.setdefault('worldfog', 0)
    settings.setdefault('night_brightness', 0)
    settings.setdefault('fogclouds', 0)
    for key in ('equipment_fog_hash', 'equipment_fog_bank', 'regional_appearance_hour', 'regional_appearance_reusable',
                'spell_fog_blend', 'skycloud_source', 'magma_shade_sequence', 'spell_fog_curve', 'light_history_jump',
            'local_lighting_view', 'receiver_marks', 'receiver_fixture', 'receiver_keep_marks', 'extra_frames', 'day_fraction', 'rain',
            'sky_twilight_overlap', 'sky_flash_hash', 'aurora_gi'):
        if key in settings:
            env[f'NORTHLIGHT_TEST_{key.upper()}'] = str(settings.pop(key))
    if spell_fog_layer:
        env['NORTHLIGHT_TEST_SPELL_FOG_LAYER'] = '1'
    quality_keys, evidence = shared_settings(settings, env, spell_fog_layer)
    # Accepted families (on by default); scenes that do not ask for them keep them off.
    quality_keys.setdefault('LocalLights', 0)
    quality_keys.setdefault('GI', 0)
    quality_keys.setdefault('SkyClouds', 0)
    quality_keys.setdefault('CelestialEffects', 0)
    quality_keys.setdefault('AuroraStrength', 0)
    quality_keys.setdefault('Diagnostics', 1)   # many cases read trace lines from the log
    quality_keys.update(quality or {})
    if write_quality:
        write_quality_ini(root, quality_keys)
    families = env.pop('_FAMILIES')
    if zone := env.pop('_ZONE', None):
        assert settings_root is not None or _isolated, 'per-zone Fog keys need a private settings root'
        (root / 'celestial-profiles.ini').write_text('[default]\n' + zone + '\n', encoding='ascii')
    if evidence:
        env['NORTHLIGHT_VKLAYER_EVIDENCE'] = families or 'Settings'
    if world_ready is not None:
        env['NORTHLIGHT_TEST_WORLD_READY'] = str(world_ready)
    env.setdefault('NORTHLIGHT_TEST_WORLD_READY', '1')
    env.update({f'NORTHLIGHT_VKLAYER_{k.upper()}': str(v) for k, v in settings.items()})
    if bloom_scene:
        env['NORTHLIGHT_TEST_BLOOM_SCENE'] = '1'
    if name_mask:   # a depth-writing alpha-blended world-name quad; also needs quads=True for the fixture shaders
        env['NORTHLIGHT_TEST_NAME_MASK'] = '1'
    if overlay_draw:
        env['NORTHLIGHT_TEST_OVERLAY_DRAW'] = '1'
    if ao_groove:
        env['NORTHLIGHT_TEST_AO_GROOVE'] = '1'
    if actor_scene:
        env['NORTHLIGHT_TEST_ACTOR_SCENE'] = 'indirect' if actor_scene == 'indirect' else '1'
    if actor_distance:
        env['NORTHLIGHT_TEST_ACTOR_DISTANCE'] = str(actor_distance)
    if sun_direction:
        env['NORTHLIGHT_TEST_SUN_DIRECTION'] = sun_direction
    if sky_band:
        env['NORTHLIGHT_TEST_SKY_BAND'] = sky_band
    if sun_hash:
        env['NORTHLIGHT_TEST_SUN_HASH'] = sun_hash
    if extra_frames:
        env['NORTHLIGHT_TEST_EXTRA_FRAMES'] = str(int(extra_frames))
    env.update(test_env or {})   # fixture-only NORTHLIGHT_TEST_* knobs that no kwarg names
    if actor_mirror:
        env['NORTHLIGHT_TEST_ACTOR_MIRROR'] = '1'
    if receiver_plane:
        env['NORTHLIGHT_TEST_TIDEGLASS_RECEIVER_PLANE'] = '1'
    if actor_occlusion is not None:
        env['NORTHLIGHT_TEST_TIDEGLASS_ACTOR_OCCLUSION'] = str(int(actor_occlusion))
    if water_scene:
        env['NORTHLIGHT_TEST_WATER_SCENE'] = water_scene
    if water_view:
        env['NORTHLIGHT_TEST_WATER_SNAPSHOT'] = water_view
    if underwater_medium:
        env['NORTHLIGHT_TEST_UNDERWATER'] = underwater_medium
    if spell_fog:
        env['NORTHLIGHT_TEST_SPELL_FOG'] = spell_fog
    if hdr_presentation:
        env['NORTHLIGHT_TEST_HDR_PRESENTATION'] = hdr_presentation
    if catalogue_point_shadow:
        env['NORTHLIGHT_TEST_CATALOGUE_POINT_SHADOW'] = catalogue_point_shadow
    if frost_warmup:
        env['NORTHLIGHT_TEST_FROST_WARMUP'] = '1'
    if attachment_only_view:
        env['NORTHLIGHT_TEST_ATTACHMENT_ONLY_VIEW'] = '1'
    if color_only:
        env['NORTHLIGHT_TEST_COLOR_ONLY'] = '1'
    if recreate:
        env['NORTHLIGHT_TEST_RECREATE_DEVICE'] = '1'
    if sun_step:   # 'step' or 'same': four recordings of the static-sun pose (see vklayer_gpu.cpp); the extra frames land in sun_frames
        env['NORTHLIGHT_TEST_SUN_STEP'] = sun_step
    if haze_scene:
        env['NORTHLIGHT_TEST_HAZE_SCENE'] = haze_scene
        if quads:
            env['NORTHLIGHT_TEST_HAZE_QUADS'] = '1'
    if reuse_world:
        env['NORTHLIGHT_TEST_REUSE_WORLD'] = reuse_world
    if world_secondaries:
        env['NORTHLIGHT_TEST_WORLD_SECONDARIES'] = str(world_secondaries)
    if world_inline:
        env['NORTHLIGHT_TEST_WORLD_INLINE'] = '1'
    image = (slot_dir if slot_dir is not None else out) / (f'hdr-{hdr_presentation}.bgra' if hdr_presentation else f'frame-mode{mode}.bgra')
    result = subprocess.run([str(exe), str(image)] + ([str(shaders)] if quads or haze_scene or actor_scene or water_scene or spell_fog or hdr_presentation else []), env=env,
                            capture_output=True, text=True, timeout=60)
    print(f'mode {mode}: {result.stdout.strip()} {result.stderr.strip()}')
    assert result.returncode == 0, f'mode {mode} exited {result.returncode}'
    data = image.read_bytes()
    if recreate:
        for suffix in ('.second', '.after-destroy'):
            other = Path(str(image) + suffix).read_bytes()
            # Fog history (froxel atlas, FogTemporal) is half-float and reprojected: a recreated device may differ by rounding, never more.
            worst = max(abs(a - b) for a, b in zip(other, data)) if len(other) == len(data) else 255
            assert worst <= 2, f'device lifetime changed pixels in {suffix} (max channel difference {worst})'
    if catalogue_point_shadow == 'repeat':
        assert Path(str(image) + '.repeat').read_bytes() == data, 'reused point casters changed pixels'
    if sun_step:
        sun_frames.update({suffix: Path(str(image) + suffix).read_bytes() for suffix in ('.sunstep', '.sunfade', '.sunend')})
    assert len(data) == W * H * 4
    flat = list(struct.iter_unpack('4B', data))
    pixels = [flat[y * W:(y + 1) * W] for y in range(H)]
    return pixels, log_path.read_text(encoding='utf-8', errors='replace')


def run_parallel(calls):
    """Run independent GPU cases concurrently; each item is (fn, args, kwargs) or (mode, kwargs)."""
    def invoke(item):
        if callable(item[0]):
            fn, args, kwargs = item
            return fn(*args, _isolated=True, **kwargs)
        mode, kwargs = item
        return run(mode, _isolated=True, **kwargs)
    return list(_run_pool.map(invoke, calls))


WHITE, MAGENTA = (255, 255, 255, 255), (255, 0, 255, 255)

def check_menu_weather_restore(test_env={}):
    # Menu weather runs right after the backdrop's inline pass; the UI pass that follows draws with the state bound before it.
    menu = dict(quads=True, world_inline=True, extra_frames=1, ao_strength=0, haze=0, quality={'Weather': 1},
                test_env=dict(test_env, NORTHLIGHT_TEST_MENU_BACKDROP='ui_dwarf', NORTHLIGHT_TEST_MENU_CLIMATE='snow'))
    plain, _ = run(0, **menu)
    pixels, log = run(3, **menu)
    assert 'MENUWEATHER active scene=Menu:ui_dwarf kind=snow' in log, log[-2500:]
    mark = [(x, y) for y in range(H * 5 // 100 + 2, H * 25 // 100 - 2) for x in range(W * 5 // 100 + 2, W * 25 // 100 - 2)]
    assert plain[mark[0][1]][mark[0][0]][:3] == (0, 255, 0), plain[mark[0][1]][mark[0][0]]
    assert all(pixels[y][x] == plain[y][x] for x, y in mark), 'the UI draw after menu weather used the layer\'s state'


def write_world_geometry(vertices, triangles, *, cutout=False, normal=(0, 0, 1), untextured_cutoff=0, cache_root=None,
                         tile='32_32', category=2, scene_hash='0' * 64, translation=(0, 0, 0)):
    # The fixture camera is at (0, 0, 0) in Kalimdor. The vertices are world positions, also with a translation.
    cache = cache_root if cache_root is not None else out / 'world-cache'
    for subdir in ('Kalimdor', 'models', 'lights'):
        (cache / subdir).mkdir(parents=True, exist_ok=True)
    scene = struct.pack('<4s4I', b'FGS2', 2, len(vertices), len(triangles), 1)
    uv = [(0, 0), (.999, 0), (.999, .999), (0, .999)]
    scene += b''.join(struct.pack('<8f', *(v - t for v, t in zip(point, translation)), *normal, *uv[i % 4]) for i, point in enumerate(vertices))
    scene += b''.join(struct.pack('<4I', *triangle) for triangle in triangles)
    pixels = bytes((255, 255, 255, 0))*2 + bytes((255, 255, 255, 255))*2 if cutout else b''
    scene += struct.pack('<3fIIfI', 1, 1, 1, 4 if cutout else 0, int(cutout),
                         .5 if cutout else untextured_cutoff, len(pixels))
    scene += pixels
    (cache / 'models' / (scene_hash + '.fgs')).write_bytes(scene)
    bounds = [fn(point[axis] for point in vertices) for fn in (min, max) for axis in range(3)]
    placement = struct.pack('<32s3I18f', bytes.fromhex(scene_hash), 1, 0, category, *bounds,
                            1, 0, 0, 0, 1, 0, 0, 0, 1, *translation)
    (cache / 'Kalimdor' / (tile + '.fg3')).write_bytes(struct.pack('<4s2I', b'FGS3', 3, 1) + placement)
    return cache


if os.environ.get('NORTHLIGHT_TEST_DYNAMIC_DEPTH') == '1':
    static = {'NORTHLIGHT_TEST_DYNAMIC_DEPTH': '0'}
    dynamic = {'NORTHLIGHT_TEST_DYNAMIC_DEPTH': '1'}
    scene = dict(quads=True, live_projection=0)
    visible_quad = {'NORTHLIGHT_TEST_FOG_EFFECT': 'web'}
    static_color, _ = run(0, test_env=static | visible_quad, **scene)
    dynamic_color, _ = run(0, test_env=dynamic | visible_quad, **scene)
    assert static_color[150][40] != static_color[150][280], 'ordinary scene did not draw the visible quad'
    assert dynamic_color == static_color, 'dynamic depth changed ordinary rendering'
    print('Dynamic depth matches the static reference with effects disabled')
    _, log = run(0, test_env=dynamic | {'NORTHLIGHT_TEST_DYNAMIC_DEPTH_COPIES': '1'}, **scene)
    assert log.count('DYNDEPTH clone P=') == 2, log[-2500:]
    assert len(re.findall(r'DYNDEPTH fixture pipeline=\w+ reused=1', log)) == 2, log[-2500:]
    assert 'DYNDEPTH stats pipelines=0 clones=2 failed=0 worstMs=' in log, log[-2500:]
    static_mask, _ = run(3, ao_debug=6, test_env=static, **scene)
    dynamic_mask, log = run(3, ao_debug=6, test_env=dynamic, **scene)
    assert (static_mask[150][40], static_mask[150][280]) == ((0, 0, 255, 255), (255, 0, 0, 255))
    assert dynamic_mask == static_mask, 'dynamic depth lost effect or liquid masks'
    assert 'DYNDEPTH clone' in log and 'dynamic state not replayed' not in log
    static_actor, _ = run(3, actor_scene='indirect', ao_debug=9, test_env=static)
    dynamic_actor, actor_log = run(3, actor_scene='indirect', ao_debug=9, test_env=dynamic)
    assert static_actor[96][230] == WHITE and static_actor[105][230] == (0, 0, 0, 255)
    assert dynamic_actor == static_actor, 'dynamic actor lost filtered coverage after shader module destruction'
    assert 'AOACTOR indirect replay batches=1' in actor_log and 'actor mask view' in actor_log
    actor_copy = re.search(r'DYNDEPTH fixture actor mask P=(\w+) filtered=1', actor_log)
    assert actor_copy and f'clone={actor_copy[1]}' in actor_log, actor_log[-3500:]
    for mask_setting in (0, 1):
        static_ao, _ = run(3, masks=mask_setting, test_env=static, **scene)
        dynamic_ao, _ = run(3, masks=mask_setting, test_env=dynamic, **scene)
        assert dynamic_ao == static_ao, f'dynamic depth changed contact AO with masks={mask_setting}'
    water = dict(water_scene='mixed', water_snapshot=1, ao_strength=0, haze=0)
    static_water, _ = run(3, test_env=static, **water)
    dynamic_water, water_log = run(3, test_env=dynamic, **water)
    assert 'WATERSCENE captured prefix=mixed-secondary' in water_log, water_log[-2400:]
    assert dynamic_water == static_water, 'split replay changed world or liquid geometry'
    no_copy, fallback_log = run(3, test_env=dynamic | {'NORTHLIGHT_TEST_DYNAMIC_DEPTH_NO_COPY': '1'}, **water)
    assert 'WATERSCENE fallback: unavailable draw pipeline' in fallback_log, fallback_log[-2400:]
    assert 'WATERSCENE captured' not in fallback_log and no_copy == static_water
    check_water_split(run)
    check_water_split(run, dynamic_depth=True)
    _, variants_log = run(3, ao_debug=6, sun_step='same',
                          test_env=dynamic | {'NORTHLIGHT_TEST_DYNAMIC_DEPTH_KEYS': '1'}, **scene)
    copies = re.findall(r'DYNDEPTH clone P=(\w+) key=([^ ]+)', variants_log)
    assert len(copies) == 3 and len(set(copies)) == 3, copies
    assert len({pipeline for pipeline, _ in copies}) == 2, copies
    threaded, threaded_log = run(3, ao_debug=6,
                                 test_env=dynamic | {'NORTHLIGHT_TEST_DYNAMIC_DEPTH_CONCURRENT': '1'}, **scene)
    assert threaded == static_mask, 'parallel command recording changed the submitted masks'
    assert len(re.findall(r'DYNDEPTH clone P=\w+ key=1/0/op0/', threaded_log)) == 1, threaded_log[-3000:]
    drained, drained_log = run(3, ao_debug=6,
                               test_env=dynamic | {'NORTHLIGHT_TEST_DYNAMIC_DEPTH_DRAIN': '1'}, **scene)
    assert drained == static_mask
    assert drained_log.count('DYNDEPTH fixture deferred copies for device drain P=') == 2, drained_log[-3000:]
    assert 'DYNDEPTH stats pipelines=0 clones=2 failed=0' in drained_log, drained_log[-3000:]
    sky = dict(haze_scene='solar-clear', day_fraction='0.5', ao_strength=0, haze=0, celestialeffects=1, celestialstyle=0, extra_frames=1)
    visibility = {}
    for band in ('dome', 'dome,cloud'):
        static_sky, static_log = run(3, sky_band=band, test_env=static, **sky)
        dynamic_sky, dynamic_log = run(3, sky_band=band, test_env=dynamic, **sky)
        assert dynamic_sky == static_sky, f'dynamic depth changed the sky layers with {band}'
        samples = [re.search(r'SKYLAYERS vis body=0 sample=([0-9.]+)', text) for text in (static_log, dynamic_log)]
        assert all(samples) and samples[0][1] == samples[1][1], (band, dynamic_log[-2500:])
        visibility[band] = float(samples[1][1])
    assert visibility['dome,cloud'] < visibility['dome'] - .1, visibility
    compile_spell_fog_consumer(shaders)
    fog = dict(haze_scene='level', ao_strength=0, haze=0, worldfog=1, fogterrain=0, fognoise=0)
    for mode, extra in (('consumer-layer-reuse', None), ('consumer-layer-inline', 1)):
        unfogged_draw, _ = run(3, spell_fog='consumer-layer' if extra is None else mode, extra_frames=extra, test_env=dynamic, **fog)
        static_fog, _ = run(3, spell_fog=mode, spell_fog_layer=True, extra_frames=extra, test_env=static, **fog)
        dynamic_fog, fog_log = run(3, spell_fog=mode, spell_fog_layer=True, extra_frames=extra, test_env=dynamic, **fog)
        assert 'SPELLFOG stock additive draw leased' in fog_log, (mode, fog_log[-2500:])
        assert dynamic_fog[H*3//4][W//4][2] < unfogged_draw[H*3//4][W//4][2], f'{mode}: the dynamic draw got no spell fog'
        assert all(abs(a - b) <= 1 for row, control in zip(dynamic_fog, static_fog) for p, q in zip(row, control) for a, b in zip(p, q)), mode
    write_world_geometry([(46, -3, 0), (46, 3, 0), (46, 3, 4), (46, -3, 4)],
                         [(0, 1, 2, 0), (0, 2, 3, 0)])
    shadow = dict(haze_scene='static-sun-actor', static_shadows=125, static_shadow_far=0, ao_strength=0, haze=0)
    unshadowed, _ = run(3, actor_shadows=0, test_env=static, **shadow)
    static_shadow, _ = run(3, actor_shadows=1, test_env=static, **shadow)
    dynamic_shadow, shadow_log = run(3, actor_shadows=1, test_env=dynamic, **shadow)
    assert static_shadow != unshadowed and 'STATICSUN actors active' in shadow_log, shadow_log[-3500:]
    assert dynamic_shadow == static_shadow, 'dynamic depth changed the actor shadow'
    manifest = shaders / 'manifest.txt'
    original = manifest.read_bytes()
    catalogue = out / 'world-cache/lights/Kalimdor.fgl'
    catalogue.write_bytes(b'FGL1' + struct.pack('<3I8fQII', 2, 48, 1, 24, 0, -4, .8, .2, .08, 1, 9, 1, 3, 0))
    receiver = dict(haze_scene='catalogue-lamps', ao_strength=0, haze=0, static_shadows=0,
                    catalogue_lamps=1, receiver_marks='.8,.2,.2')
    inline = {'NORTHLIGHT_TEST_DYNAMIC_DEPTH_INLINE': '1'}
    manifest.write_bytes(original.replace(b'name Diffuse_T1:0', b'name MapObjFixture:0'))
    try:
        static_inline, _ = run(3, test_env=static | inline, **receiver)
        dynamic_inline, inline_log = run(3, test_env=dynamic | inline, **receiver)
        unmarked, unmarked_log = run(3, test_env=dynamic | inline, receiver_fixture='dynamic-masks', **receiver)
        no_copy_env = dynamic | {'NORTHLIGHT_TEST_DYNAMIC_DEPTH_NO_COPY': '1'}
        _, writer_log = run(3, test_env=no_copy_env, receiver_fixture='writer', **receiver)
        _, stencil_off_log = run(3, test_env=dynamic, receiver_fixture='stencil-toggle-off', **receiver)
        _, stencil_on_log = run(3, test_env=no_copy_env, receiver_fixture='stencil-toggle-on', **receiver)
        mixed_receiver = dict(receiver, water_scene='mixed', water_snapshot=1)
        mixed_receiver_logs = [run(3, test_env=depth | {'NORTHLIGHT_TEST_MIXED_RECEIVER': '1'}, **mixed_receiver)[1]
                               for depth in (static, dynamic)]
    finally:
        manifest.write_bytes(original)
    assert 'RECEIVERMARK composite rooms=8 unlit=0 ok=1' in inline_log, inline_log[-3500:]
    assert static_inline[140][270] != static_inline[140][300], 'the draw after the inline effect did not render'
    assert dynamic_inline == static_inline, 'the draw after the receiver mark lost game depth state'
    assert 'DYNDEPTH clone' in unmarked_log, unmarked_log[-3500:]
    assert 'RECEIVERMARK composite' not in unmarked_log, 'receiver mark used unset dynamic stencil masks'
    assert unmarked[140][270] == static_inline[140][270], 'stencil mask fallback changed the following game draw'
    assert 'DYNDEPTH clone P=' not in writer_log, 'the writer case created an effect copy'
    assert 'RECEIVERMARK fallback=client-pipeline-writes-0x70' in writer_log, 'the game stencil writer went undetected'
    for mixed_log in mixed_receiver_logs:
        assert 'RECEIVERMARK composite rooms=8 unlit=0 ok=1' in mixed_log, mixed_log[-3500:]
        assert 'WATERSCENE captured prefix=mixed-secondary' in mixed_log, mixed_log[-3500:]
        assert 'WATERSCENE fallback' not in mixed_log, 'a marked receiver cost the water snapshot'
    assert 'RECEIVERMARK composite rooms=8 unlit=0 ok=1' in stencil_off_log, 'an unused stencil toggle switched the marks off'
    assert 'RECEIVERMARK fallback' not in stencil_off_log, stencil_off_log[-3500:]
    assert 'DYNDEPTH clone P=' not in stencil_on_log, 'the stencil toggle case created an effect copy'
    assert 'RECEIVERMARK fallback=client-pipeline-writes-0x70' in stencil_on_log, 'a draw that enabled stencil writes went undetected'
    restore_scene = dict(scene, reuse_world='submitted', world_inline=True, ao_debug=6)
    restore_knob = 'NORTHLIGHT_TEST_DYNAMIC_DEPTH_DEPTHLESS'
    unbound_control, _ = run(3, test_env=dynamic | {restore_knob: 'unbound-reissue'}, **restore_scene)
    unbound, unbound_log = run(3, test_env=dynamic | {restore_knob: 'unbound'}, **restore_scene)
    assert 'CONTACTAO first injection' in unbound_log, unbound_log[-3500:]
    assert unbound == unbound_control, 'world effects lost depth state set before the first pipeline bind'
    check_menu_weather_restore(dynamic)
    check_wmo_cavity(out / 'wmo-dynamic', exe, fixture_dir, shadowed=True, dynamic_depth=True, validation_logs=validation_logs)
    check_weather_textures(out / 'weather-dynamic', exe, fixture_dir, dynamic_depth=True, validation_logs=validation_logs)
    restored_control, _ = run(3, test_env=dynamic | {restore_knob: 'reissue'}, **restore_scene)
    before_restore = len(validation_logs)
    restored, restore_log = run(3, test_env=dynamic | {restore_knob: 'reuse'}, **restore_scene)
    assert 'CONTACTAO first injection' in restore_log and 'DYNDEPTH clone P=' in restore_log, restore_log[-3500:]
    if os.environ.get(vk_validation.KNOB):
        new_logs = validation_logs[before_restore:]
        assert len(new_logs) == 1, new_logs
        validation = new_logs[0].read_text(encoding='utf-8')
        assert vk_validation.summary(validation)['loaded'], 'Vulkan validation did not load'
        assert not re.search(r'VUID-vkCmdDraw-None-0784[345]', validation), 'world effects invalidated the next draw\'s depth state'
    assert restored == restored_control, 'the draw after a depthless bind lost its depth comparison'
    if stock_terrain := os.environ.get('NORTHLIGHT_TEST_STOCK_TERRAIN_SHADERS'):
        check_terrain_weather(out / 'dynamic-terrain', exe, fixture_dir, Path(stock_terrain), dynamic_depth=True, validation_logs=validation_logs)
    vk_validation.check_logs(validation_logs)
    sys.exit(0)

# Off: the layer loads and passes everything through.
pixels, log = run(0)
assert 'LAYER VK_LAYER_NORTHLIGHT loaded into' in log and 'vklayer-gpu.exe' in log, log[:400]
assert 'first injection' not in log, 'mode 0 injected a pass'
assert all(p == WHITE for row in pixels for p in row), 'mode 0 changed the frame'

compile_hdr_fixture(layer.glslang(None), fp.REPO, shaders)


def hdr_presentation_frame(profile):
    run(0, hdr_presentation=profile)
    image = out / f'hdr-{profile}.bgra'
    return image.read_bytes(), image.with_suffix('.bgra.fp16').read_bytes()


check_hdr_fixture(hdr_presentation_frame, W, H)

# The same Native additive fog math runs at the draw position. A later opaque
# draw in the same secondary still replaces its pixels, and an earlier depth
# writer still rejects covered particles.
layer.compile_spell_fog(layer.glslang(None), shaders, fixture=True)
spell_clear, _ = run(0, spell_fog='off')
spell_fogged, _ = run(0, spell_fog='on')
render_y = H//2
assert spell_clear[render_y][W*3//4][2] > spell_fogged[render_y][W*3//4][2] + 20
assert spell_clear[render_y][W//2] == spell_fogged[render_y][W//2], 'fogged draw crossed opaque depth'
assert spell_clear[render_y][W*3//16] == spell_fogged[render_y][W*3//16], 'fogged draw crossed the later opaque receiver'
assert all(a[3] == b[3] for row, control in zip(spell_fogged, spell_clear) for a, b in zip(row, control))

# Stock-client installs can share the Native Vulkan quality profile beside the executable.
profile_root = out / 'shared-quality'
profile_layer = profile_root / 'northlight'
profile_layer.mkdir(parents=True, exist_ok=True)
for name in ('northlight.vulkan.dll', 'northlight.vulkan.manifest.json'):
    copy2(fixture_dir / name, profile_layer / name)
pixels, log = run(3, directory=profile_layer, settings_root=profile_root, quality={'Effects': 0})
assert 'QUALITY shared profile preset=Quality' in log and 'VULKAN world effects disabled' in log, log[-1200:]
assert all(p == WHITE for row in pixels for p in row), 'shared Effects=0 changed the frame'

# Marker: the pass with five secondaries is taken for the world pass; magenta 160x160 at 48,48.
pixels, log = run(1)
assert 'MARKER first injection after world pass' in log and 'executes=5' in log, log[-600:]
assert pixels[100][100] == MAGENTA and pixels[48][48] == MAGENTA and pixels[H - 1][207] == MAGENTA

# Settings overlay: the layer records one clipped quad list onto an offscreen "swapchain" image through the
# present-time recording path (settings_overlay.inl); the fixture exe checks the read-back and the layer logs it.
# The app's own frame stays untouched.
pixels, log = run(0, overlay_draw=True)
selftest = re.search(r'OVERLAY selftest covered=(\d+) uncovered=(\d+) clippedOut=(\d+)', log)
assert selftest, log[-800:]
assert tuple(map(int, selftest.groups())) == (512, 128 * 64 - 512, 0), selftest.group(0)
assert all(p == WHITE for row in pixels for p in row), 'the overlay selftest changed the frame'

# First run: the shared settings files are created beside the (test) settings root, with D3D9 factory content.
fresh_root = out / 'fresh-settings-root'
if fresh_root.exists():
    shutil.rmtree(fresh_root)
_, log = run(1, directory=fixture_dir, settings_root=fresh_root, write_quality=False)
assert 'SETTINGS created northlight-quality.ini' in log and 'SETTINGS created northlight-renderer.ini' in log, log[-800:]
assert (fresh_root / 'northlight-quality.ini').read_text(encoding='ascii').count('Preset=Quality') == 1
assert (fresh_root / 'northlight-renderer.ini').is_file()
assert 'GATE evidence=none accepted=AO and bloom, Sky, haze, celestial and colour, Fog and atmosphere, Directional shadows' in log, log[-800:]
assert pixels[47][47] == WHITE and pixels[100][208] == WHITE and pixels[10][300] == WHITE

# Diagnostics=0 leaves the per-object and repeated trace lines out of the log. Startup, settings and one-off lines stay.
TRACES = ('PIPELINE ', 'PIPELINE_LAYOUT ', 'RENDER_PASS ', 'FRAMEBUFFER ', 'IMAGE ')
_, quiet_log = run(3, True, quality={'Diagnostics': 0})
_, traced_log = run(3, True, quality={'Diagnostics': 1})
quiet, traced = ([line.split('] ', 1)[-1] for line in text.splitlines()] for text in (quiet_log, traced_log))
for prefix in TRACES:
    assert any(line.startswith(prefix) for line in traced), f'Diagnostics=1 lost the {prefix}lines'
    assert not any(line.startswith(prefix) for line in quiet), f'Diagnostics=0 still logs {prefix}lines'
for text in ('LAYER VK_LAYER_NORTHLIGHT loaded', 'QUALITY shared profile', 'CONTACTAO first injection', 'DEVICE destroy'):
    assert text in quiet_log, f'Diagnostics=0 dropped {text}'

# An old northlight.debug.ini with feature keys, and no shared files: the files are created, the old values do nothing.
old_root = out / 'old-ao-ini'
if old_root.exists():
    shutil.rmtree(old_root)
old_layer = old_root / 'northlight'
old_layer.mkdir(parents=True)
for name in ('northlight.vulkan.dll', 'northlight.vulkan.manifest.json'):
    copy2(fixture_dir / name, old_layer / name)
(old_layer / 'northlight.debug.ini').write_text('aomethod = 3\nstaticshadows = 125\n', encoding='ascii')
_, log = run(3, directory=old_layer, settings_root=old_root, write_quality=False)
assert (old_root / 'northlight-quality.ini').is_file() and (old_root / 'northlight-renderer.ini').is_file(), log[-800:]
assert 'northlight.debug.ini: ignored (not a diagnostic setting): aomethod' in log, log[-800:]
assert 'northlight.debug.ini: ignored (not a diagnostic setting): staticshadows' in log, log[-800:]
assert re.search(r'CONTACTAO settings:.* aomethod=(?!3\b)\d', log) and 'STATICSUN active' not in log, log[-1600:]


# Contact AO with the fallback projection (no per-draw data here): darkens the background around the
# nearer box, leaves open background, the box face and the sky alone.
def luma(p):
    return min(p[:3])


def ring(pixels, inner, outer):
    """Background pixels whose distance to the box is in [inner, outer] (Chebyshev), below the sky."""
    x0, y0, x1, y1 = BOX
    for y in range(SKY_ROWS + outer, H):
        for x in range(W):
            d = max(x0 - x, x - (x1 - 1), y0 - y, y - (y1 - 1))
            if inner <= d <= outer:
                yield pixels[y][x]


pixels, log = run(3, live_projection=0)
assert 'CONTACTAO first injection after world pass' in log and 'executes=5' in log, log[-600:]
assert 'EFFECTHOST freed 1 frame(s) with view' in log, 'the effect host did not free its frame with the world views'
# The effect host timed each pass and logged the times when the device went.
timing = [line for line in log.splitlines() if 'EFFECTS gpu ms per pass (device destroyed, 1 world passes)' in line]
assert timing, log[-800:]
times = {name: float(ms) for name, ms in (item.rsplit(' ', 1) for item in timing[0].split(': ', 1)[1].split(', '))}
print(f'pass times (ms): {times}')
assert set(times) == {'ao masks', 'pre-ao copy', 'ao', 'ao filter', 'ao composite'}, times
assert all(0 <= ms < 50 for ms in times.values()), times
sky = [p for row in pixels[:SKY_ROWS - 8] for p in row]
assert all(p == WHITE for p in sky), f'sky darkened: min {min(map(luma, sky))}'
near_box = min(map(luma, ring(pixels, 1, 6)))
open_ground = min(luma(pixels[y][x]) for y in range(H - 20, H) for x in range(8))
box_face = min(luma(pixels[y][x]) for y in range(BOX[1] + 16, BOX[3] - 16) for x in range(BOX[0] + 16, BOX[2] - 16))
print(f'contact AO: next to the box {near_box}, open background {open_ground}, box face {box_face}')
assert near_box <= 245, 'no occlusion next to the nearer box'   # 239 on an RTX 3080: subtle by design
assert open_ground >= 250 and box_face >= 250, 'flat surfaces were darkened'
assert all(p[0] == p[1] == p[2] and p[3] == 255 for row in pixels for p in row), 'AO tinted the colour'

# Strength scales it: 200 percent is darker, 0 percent is a no-op.
pixels, _ = run(3, live_projection=0, ao_strength=200)
stronger = min(map(luma, ring(pixels, 1, 6)))
print(f'contact AO at 200 percent: next to the box {stronger}')
assert stronger <= near_box - 8, 'AO strength has no effect'
pixels, _ = run(3, live_projection=0, ao_strength=0)
assert all(luma(p) >= 254 for row in pixels for p in row), 'strength 0 still darkened the frame'

# Masks: the effect quad (left half) and the water quad (right half) keep AO off the ring around the box.
pixels, log = run(3, quads=True, live_projection=0, ao_strength=200)
assert 'class=fixedfunction' in log and 'class=liquid' in log, 'quad pipelines not classified'
assert 'MASKS no variant' not in log, log[-1500:]
assert 'water=1 effect=1' in log, [line for line in log.splitlines() if 'MASKS' in line]
masked = min(map(luma, ring(pixels, 1, 6)))
print(f'contact AO with the masks: next to the box {masked}')
assert masked >= 254, 'AO darkened pixels under the effect or water quad'
assert all(p == WHITE for row in pixels for p in row), 'the quads or the masks changed the frame'

# Without the masks the same frame is darkened again.
pixels, _ = run(3, quads=True, live_projection=0, ao_strength=200, masks=0)
assert min(map(luma, ring(pixels, 1, 6))) <= near_box, 'masks=0 still kept AO off'

# The effect host's scene copy (debug 8): AO at 200 percent, then the copy taken before it put back. The
# frame comes out unchanged only if the copy holds the scene.
pixels, log = run(3, live_projection=0, ao_strength=200, ao_debug=8)
assert 'scene copy back ' in log, log[-800:]
assert all(p == WHITE for row in pixels for p in row), 'the scene copy did not restore the frame'

# The depth inset (mode 2) through the host: raw depth in red, (1 - depth) * 40 in blue; background at .9.
pixels, log = run(2)
assert 'DEPTHVIEW first injection after world pass' in log, log[-600:]
inset = pixels[48 + 40][48 + 40]   # uv (.5, .89): background below the box
print(f'depth inset: {inset}')
assert inset[0] == 255 and inset[1] == 0 and 228 <= inset[2] <= 231 and inset[3] == 255, inset
assert pixels[47][47] == WHITE and pixels[48 + H // 4][48 + W // 4] == WHITE

# The world grid (mode 4) runs through the host; without a client camera it draws nothing.
pixels, log = run(4)
assert 'WORLDGRID first injection after world pass' in log, log[-600:]
assert all(p == WHITE for row in pixels for p in row), 'the grid drew without a camera'

# The mask view (debug 6): red effect coverage on the left, blue water on the right, nothing in the sky.
pixels, _ = run(3, quads=True, live_projection=0, ao_debug=6)
assert pixels[150][40] == (0, 0, 255, 255), pixels[150][40]
assert pixels[150][280] == (255, 0, 0, 255), pixels[150][280]
assert pixels[10][40] == (0, 0, 0, 255) and pixels[10][280] == (0, 0, 0, 255)
# Only explicit marker mode may paint a colour-only render pass.
pixels, _ = run(3, color_only=True)
assert all(pixel == WHITE for row in pixels for pixel in row), 'AO modified a pass without depth'

# Build mask variants on two devices and render again after destroying the first.
pixels, _ = run(3, quads=True, recreate=True, live_projection=0, ao_debug=6)
assert pixels[150][40] == (0, 0, 255, 255) and pixels[150][280] == (255, 0, 0, 255)

# The matched AO path: a recessed strip is a concave receiver for all methods, including HDAO (verified world: no bounce).
_ao_pairs = [(method, quality) for method in range(5) for quality in range(3)]
for (method, quality), (edited, log) in zip(
        _ao_pairs,
        run_parallel([(3, dict(ao_method=m, ao_quality=q, ao_strength=200, ao_groove=True, haze=0)) for m, q in _ao_pairs])):
    assert f'CONTACTAO path=matched method={method} quality={quality}' in log, (method, quality, log[-1200:])
    assert 'path=matched (see EFFECTHOST' not in log, (method, quality)
    assert min(luma(p) for row in edited[81:112] for p in row[154:166]) < 245, (method, quality)
    assert all(p == WHITE for row in edited[:SKY_ROWS - 2] for p in row), (method, quality)
    assert all(p[3] == 255 for row in edited for p in row), (method, quality)
    assert all(p[0] == p[1] == p[2] for row in edited for p in row), f'D3D9 AO tinted the colour {(method, quality)}'

# No verified world: the bounce term is on. The fixture has no coloured neighbour, so only the log, darkening and alpha are checked.
edited, log = run(3, ao_method=3, ao_quality=1, ao_strength=200, ao_groove=True, haze=0, world_ready=0)
assert 'CONTACTAO path=matched method=3 quality=1 bounce=0.12' in log, log[-1200:]
assert min(luma(p) for row in edited[81:112] for p in row[154:166]) < 245
assert all(p[3] == 255 for row in edited for p in row)
_, log = run(3, ao_method=3, ao_quality=1, ao_strength=200, ao_groove=True, haze=0)
assert 'bounce=0.00' in log, log[-1200:]

# Actor AO runs for method 3 quality 0, and method 2 quality 0 when radius < 3 (default 2); see src/core/ao_actor_policy.h.
_, log = run(3, actor_scene=True, ao_method=3, ao_quality=0, ao_strength=200)
assert 'AOACTOR active path=matched' in log, log[-1200:]
_, log = run(3, actor_scene=True, ao_method=2, ao_quality=0, ao_strength=200)
assert 'AOACTOR active path=matched' in log, log[-1200:]
_, log = run(3, actor_scene=True, ao_method=3, ao_quality=0, ao_strength=200, world_ready=0)
assert 'AOACTOR active' in log and 'bounce=0.12' in log, log[-1200:]
_actor_neg = ((0, 0), (1, 0), (4, 0), (3, 1))
for (method, quality), (_, log) in zip(
        _actor_neg,
        run_parallel([(3, dict(actor_scene=True, ao_method=m, ao_quality=q, ao_strength=200)) for m, q in _actor_neg])):
    assert 'CONTACTAO path=matched' in log and 'AOACTOR active' not in log, (method, quality, log[-1200:])

# Strength scales it; ContactAO 0 is a no-op.
lumas = {}
for strength in (100, 200):
    edited, _ = run(3, ao_method=3, ao_quality=1, ao_strength=strength, ao_groove=True, haze=0)
    lumas[strength] = min(luma(p) for row in edited[81:112] for p in row[154:166])
print(f'D3D9 AO groove luma: {lumas}')
assert lumas[200] < lumas[100], lumas
edited, log = run(3, ao_method=3, ao_quality=1, ao_strength=0, ao_groove=True, haze=0)
assert all(p == WHITE for row in edited for p in row), 'D3D9 AO at strength 0 changed the frame'
assert 'CONTACTAO path=matched' not in log, log[-1200:]

# Masks keep the D3D9 AO off the ring around the box.
pixels, log = run(3, quads=True, live_projection=0, ao_strength=200)
assert 'CONTACTAO path=matched' in log and 'water=1 effect=1' in log, log[-1500:]
assert min(map(luma, ring(pixels, 1, 6))) >= 254, 'D3D9 AO darkened pixels under the effect or water quad'
assert all(p == WHITE for row in pixels for p in row), 'the quads or the masks changed the frame (matched)'

# Matched debug 8: the scene copy put back leaves the frame unchanged.
pixels, log = run(3, live_projection=0, ao_strength=200, ao_debug=8)
assert 'scene copy back ' in log, log[-800:]
assert all(p == WHITE for row in pixels for p in row), 'the matched scene copy did not restore the frame'

# Debug views 1-7 run on the matched path: no failed pass, and each shows something other than the plain scene.
debug_views = {}
for view, (pixels, log) in zip(
        range(1, 8),
        run_parallel([(3, dict(ao_strength=200, ao_debug=v, haze=0,
                               **(dict(ao_groove=True) if v in (1, 4, 5) else dict(quads=True, live_projection=0))))
                      for v in range(1, 8)])):
    assert 'CONTACTAO a pass could not be recorded' not in log, (view, log[-1200:])
    assert any(p != WHITE for row in pixels for p in row), f'debug view {view} left the plain scene'
    debug_views[view] = pixels
assert len({str(v) for v in debug_views.values()}) == 7, 'two AO debug views drew the same image'

# Attachment-only view (no sampled world colour, not full SDR): no pre-AO copy, so no AO and no failure log.
edited, log = run(3, attachment_only_view=True, ao_method=3, ao_quality=1, ao_strength=200, ao_groove=True, haze=0)
assert 'path=matched' not in log and 'CONTACTAO a pass could not be recorded' not in log, log[-1200:]

# Native fragment discard and strict depth equality bound actor ownership.
mask, log = run(3, actor_scene=True, ao_debug=9, recreate=True)
BLACK = (0, 0, 0, 255)
assert mask[96][230] == WHITE and mask[130][230] == WHITE, (mask[96][230], mask[130][230])
assert mask[105][230] == BLACK, 'alpha-tested actor coverage escaped its material'
assert mask[112][230] == BLACK, 'actor mask ignored the final depth'
assert mask[96][48] == BLACK and mask[35][230] == BLACK, 'rigid or sky pixels entered the actor mask'
assert 'actor mask view' in log, log[-1200:]
# An inline world pass can rely on the draw records the primary bound before it began.
inline_mask, log = run(3, actor_scene=True, ao_debug=9, reuse_world='submitted', world_inline=True)
assert 'actor mask view' in log, log[-1200:]
assert inline_mask[96][230] == WHITE and inline_mask[130][230] == WHITE, 'an inline world pass lost its actors from the mask'
assert inline_mask[105][230] == BLACK and inline_mask[96][48] == BLACK, 'inline actor mask ignored its material or bounds'
indirect, log = run(3, actor_scene='indirect', ao_debug=9, recreate=True)
assert 'AOACTOR indirect replay batches=1' in log, log[-1200:]
assert indirect[96][230] == WHITE and indirect[130][230] == WHITE, 'missing indirect actor'
assert all(indirect[y][x] == BLACK for y, x in ((105, 230), (112, 230), (96, 48), (96, 112), (96, 280))), (
    'indirect replay ignored alpha, final depth, rigid ownership, the legacy zero record or GPU draw count')
_actor_ao_pairs = [(scene, method) for scene in ('direct', 'indirect') for method in (2, 3)]
_actor_ao_res = run_parallel([
    item for scene, method in _actor_ao_pairs for item in (
        (3, dict(actor_scene=scene, ao_method=method, masks=0, ao_strength=200)),
        (3, dict(actor_scene=scene, ao_method=method, ao_strength=200)),
    )
])
for idx, (scene, method) in enumerate(_actor_ao_pairs):
    baseline, log = _actor_ao_res[idx * 2]
    assert 'AOACTOR active' not in log, log[-1200:]
    corrected, log = _actor_ao_res[idx * 2 + 1]
    assert f'AOACTOR active path=matched method={method} draws=1' in log and 'actor ao prepare' in log, log[-1200:]
    recovered = sum(luma(corrected[y][x]) > luma(baseline[y][x]) for y in range(90, 139) for x in range(214, 247))
    print(f'{scene} actor AO method={method}: {recovered} brighter pixels near the silhouette')
    assert recovered > 0, (scene, method)
    assert all(a[3] == b[3] for row_a, row_b in zip(baseline, corrected) for a, b in zip(row_a, row_b)), (scene, method)

# Exercise the player pass on the GPU with a known camera, fog colour and range.
# Only this second build can supply the frame inputs normally read from the game.
check_wmo_cavity(out, exe, fixture_dir, validation_logs=validation_logs)
check_wmo_cavity(out / 'wmo-shadowed', exe, fixture_dir, shadowed=True, validation_logs=validation_logs)
check_blob_decal(out, exe, fixture_dir, validation_logs=validation_logs)
check_weather_textures(out, exe, fixture_dir, validation_logs=validation_logs)
if stock_terrain := os.environ.get('NORTHLIGHT_TEST_STOCK_TERRAIN_SHADERS'):
    check_terrain_weather(out / 'terrain-production', exe, layer_dir, Path(stock_terrain), validation_logs=validation_logs)
    check_terrain_weather(out / 'terrain-fixture', exe, fixture_dir, Path(stock_terrain), auto_fixture=True, validation_logs=validation_logs)


def water_snapshot_frame(scene, enabled, view=None):
    return run(3, directory=fixture_dir, water_scene=scene, water_view=view,
               water_snapshot=int(enabled), ao_strength=0, haze=0)


def check_water_pixel(actual, expected):
    assert all(abs(a - e) <= 1 for a, e in zip(actual, expected)), (actual, expected)


for scene in ('ready', 'mixed'):
    stock, _ = water_snapshot_frame(scene, False)
    resumed, log = water_snapshot_frame(scene, True)
    assert stock == resumed, f'{scene}: the resumed native world changed color'
    mode = 'secondary-boundary' if scene == 'ready' else 'mixed-secondary'
    assert f'WATERSCENE captured prefix={mode}' in log and 'WATERSCENE released 1 command-buffer snapshot(s)' in log
    before_color, _ = water_snapshot_frame(scene, True, 'color')
    before_depth, _ = water_snapshot_frame(scene, True, 'depth')
    y = H - 15
    for x in (W // 4, W * 3 // 4):
        check_water_pixel(before_color[y][x], (191, 128, 64, 255))
        check_water_pixel(before_depth[y][x], (0, 0, 204, 255))
    check_water_pixel(before_depth[H // 8][W // 2], (0, 0, 255, 255))
    check_water_pixel(stock[y][W * 3 // 4], (128, 64, 191, 255))
    check_water_pixel(stock[H * 9 // 16][W // 4], (77, 230, 26, 255))
    check_water_pixel(stock[H * 9 // 16][W * 3 // 4], (128, 64, 191, 255))
    print(f'{scene}: retained pre-water color and depth exclude the resumed liquid draw')

fallback, log = water_snapshot_frame('no-resume', True, 'color')
assert 'WATERSCENE captured' not in log and fallback == water_snapshot_frame('no-resume', False)[0]


check_water_split(run)


def tideglass_surface_frame(scene, enabled):
    return run(3, directory=fixture_dir, water_scene=scene, haze_scene='tideglass-surface',
               tideglass_surface=int(enabled), ao_strength=0, haze=0, depth_max=1)


for scene in ('surface', 'surface-mixed', 'surface-subpixel', 'surface-ghost'):
    stock, _ = tideglass_surface_frame(scene, False)
    surfaced, log = tideglass_surface_frame(scene, True)
    assert 'TIDEGLASS surface active material=water prefix=verified' in log, log[-2400:]
    wet_x, wet_y = 242, 165
    assert stock[wet_y][wet_x][:3] != surfaced[wet_y][wet_x][:3], (scene, stock[wet_y][wet_x], surfaced[wet_y][wet_x])
    assert stock[wet_y][wet_x][3] < 255, 'the wet pixel must exercise nonopaque alpha'
    assert all(a[3] == b[3] for a_row, b_row in zip(stock, surfaced) for a, b in zip(a_row, b_row))
    for label, x, y in (('sky', 252, 22), ('dry', 56, 156), ('liquid shader discard', 221, 130),
                        ('opaque foreground', 204, 148), ('transparent overlay', 270, 139)):
        assert stock[y][x] == surfaced[y][x], (scene, label, stock[y][x], surfaced[y][x])
    print(f'{scene}: visible water changes RGB and preserves alpha, discard, opaque foreground and transparent overlay')

# A depth test alone can hide the water beneath the ghost. Verify the
# 45% foreground independently, including its exclusion from actor AO.
ghost_scene = dict(directory=fixture_dir, water_scene='surface-ghost', haze_scene='tideglass-surface',
                   tideglass_surface=0, haze=0, depth_max=1)
effect, _ = run(3, ao_debug=6, **ghost_scene)
actors, _ = run(3, ao_debug=9, **ghost_scene)
assert abs(effect[139][270][2] - 115) <= 1, effect[139][270]
assert actors[139][270] == BLACK, actors[139][270]

# At 317 yards the fixture's native visibility has reached zero. The visible
# liquid must get the same RGB endpoint, then receive the world volume once.
water_root = out / 'distant-water'
water_root.mkdir(exist_ok=True)
water_options = dict(directory=fixture_dir, settings_root=water_root, water_scene='surface-distant',
                     haze_scene='tideglass-surface', tideglass_surface=1, ao_strength=0, haze=0, depth_max=1)
(water_root/'water.ini').write_text(
    '[Water]\nEnable=1\nSurface=1\nAnimationSeconds=2.75\nTestRain=0\nWaterAtmosphere=2\nWaterGameFog=1\n', encoding='ascii')
clear_water, _ = run(3, **dict(water_options, tideglass_surface=0))
pixels, log = run(3, **water_options)
assert 'TIDEGLASS surface active' in log, log[-2400:]
wet = pixels[165][242]
assert all(abs(a-b)<=1 for a,b in zip(wet[:3], (166,102,51))), wet
assert wet[:3]!=clear_water[165][242][:3] and wet[3]==clear_water[165][242][3]
for x,y in ((221,130),(204,148),(270,139)):
    assert pixels[y][x]==clear_water[y][x], (x,y,pixels[y][x],clear_water[y][x])
volume_water, log = run(3, worldfog=1, **water_options)
assert volume_water[165][242][:3]!=wet[:3] and volume_water[165][242][3]==wet[3], (wet,volume_water[165][242],log[-1200:])
# The transparent overlay (alpha .45) is fogged by the share it does not cover (the opaque quad pixels stay unfogged above).
assert volume_water[139][270][:3]!=pixels[139][270][:3] and volume_water[139][270][3]==pixels[139][270][3], (volume_water[139][270], pixels[139][270], log[-1500:])
print('Distant water reaches native fog colour and receives the world volume, fading under partly covering overlays')

# Stock water (no Tideglass surface) writes its own depth. The world volume must fog it like any other
# surface at that depth instead of leaving it bright against the fogged scene behind.
stock_options = dict(water_options, tideglass_surface=0)
stock_clear, _ = run(3, **stock_options)
stock_fogged, log = run(3, worldfog=1, **stock_options)
assert 'WORLDFOG active' in log, log[-1200:]
assert stock_fogged[165][242][:3] != stock_clear[165][242][:3] and stock_fogged[165][242][3] == stock_clear[165][242][3], (
    'stock water stayed unfogged', stock_clear[165][242], stock_fogged[165][242])
for x, y in ((221, 130), (204, 148)):
    assert stock_fogged[y][x][3] == stock_clear[y][x][3], (x, y)
print('Stock water without a Tideglass surface receives the world volume')

# Use the same render pass for magma, ordinary water and blended effects.
magma_layer = out/'tideglass-magma'/'layer'
magma_layer.mkdir(parents=True, exist_ok=True)
for name in ('northlight.vulkan.dll', 'northlight.vulkan.manifest.json'):
    copy2(fixture_dir/name, magma_layer/name)
(magma_layer.parent/'water.ini').write_text(
    '[Water]\nEnable = 1\nSurface = 1\nAnimationSeconds = 2.75\nTestRain = 0\n', encoding='ascii')
# The magma quad stands upright, so its archive cell slopes through the whole view.
write_liquids(magma_layer.parent/'northlight-liquids-d3d11.bin', ((2, -50, 50, (-8, 90)),))
magma_options = dict(directory=magma_layer, water_scene='magma-receiver', haze_scene='tideglass-surface',
                     test_env={'NORTHLIGHT_TEST_LIQUID_MEDIA_WAIT': '5000'},
                     tideglass_surface=1, ao_strength=0, haze=0, depth_max=1)
magma_off, _ = run(3, **magma_options)
magma, magma_log = run(3, magma_receiver_view=1, tideglass_magma=1, **magma_options)
assert 'TIDEGLASS magma receiver active material=magma draws=1 prefix=verified' in magma_log, magma_log[-2400:]
assert magma[161][90] == (255,0,115,magma_off[161][90][3])
assert len([(x,y) for y in range(H) for x in range(W) if magma[y][x] != magma_off[y][x]]) > 3000
assert all(magma[y][W//2:] == magma_off[y][W//2:] for y in range(H))
for x,y in ((55,20),(116,130),(40,135),(250,165)):
    assert magma[y][x] == magma_off[y][x], (x,y,magma[y][x],magma_off[y][x])
assert all(a[3] == b[3] for row, control in zip(magma, magma_off) for a,b in zip(row, control))
print('Tideglass magma receiver: typed depth passed; water, sky, native discard and transparent pixels stayed unchanged')

mixed_magma_options = dict(magma_options, water_scene='magma-receiver-mixed')
mixed_magma, _ = run(3, magma_receiver_view=1, tideglass_magma=1, **mixed_magma_options)
bracketed_magma, bracket_log = run(3, magma_receiver_view=1, tideglass_magma_bracket=1, **mixed_magma_options)
assert 'TIDEGLASS magma native depth bracket captured draws=1' in bracket_log, bracket_log[-2400:]
assert 'TIDEGLASS magma receiver validates causal depth and projected coverage' in bracket_log
assert bracketed_magma == mixed_magma == magma, 'native depth bracket changed the visible typed receiver or admitted a foreground occluder'
print('Tideglass magma bracket: exact projected raster and native depth-before/after recover only the visible receiver')

native_colour, native_colour_log = run(3, magma_receiver_view=5, tideglass_magma_bracket=1, **mixed_magma_options)
assert 'TIDEGLASS magma witness active source=native-block-colour classification=full-frame' in native_colour_log
assert native_colour[161][90][:2] == (255,255) and native_colour[161][90][2] > 16, native_colour[161][90]
equal_magma_options = dict(magma_options, water_scene='magma-receiver-mixed-equal-colour')
equal_colour, _ = run(3, magma_receiver_view=5, tideglass_magma_bracket=1, **equal_magma_options)
assert equal_colour[161][90][:2] == (255,0) and equal_colour[161][90][2] > 16, equal_colour[161][90]
equal_owner, _ = run(3, magma_receiver_view=1, tideglass_magma_bracket=1, **equal_magma_options)
assert equal_owner[161][90][:3] != (255,0,115), equal_owner[161][90]
print('Tideglass magma witness: visible native color writes can be identified without admitting equal-depth pixels')

halo, halo_log = run(3, magma_receiver_view=2, tideglass_magma=1, **magma_options)
assert 'TIDEGLASS magma halo prepared 80x45 source=typed-receiver' in halo_log, halo_log[-2400:]
assert halo[161][90][2] == 255 and 91 <= halo[161][90][1] <= 95, halo[161][90]
assert all(halo[y][W//2:] == magma_off[y][W//2:] for y in range(H))
for x,y in ((55,20),(116,130),(40,135),(250,165)):
    assert halo[y][x] == magma_off[y][x]
assert all(a[3] == b[3] for row, control in zip(halo, magma_off) for a,b in zip(row, control))
print('Tideglass magma halo: Native kernel reconstructed occupied depth at quarter resolution')

glowing_magma, glow_log = run(3, tideglass_magma_glow=1, **magma_options)
assert 'TIDEGLASS magma glow active source=Native shore=screen haloLevels=7' in glow_log, glow_log[-2400:]
glow_pixels = [(x,y) for y in range(H) for x in range(W) if glowing_magma[y][x] != magma_off[y][x]]
assert glow_pixels, 'the Native glow did not affect any adjacent receiver pixels'
assert all(magma[y][x] == magma_off[y][x] for x,y in glow_pixels), 'scene glow painted magma itself'
assert all(glowing_magma[y][x][3] == magma_off[y][x][3] for x,y in glow_pixels)
for x,y in ((55,20),(40,135),(250,165),(270,139)):
    assert glowing_magma[y][x] == magma_off[y][x], (x,y,glowing_magma[y][x],magma_off[y][x])
print(f'Tideglass stock screen magma glow: {len(glow_pixels)} adjacent opaque pixels lit')

shaded_magma, shade_log = run(3, tideglass_magma_shade=1, magma_shade_sequence=1, **magma_options)
assert shade_log.count('TIDEGLASS magma pattern textures allocated') == 1, shade_log[-2400:]
assert shade_log.count('TIDEGLASS magma patterns baked cells=1024 slope=1024 noise=512 foam=1024 flow=512') == 1, shade_log[-2400:]
assert 'TIDEGLASS magma patterns resident: reuse device textures' in shade_log, shade_log[-2400:]
assert 'TIDEGLASS magma shade active source=Native patterns=authored' in shade_log, shade_log[-2400:]
magma_frame_path = out/'frame-mode3.bgra'
assert magma_frame_path.read_bytes() == (out/'frame-mode3.bgra.magma-reuse').read_bytes(), 'magma bake reuse changed pixels'
changed_shade = [(x,y) for y in range(H) for x in range(W) if shaded_magma[y][x] != magma_off[y][x]]
assert len(changed_shade) > 3000
assert all(magma[y][x] == (255,0,115,magma_off[y][x][3]) for x,y in changed_shade)
assert all(shaded_magma[y][x][3] == magma_off[y][x][3] for x,y in changed_shade)
print(f'Tideglass Native magma shade: {len(changed_shade)} admitted pixels shaded and the authored bake reused')
assert len({shaded_magma[y][x][:3] for x,y in changed_shade}) > 8

bracketed_shade, _ = run(3, tideglass_magma_shade=1, tideglass_magma_bracket=1, **mixed_magma_options)
assert bracketed_shade == shaded_magma, 'native depth bracket wrote outside the exact-depth fixture receiver'

combined_magma, _ = run(3, tideglass_magma_shade=1, tideglass_magma_glow=1, **magma_options)
assert all(combined_magma[y][x] == (shaded_magma[y][x] if shaded_magma[y][x] != magma_off[y][x] else glowing_magma[y][x])
           for y in range(H) for x in range(W)), 'magma shade and adjacent glow disagree when combined'

unshaded_witness, _ = run(3, magma_receiver_view=3, tideglass_magma=1, **magma_options)
shade_witness, witness_log = run(3, magma_receiver_view=3, tideglass_magma_shade=1, **magma_options)
assert 'TIDEGLASS magma witness active source=before-after-world classification=full-frame' in witness_log, witness_log[-2400:]
for x,y in changed_shade:
    before, after = magma_off[y][x], shaded_magma[y][x]
    delta = max(abs(a-b) for a,b in zip(before[:3], after[:3]))
    assert unshaded_witness[y][x] == (255,255,0,before[3]), (x,y,unshaded_witness[y][x])
    assert shade_witness[y][x] == (255,255,delta,before[3]), (x,y,shade_witness[y][x],delta)
assert all(a[:3] == (0,0,0) for row in shade_witness for a in row[W//2:])
print('Tideglass magma witness: the encoded same-frame RGB delta matches every changed receiver pixel')

projected_magma, projected_log = run(3, magma_receiver_view=4, tideglass_magma_shade=1, **magma_options)
assert 'TIDEGLASS magma witness active source=projected-coverage classification=full-frame' in projected_log
assert 'TIDEGLASS magma shade active' not in projected_log
assert projected_magma[161][90][:3] == (255,255,255) and projected_magma[20][55][:3] == (0,0,0)
assert sum(px[:3] == (255,255,255) for row in projected_magma for px in row) > len(changed_shade)
print('Tideglass magma witness: projected coverage is distinct from the final depth-qualified receiver')

retried_magma, retry_log = run(3, tideglass_magma_shade=1, magma_shade_sequence=2, **magma_options)
assert retry_log.count('TIDEGLASS magma pattern textures allocated') == 1
assert retry_log.count('TIDEGLASS magma patterns baked cells=1024 slope=1024 noise=512 foam=1024 flow=512') == 2
assert 'TIDEGLASS magma patterns resident: reuse device textures' in retry_log
assert retried_magma == shaded_magma, 'abandoning a magma bake affected the next submitted frame'
assert magma_frame_path.read_bytes() == (out/'frame-mode3.bgra.magma-reuse').read_bytes()
print('Tideglass magma bake: an abandoned recording rebuilt and then reused the exact patterns')
queued_magma, queue_log = run(3, tideglass_magma_shade=1, magma_shade_sequence=3, **magma_options)
assert queued_magma == shaded_magma
assert magma_frame_path.read_bytes() == (out/'frame-mode3.bgra.magma-reuse').read_bytes()
if re.search(r'queue family=\d+ count=2', queue_log):
    assert queue_log.count('TIDEGLASS magma pattern textures allocated') == 1
    assert queue_log.count('TIDEGLASS magma patterns baked cells=1024') == 1
    assert 'TIDEGLASS magma patterns published producer queue=' in queue_log
    assert 'TIDEGLASS magma patterns synchronized consumer queue=' in queue_log
    print('Tideglass magma bake: a second graphics queue reused identical output with timeline synchronization')

def wake_frame(enabled):
    return run(3, directory=fixture_dir, water_scene='reflection', haze_scene='tideglass-surface',
               tideglass_surface=1, tideglass_wakes=int(enabled), ao_strength=0, haze=0, depth_max=1)

wake_off, wake_off_log = wake_frame(False)
wake_on, wake_on_log = wake_frame(True)
assert 'TIDEGLASS ship wakes active' not in wake_off_log
assert 'TIDEGLASS ship wakes active' in wake_on_log
changed_wake = sum(px[:3] != ref[:3] for row, control in zip(wake_on, wake_off) for px, ref in zip(row, control))
assert 20 < changed_wake < W*H//2, f'Tideglass wakes affected {changed_wake} pixels'
assert wake_on[:SKY_ROWS] == wake_off[:SKY_ROWS]
assert all(px[3] == ref[3] for row, control in zip(wake_on, wake_off) for px, ref in zip(row, control))
print(f'Tideglass ship wakes changed {changed_wake} water pixels with sky and alpha preserved')

stock, _ = tideglass_surface_frame('surface-no-resume', False)
fallback, log = tideglass_surface_frame('surface-no-resume', True)
assert fallback == stock and 'TIDEGLASS surface active' not in log


rain_layer = out / 'tideglass-rain' / 'layer'
rain_layer.mkdir(parents=True, exist_ok=True)
for name in ('northlight.vulkan.dll', 'northlight.vulkan.manifest.json'):
    copy2(fixture_dir / name, rain_layer / name)


def water_rings_frame(pose, test_rain):
    (rain_layer.parent / 'water.ini').write_text(
        '[Water]\nEnable = 1\nSurface = 1\nAnimationSeconds = 2.75\nWaveStrength = .35\n'
        f'RainRingStrength = 10\nTestRain = {test_rain}\n', encoding='ascii')
    return run(3, directory=rain_layer, water_scene='reflection', haze_scene=pose, tideglass_surface=1,
               ao_strength=0, haze=0, rainfog=0, rain_lens=0, depth_max=1)


dry_water, dry_log = water_rings_frame('tideglass-surface', -1)
wet_water, wet_log = water_rings_frame('rain-haze', -1)
forced_dry, forced_dry_log = water_rings_frame('rain-haze', 0)
marker = 'TIDEGLASS rain rings active'
assert 'TIDEGLASS surface active material=water prefix=verified' in dry_log and marker not in dry_log
assert f'{marker} model=analytic intensity=1.000' in wet_log, wet_log[-1800:]
assert forced_dry == dry_water and marker not in forced_dry_log
assert all(a[3] == b[3] for a_row, b_row in zip(dry_water, wet_water) for a, b in zip(a_row, b_row))
changes = [(x, y) for y in range(H) for x in range(W) if dry_water[y][x][:3] != wet_water[y][x][:3]]
assert len(changes) > 25 and all(9 <= x <= 310 and 106 <= y <= 178 for x, y in changes)
print(f'Analytic Tideglass rain rings changed {len(changes)} visible water pixels with fog and the rain lens off')


def tideglass_reflection_frame(enabled, debug=0):
    return run(3, directory=fixture_dir, water_scene='reflection', haze_scene='tideglass-surface',
               tideglass_surface=1, tideglass_reflections=int(enabled), tideglass_reflection_view=debug,
               ao_strength=0, haze=0, depth_max=1)


reflection_off, reflection_off_log = tideglass_reflection_frame(False)
reflection_on, reflection_on_log = tideglass_reflection_frame(True)
reflection_debug, _ = tideglass_reflection_frame(True, debug=1)
assert 'TIDEGLASS reflections active mode=screen-space' not in reflection_off_log
assert 'TIDEGLASS reflections active mode=screen-space' in reflection_on_log, reflection_on_log[-1500:]
green_hits = [(x, y) for y in range(H * 3 // 5, H) for x in range(W)
              if reflection_debug[y][x][0] <= 2 and reflection_debug[y][x][2] <= 2
              and 174 <= reflection_debug[y][x][1] <= 181]
changed_hits = sum(reflection_off[y][x] != reflection_on[y][x] for x, y in green_hits)
assert len(green_hits) > 40 and changed_hits > 40, (len(green_hits), changed_hits)
assert all(a[3] == b[3] for row_a, row_b in zip(reflection_off, reflection_on) for a, b in zip(row_a, row_b))
print(f'Tideglass screen reflection: {len(green_hits)} visible scenery hit pixels, {changed_hits} changed final pixels')

# Use the asynchronously loaded archive for the same current-map selection as
# the stock layer. Two pools share the verified ordinary-water snapshot.
plane_layer = out / 'tideglass-receiver' / 'layer'
plane_layer.mkdir(parents=True, exist_ok=True)
for name in ('northlight.vulkan.dll', 'northlight.vulkan.manifest.json'):
    copy2(fixture_dir / name, plane_layer / name)
(plane_layer.parent / 'water.ini').write_text(
    '[Water]\nEnable = 1\nSurface = 1\nAnimationSeconds = 2.75\nTestRain = 0\n', encoding='ascii')


def receiver_archive(height):
    # The fixture camera faces world X from the map origin. A WMO water cell
    # eight yards ahead spans the boundary between the two map tiles.
    raw = struct.pack('<BB13f', 255, 1, -12, 4, -4, height, 14, -4, height,
                      4, 4, height, 14, 4, height)
    packed = zlib.compress(raw)
    header = struct.pack('<8sQI', b'NLLIQ12', 20+len(packed), 2)
    directory = b''.join(struct.pack('<BBBQII', 8, x, 31, 20, len(packed), len(raw))+b'kalimdor' for x in (31, 32))
    (plane_layer.parent / 'northlight-liquids-d3d11.bin').write_bytes(header+packed+directory)


plane_options = dict(directory=plane_layer, water_scene='reflection-pools', haze_scene='tideglass-surface',
                     tideglass_surface=1, tideglass_reflections=1, ao_strength=0, haze=0, depth_max=1)
unchanged_pools, _ = run(3, **plane_options)
coverage = []
for height in (-1, -3, -2):
    receiver_archive(height)
    picture, log = run(3, receiver_plane=True, **plane_options)
    assert f'TIDEGLASS receiver plane fixture height={height:.3f}' in log, log[-2400:]
    changed = [(x,y) for y in range(H) for x in range(W) if picture[y][x] != unchanged_pools[y][x]]
    if height == -2:
        assert not changed, f'a plane with no matching receiver changed {len(changed)} pixels'
        continue
    assert len(changed) > 400, f'only {len(changed)} pixels matched the plane at {height} yards'
    assert all(9 <= x <= 310 and H*.59 <= y+.5 < H*.99 and (x < W//2 if height == -1 else x > W//2) for x,y in changed)
    assert all(picture[y][x] == (255,0,255,unchanged_pools[y][x][3]) for x,y in changed)
    coverage.append(len(changed))
print(f'Tideglass receiver planes selected {coverage} pixels in separate pools; the unmatched plane preserved every pixel')


check_tideglass_liquids(run, fixture_dir, out / 'tideglass-liquids')
check_tideglass_surface_controls(run, fixture_dir, out / 'tideglass-surface-controls')


def underwater_frame(medium, enabled):
    return run(3, directory=fixture_dir, haze_scene='underwater', quads=True, underwater_medium=medium,
               tideglass_underwater=int(enabled), ao_strength=0, haze=0)


dry, dry_log = underwater_frame('dry', True)
off, _ = underwater_frame('water', False)
assert dry == off and 'TIDEGLASS underwater active' not in dry_log
for medium in ('water', 'slime'):
    submerged, log = underwater_frame(medium, True)
    assert f'TIDEGLASS underwater active medium={medium}' in log, log[-1600:]
    y = H - 12
    blue, green, red, _ = submerged[y][W * 3 // 4]
    assert (blue > red if medium == 'water' else green > blue), (medium, blue, green, red)
    assert submerged[y][W * 3 // 4] != dry[y][W * 3 // 4]
    assert submerged[y][W // 4] == dry[y][W // 4], (medium, 'effect mask')
    assert all(a[3] == b[3] for row_a, row_b in zip(submerged, dry) for a, b in zip(row_a, row_b)), medium
    print(f'Tideglass under {medium}: absorption, masks and alpha verified')


def haze_frame(pose='level', strength=100, quads=False, **options):
    return run(3, directory=fixture_dir, haze_scene=pose, ao_strength=0, haze=strength, quads=quads, **options)[0]


base = haze_frame(strength=0)
hazed = haze_frame()
ground = hazed[H - 10][W // 2]
assert ground[0] > ground[1] > ground[2] and ground[2] < 200, ground
assert hazed[H // 2][W // 2] == base[H // 2][W // 2], 'haze reached the near box'
assert hazed[5][W // 2][2] > ground[2] + 35, ('the distant sky band ignores world elevation', hazed[5][W // 2], ground, base[5][W // 2], base[H - 10][W // 2])
assert all(p[3] == b[3] == 96 for row, src in zip(hazed, base) for p, b in zip(row, src)), 'haze changed world alpha'
rolled = haze_frame('roll')
assert rolled[H // 2][W - 15][2] > rolled[H // 2][15][2] + 35, 'the haze band did not roll with the camera'
for missing in ('no-camera', 'no-sky', 'stale-rows'):
    assert haze_frame(missing) == base, f'haze used invalid frame inputs: {missing}'
masked, clear = haze_frame(quads=True), haze_frame(strength=0, quads=True)
assert masked[H - 10][W // 8] == clear[H - 10][W // 8], 'haze tinted a transparent effect'
# Liquid writes its own depth, so it is hazed like the world behind it (it used to stay bright through the haze).
assert masked[H - 10][7 * W // 8][:3] != clear[H - 10][7 * W // 8][:3] and masked[H - 10][7 * W // 8][3] == clear[H - 10][7 * W // 8][3], 'haze skipped liquid'
assert masked[SKY_ROWS - 2][W // 2] == hazed[SKY_ROWS - 2][W // 2]
assert masked[SKY_ROWS - 2][W // 2] != clear[SKY_ROWS - 2][W // 2], 'haze did not execute alongside the masks'
assert haze_frame(quads=True, masks=0) == clear, 'haze ran without mask evidence'
assert haze_frame(hazeterrain=0)[H - 10][W // 2] == base[H - 10][W // 2]
assert haze_frame(hazeterrain=0)[5][W // 2] == hazed[5][W // 2]
assert haze_frame('haze-ramp', hazestart=95)[H - 10][W // 2][0] > haze_frame('haze-ramp')[H - 10][W // 2][0]
assert haze_frame(hazeband=15)[5][W // 2][0] < hazed[5][W // 2][0]
solar = haze_frame('haze-solar')
assert haze_frame('haze-solar', hazesolar=0) == hazed, 'disabled solar lift changed haze'
solar_row = H - 10
lift_toward = solar[solar_row][-8][0] - hazed[solar_row][-8][0]
lift_away = solar[solar_row][1][0] - hazed[solar_row][1][0]
assert lift_toward > lift_away + 3, 'solar lift missed the sun azimuth'
edge = haze_frame('haze-edge')
assert haze_frame('haze-edge', hazeedge=0) == hazed
assert edge[SKY_ROWS - 2][W // 2][0] > hazed[SKY_ROWS - 2][W // 2][0], 'the terrain horizon did not lower the haze band'
wet_haze = haze_frame('rain-haze', rainfog=2)
assert haze_frame('rain-haze', rainfog=0) == hazed
assert wet_haze[H - 10][W // 2][0] < ground[0], 'rain did not increase haze optical depth'
assert all(a[3] == b[3] == 96 for first, second in zip(wet_haze, hazed) for a, b in zip(first, second))

# Shared volume and depth-aware upsample, with both transparent classes protected.
def fog_frame(pose='level', enabled=1, **options):
    return run(3, directory=fixture_dir, haze_scene=pose, ao_strength=0, haze=0, worldfog=enabled, **options)


# Use the actual 0..0.94 geometry viewport and the separate horizon viewport.
# This also exercises profile selection and the exclusion of conventional haze.
ridge, ridge_log = fog_frame('night-ridge', celestialeffects=1, celestialstyle=1)
control, _ = fog_frame('night-ridge', celestialeffects=1, celestialstyle=0)
assert 'WORLDFOG active' in ridge_log and 'HORIZONHAZE active' not in ridge_log
land, seam, mountain, rim = (ridge[H // 2][i * W // 8] for i in (1, 3, 5, 7))
assert all(abs(a - b) <= 4 for a, b in zip(land, seam)) and land[1] + 8 < mountain[1] and rim[1] > land[1], (land, seam, mountain, rim)
assert land != control[H // 2][W // 8] and ridge[5] == control[5]
assert all(p[3] == 96 for row in ridge for p in row)

unfogged, clear_log = fog_frame(enabled=0)
fogged, fog_log = fog_frame()
assert 'WORLDFOG active' in fog_log and 'WORLDFOG active' not in clear_log
assert 'WORLDFOG depth filter active' in fog_log and 'WORLDFOG depth filter active' not in clear_log
curve_frame, curve_log = fog_frame(spell_fog_curve=1)
assert curve_frame == fogged, 'the diagnostic curve changed the normal world frame'
assert 'SPELLFOG curve recorded' in curve_log and 'texels=64 terrain=0 noise=0 consumer=disabled' in curve_log
curve, curve_view_log = fog_frame(spell_fog_curve=2)
assert 'spell fog curve alpha' in curve_view_log
opacity = [pixel[0] for pixel in curve[H//2]]
assert opacity[0] == 0 and opacity[-1] >= 250
assert all(a <= b for a, b in zip(opacity, opacity[1:])), 'opacity decreased with distance'
assert len({value for value in opacity if 0 < value < 250}) >= 8, 'opacity did not resolve a ramp'
assert all(a[3] == b[3] for row, control in zip(curve, fogged) for a, b in zip(row, control))

# The proof uses the actual mixed secondary. Its late opaque clear covers the
# mode-4 diagnostic paint only when the early curve's draw ran before it.
early_options = dict(spell_fog='off', fogterrain=1, fognoise=1)
mixed_base, _ = fog_frame('noise-terrain', **early_options)
mixed_early, early_log = fog_frame('noise-terrain', spell_fog_curve=3, recreate=True, **early_options)
assert mixed_early == mixed_base, 'early diagnostic changed the original mixed world outputs'
assert 'SPELLFOG early curve recorded' in early_log and 'texels=64 terrain=1 noise=1 consumer=disabled' in early_log, [l for l in early_log.splitlines() if 'SPELLFOG' in l or 'WORLDFOG' in l or 'FOGFROXELS' in l][-12:]
mixed_paint, _ = fog_frame('noise-terrain', spell_fog_curve=4, **early_options)
assert mixed_paint[H//2][3*W//16] == mixed_base[H//2][3*W//16], 'early view covered the later opaque draw'
assert mixed_paint[H//2][7*W//8] != mixed_base[H//2][7*W//8], 'curve was not readable before the mixed secondary'
assert all(a[3] == b[3] for row, control in zip(mixed_paint, mixed_base) for a, b in zip(row, control))
_early_skip_cases = (
    ('level', early_options, 'current terrain field unavailable'),
    ('spell-fog-stale-frame', early_options, 'owning stock frame unavailable'),
    ('spell-fog-stale-secondary', early_options, 'secondary belongs to another stock frame'),
    ('stale-rows', early_options, 'current camera or opaque register evidence unavailable'),
    ('spell-fog-no-resume', early_options, 'no compatible LOAD render pass'),
    ('static-sun-fog', dict(early_options, fogterrain=0, static_shadows=125, godrays=1),
     'atmosphere may use later static sun shadows'),
)
_early_skip_res = run_parallel([
    item for pose, options, _ in _early_skip_cases for item in (
        (fog_frame, (pose,), options),
        (fog_frame, (pose,), dict(options, spell_fog_curve=4)),
    )
])
for idx, (pose, options, reason) in enumerate(_early_skip_cases):
    baseline, _ = _early_skip_res[idx * 2]
    fallback, log = _early_skip_res[idx * 2 + 1]
    assert fallback == baseline and f'SPELLFOG early curve skipped: {reason}' in log, log[-2400:]

check_spell_fog_gpu(out, shaders, fog_frame, W, H)
check_spell_fog_rows(fog_frame, W, H)
check_spell_fog_composite(fog_frame, W, H)
check_spell_fog_flame(fog_frame, W, H)

# Use the Native shader and parser with authored, distinct map and ADT grades.
appearance_layer = out / 'regional-appearance' / 'northlight'
appearance_layer.mkdir(parents=True, exist_ok=True)
for name in ('northlight.vulkan.dll', 'northlight.vulkan.manifest.json'):
    copy2(fixture_dir / name, appearance_layer / name)


def appearance_frame(hour, enabled=True, pose='level', **options):
    return run(3, directory=appearance_layer, haze_scene=pose, ao_strength=0, haze=0, worldfog=0,
               regional_appearance=int(enabled), regional_appearance_hour=hour, **options)


# The grades file belongs to this section: a copy left by an earlier run would make the 'missing file' control below active.
# The fog zone cache written by the zone tests below does the same: zone 717 would win over the default grade.
(appearance_layer.parent / 'celestial-profiles.ini').unlink(missing_ok=True)
shutil.rmtree(appearance_layer.parent / 'world-cache', ignore_errors=True)
appearance_base, _ = appearance_frame(12, False)
missing_appearance, missing_log = appearance_frame(12)
assert missing_appearance == appearance_base and 'REGIONALAPPEARANCE active' not in missing_log
appearance_ini = appearance_layer.parent / 'celestial-profiles.ini'
appearance_ini.write_text(
    '[default]\n[Kalimdor:default]\ntone_curve_strength = 1\n'
    'day_red_curve = 0.25,0.12 0.5,0.24 0.75,0.55\n'
    'dusk_green_curve = 0.25,0.12 0.5,0.24 0.75,0.55\n'
    'dusk_red_curve = straight\ndusk_blue_curve = straight\n'
    'night_blue_curve = 0.25,0.12 0.5,0.24 0.75,0.55\n'
    '[Kalimdor:717]\nday_red_curve = straight\nday_green_curve = 0.25,0.12 0.5,0.24 0.75,0.55\n',
    encoding='ascii')
sample_x, sample_y = W // 8, H // 8
stops = []
for hour, channel, weights in ((12, 2, '1.000/0.000/0.000'), (19.75, 1, '0.000/1.000/0.000'), (23, 0, '0.000/0.000/1.000')):
    graded, appearance_log = appearance_frame(hour, recreate=(hour == 12))
    expected, actual = appearance_base[sample_y][sample_x], graded[sample_y][sample_x]
    assert actual[channel] < expected[channel] - 25
    assert all(abs(a - b) <= 1 for index, (a, b) in enumerate(zip(actual, expected)) if index != channel)
    assert all(a[3] == b[3] for row, control in zip(graded, appearance_base) for a, b in zip(row, control))
    assert f'zone=0 frame=1 weights={weights}' in appearance_log, appearance_log[-1800:]
    stops.append(actual)
blended, blend_log = appearance_frame(7)
assert 'zone=0 frame=1 weights=0.500/0.500/0.000' in blend_log, blend_log[-1800:]
assert all(abs(actual - (day + dusk) / 2) <= 1 for actual, day, dusk in zip(blended[sample_y][sample_x], stops[0], stops[1]))

zone_path = appearance_layer.parent / 'world-cache' / 'fog' / 'Kalimdor'
zone_path.mkdir(parents=True, exist_ok=True)
for y in (31, 32):
    for x in (31, 32):
        (zone_path / f'{x}_{y}.frf').write_bytes(struct.pack('<262I', 0x31465246, 1, x, y, 0, 0, *([717] * 256)))
adt_grade, adt_log = appearance_frame(12)
expected, actual = appearance_base[sample_y][sample_x], adt_grade[sample_y][sample_x]
assert actual[1] < expected[1] - 25 and abs(actual[2] - expected[2]) <= 1
assert 'REGIONALAPPEARANCE active map=Kalimdor zone=717 frame=1 weights=1.000/0.000/0.000' in adt_log, adt_log[-1800:]
for options in (dict(pose='indoors'), dict(regional_appearance_reusable=1)):
    graded_every, appearance_log = appearance_frame(12, **options)
    assert graded_every == adt_grade and 'REGIONALAPPEARANCE active' in appearance_log, appearance_log[-1800:]

# Per-zone day_curve and tone_curve_strength edits change output pixels.
appearance_ini.write_text(
    '[default]\n[Kalimdor:default]\ntone_curve_strength = 1\n'
    '[Kalimdor:717]\ntone_curve_strength = 0.5\n'
    'day_curve = 0.25,0.10 0.5,0.22 0.75,0.52\n',
    encoding='ascii')
edited_grade, edited_log = appearance_frame(12)
assert 'REGIONALAPPEARANCE active map=Kalimdor zone=717' in edited_log, edited_log[-1800:]
assert edited_grade[sample_y][sample_x][:3] != appearance_base[sample_y][sample_x][:3]
assert edited_grade[sample_y][sample_x][:3] != adt_grade[sample_y][sample_x][:3]

# [Appearance] Palette selects an appearance-presets/<Name>.ini look.
presets_dir = appearance_layer.parent / 'appearance-presets'
presets_dir.mkdir(parents=True, exist_ok=True)
(presets_dir / 'WarmTest.ini').write_text(
    '[default]\ntone_curve_strength = 1\n'
    'day_blue_curve = 0.25,0.10 0.5,0.20 0.75,0.50\n',
    encoding='ascii')
appearance_ini.write_text('[Appearance]\nPalette = WarmTest\n[default]\n', encoding='ascii')
palette_grade, palette_log = appearance_frame(12)
expected, actual = appearance_base[sample_y][sample_x], palette_grade[sample_y][sample_x]
assert 'REGIONALAPPEARANCE active' in palette_log, palette_log[-1800:]
assert actual[0] < expected[0] - 25 and abs(actual[1] - expected[1]) <= 1 and abs(actual[2] - expected[2]) <= 1
shutil.rmtree(presets_dir, ignore_errors=True)

# World names stay ungraded even when Regional Appearance is the only active effect.
appearance_ini.write_text(
    '[default]\n[Kalimdor:default]\ntone_curve_strength = 1\n'
    'day_green_curve = 0.25,0.12 0.5,0.24 0.75,0.55\n',
    encoding='ascii')
name_pixels = [(x, y) for y in range(76, 100) for x in range(98, 118)]
named_base, _ = appearance_frame(12, False, name_mask=True, quads=True, quality={'NameMask': 1})
named_graded, named_log = appearance_frame(12, True, name_mask=True, quads=True, quality={'NameMask': 1})
assert 'REGIONALAPPEARANCE active' in named_log and 'NAMEMASK active path=matched' in named_log, named_log[-1800:]
assert named_graded[sample_y][sample_x][1] < named_base[sample_y][sample_x][1] - 25
assert all(named_graded[y][x] == named_base[y][x] for x, y in name_pixels), 'Regional Appearance graded name-masked pixels'
print('Regional appearance: live SkyFrame day/dusk/night curves, map/ADT, Palette, indoors/reusable and NameMask verified')

assert fogged[H - 10][W // 2][2] < unfogged[H - 10][W // 2][2] - 10, 'volume missed distant geometry'
assert fogged[H // 2][BOX[0]] == unfogged[H // 2][BOX[0]], 'volume crossed a foreground depth discontinuity'
assert all(p[3] == b[3] == 96 for row, src in zip(fogged, unfogged) for p, b in zip(row, src)), 'volume changed world alpha'
masked_fog, _ = fog_frame(quads=True)
masked_clear, _ = fog_frame(enabled=0, quads=True)
assert masked_fog[H - 10][W // 8] == masked_clear[H - 10][W // 8], 'volume tinted transparent effects'
assert masked_fog[H - 10][7 * W // 8][:3] != masked_clear[H - 10][7 * W // 8][:3], 'volume skipped liquid'
assert masked_fog[H - 10][7 * W // 8][3] == masked_clear[H - 10][7 * W // 8][3], 'volume changed liquid alpha'
assert masked_fog[5][W // 2] != masked_clear[5][W // 2], 'volume did not render alongside the masks'
# A partly covered effect pixel keeps the fog of the share it does not cover (the soft edge of a glow sprite),
# less than uncovered ground gets and none where the effect is opaque.
soft = dict(test_env={'NORTHLIGHT_TEST_EFFECT_ALPHA': '0.25'})
soft_fog, _ = fog_frame(quads=True, **soft)
soft_clear, _ = fog_frame(enabled=0, quads=True, **soft)
fog_shift = lambda fog, clear, x: sum(abs(a - b) for a, b in zip(fog[H - 10][x][:3], clear[H - 10][x][:3]))
assert 0 < fog_shift(soft_fog, soft_clear, W // 8) < fog_shift(fogged, unfogged, W // 8), ('a partly covered effect pixel got no fog or all of it', fog_shift(soft_fog, soft_clear, W // 8), fog_shift(fogged, unfogged, W // 8), soft_fog[H - 10][W // 8], soft_clear[H - 10][W // 8], fogged[H - 10][W // 8], unfogged[H - 10][W // 8])
assert soft_fog[H - 10][7 * W // 8] == masked_fog[H - 10][7 * W // 8], 'the effect alpha changed the water side'
for unavailable in ('no-camera', 'no-sky', 'indoors', 'no-profile', 'stale-rows'):
    assert fog_frame(unavailable)[0] == unfogged, f'volume used invalid frame inputs: {unavailable}'
assert fog_frame(quads=True, masks=0)[0] == masked_clear, 'volume ran without mask evidence'

# Two sightlines at the same depth cross terrain at different elevations.
terrain, terrain_log = fog_frame('terrain', recreate=True)
scalar, scalar_log = fog_frame('terrain', fogterrain=0)
assert 'WORLDFOG terrain active' in terrain_log and 'WORLDFOG terrain active' not in scalar_log
assert 'WORLDFOG active' in scalar_log, 'disabling terrain also disabled the volume'
left, right = W // 4 - 1, 3 * W // 4
assert scalar[52][left] == scalar[52][right], 'control rays have different optical depth'
assert terrain[52][left][2] > terrain[52][right][2] + 10, 'equal scene depths ignored the ground elevation'
assert terrain[52][right] == scalar[52][right], 'flat ground changed the volume'
assert terrain[H // 2][BOX[0]] == scalar[H // 2][BOX[0]], 'terrain spilled across foreground depth'

# Two fixed animation times with identical camera, authored profile and depth.
smooth, smooth_log = fog_frame('noise', fognoise=0)
noise, noise_log = fog_frame('noise', recreate=True)
later, later_log = fog_frame('noise-later')
assert 'WORLDFOG active' in smooth_log and 'WORLDFOG noise active' not in smooth_log
assert 'WORLDFOG noise active' in noise_log and 'WORLDFOG noise volume resident' in noise_log
assert 'WORLDFOG noise active' in later_log and 'seconds=12.000' in later_log
assert sum(a != b for row, other in zip(noise, smooth) for a, b in zip(row, other)) > W * H // 16
assert sum(a != b for row, other in zip(noise, later) for a, b in zip(row, other)) > W * H // 16
assert noise[H // 2][BOX[0]] == later[H // 2][BOX[0]] == smooth[H // 2][BOX[0]]
assert all(a[3] == b[3] == 96 for row, other in zip(noise, later) for a, b in zip(row, other))
terrain_noise, combined_log = fog_frame('noise-terrain')
assert 'WORLDFOG terrain active' in combined_log and 'WORLDFOG noise active' in combined_log
assert terrain_noise != fog_frame('noise-terrain', fognoise=0)[0], 'the terrain shader skipped authored noise'

# Regional fog consumes the cached density independently of the imported volume.
regional, regional_log = fog_frame('regional', enabled=0, regionalfog=1)
regional_off, _ = fog_frame('regional', enabled=0)
assert 'REGIONALFOG active' in regional_log and 'WORLDFOG active' not in regional_log
assert regional[52][left][2] < regional_off[52][left][2] - 10
assert regional[H // 2][BOX[0]] == regional_off[H // 2][BOX[0]]
assert all(a[3] == b[3] == 96 for row, other in zip(regional, regional_off) for a, b in zip(row, other))
wet_regional, log = fog_frame('rain-regional', enabled=0, regionalfog=1, rainfog=2)
assert 'RAINFOG active' in log and wet_regional[52][left][2] < regional[52][left][2]
assert fog_frame('rain-regional', enabled=0, regionalfog=1, rainfog=0)[0] == regional
assert fog_frame('level', enabled=0, regionalfog=1)[0] == regional_off, 'regional fog ran without cached terrain'
_, selected = fog_frame('regional', regionalfog=1)
assert 'WORLDFOG active' in selected and 'REGIONALFOG active' not in selected, 'regional fog stacked with imported fog'

cloud_options = dict(enabled=0, fogclouds=1, fogclouddensity=200, rainfog=2)
clouds, log = fog_frame('rain-clouds', **cloud_options)
clear_clouds, _ = fog_frame('rain-clouds', enabled=0)
moving_clouds, later_log = fog_frame('rain-clouds-later', **cloud_options)
assert 'FOGCLOUDS active' in log and 'FOGCLOUDS active' in later_log
assert sum(a != b for line, other in zip(clouds, clear_clouds) for a, b in zip(line, other)) > W * H // 16
assert clouds != moving_clouds, 'advancing the wind left fog banks at the same positions'
assert clouds[H // 2][W // 2] == clear_clouds[H // 2][W // 2], 'fog banks crossed the foreground receiver'
assert all(a[3] == b[3] == 96 for first, second in zip(clouds, moving_clouds) for a, b in zip(first, second))
assert fog_frame('rain-clouds', enabled=0, fogclouds=1, fogclouddensity=0)[0] == clear_clouds
# Fog banks draw over the imported atmosphere, regional fog does not.
imported_only, _ = fog_frame('rain-clouds', fogclouds=0, regionalfog=1, rainfog=2)
imported_clouds, imported_log = fog_frame('rain-clouds', fogclouds=1, fogclouddensity=200, regionalfog=1, rainfog=2)
assert 'WORLDFOG active' in imported_log and 'FOGCLOUDS active' in imported_log, 'the imported atmosphere suppressed the fog banks'
assert 'REGIONALFOG active' not in imported_log, 'regional fog stacked with imported fog'
assert sum(a != b for line, other in zip(imported_clouds, imported_only) for a, b in zip(line, other)) > W * H // 16
assert fog_frame('rain-clouds', fogclouds=1, fogclouddensity=0, regionalfog=1, rainfog=2)[0] == imported_only

# The independent sky-cloud pass shades clear-sky depth with the D3D11 atlas.
sky_options = dict(enabled=0, skyclouds=1, skycloudcoverage=100)
cloud_sky, sky_log = fog_frame('sky-clouds', **sky_options)
moving_sky, _ = fog_frame('sky-clouds-later', **sky_options)
bare_sky, _ = fog_frame('sky-clouds', enabled=0)
covered_sky, _ = fog_frame('sky-clouds-covered', quads=True, **sky_options)
cover_control, _ = fog_frame('sky-clouds-covered', quads=True, enabled=0)
assert 'SKYCLOUDS active map=Kalimdor coverage=100 style=Default' in sky_log
assert sum(a != b for line, bare in zip(cloud_sky[:SKY_ROWS], bare_sky) for a, b in zip(line, bare)) > W
assert cloud_sky[SKY_ROWS:] == bare_sky[SKY_ROWS:], 'sky clouds changed an opaque receiver'
assert cloud_sky != moving_sky and all(a[3] == b[3] == 96 for first, second in zip(cloud_sky, moving_sky)
                                      for a, b in zip(first, second))
for x in (10, W - 11):
    assert cloud_sky[10][x] != bare_sky[10][x] and covered_sky[10][x] == cover_control[10][x], x
assert covered_sky[10][W//2] == cloud_sky[10][W//2] != cover_control[10][W//2]
assert fog_frame('sky-clouds', enabled=0, skyclouds=1, skycloudcoverage=0)[0] == bare_sky
assert fog_frame('sky-clouds', masks=0, **sky_options)[0] == bare_sky
assert fog_frame('indoors', **sky_options)[0] == bare_sky

volume_options = dict(sky_options, skycloudvolume=1)
authored_options = dict(volume_options, skycloudcoverage=32)
((volume_sky, volume_log), (volume_later, _), (volume_covered, _),
 (fallback, fallback_log), (no_source_missing, no_source_missing_log), (no_source_stale, no_source_stale_log),
 (blue, clear_weather_log), (red, _), (overcast, overcast_log)) = run_parallel([
    (fog_frame, ('sky-clouds',), volume_options),
    (fog_frame, ('sky-clouds-later',), volume_options),
    (fog_frame, ('sky-clouds-covered',), dict(volume_options, quads=True)),
    (fog_frame, ('sky-clouds',), dict(volume_options, skycloud_volume_unavailable=1)),
    (fog_frame, ('sky-clouds',), dict(volume_options, skycloud_source='missing')),
    (fog_frame, ('sky-clouds',), dict(volume_options, skycloud_source='stale')),
    (fog_frame, ('sky-clouds',), authored_options),
    (fog_frame, ('sky-clouds',), dict(authored_options, skycloud_source='red')),
    (fog_frame, ('sky-clouds',), dict(authored_options, skycloud_source='rain')),
])
assert 'SKYCLOUDS volumetric active shape=64 detail=32' in volume_log
assert sum(a != b for line, bare in zip(volume_sky[:SKY_ROWS], bare_sky) for a, b in zip(line, bare)) > W
assert volume_sky != volume_later and volume_sky != cloud_sky
assert volume_sky[SKY_ROWS:] == bare_sky[SKY_ROWS:], 'volumetric clouds changed opaque pixels'
assert all(a[3] == b[3] == 96 for first, second in zip(volume_sky, volume_later) for a, b in zip(first, second))
for x in (10, W - 11):
    assert volume_covered[10][x] == cover_control[10][x], x
assert fallback == cloud_sky and 'SKYCLOUDS volumetric active' not in fallback_log
for source, no_source, no_source_log in (('missing', no_source_missing, no_source_missing_log),
                                         ('stale', no_source_stale, no_source_stale_log)):
    assert no_source == cloud_sky and 'SKYCLOUDS volumetric active' not in no_source_log, source
assert 'authored=1 weather=none cover=0.5625' in clear_weather_log
assert 'authored=1 weather=rain cover=0.8125' in overcast_log
assert blue != overcast and red != blue
assert sum(red[y][x][2] for y in range(SKY_ROWS) for x in range(W)) > sum(blue[y][x][2] for y in range(SKY_ROWS) for x in range(W))
assert red[SKY_ROWS:] == blue[SKY_ROWS:] == overcast[SKY_ROWS:] == bare_sky[SKY_ROWS:]

# World fog covers the clouds, so it lowers the contrast between two cloud colours. The thin fog leaves some of it.
thin_fog = dict(enabled=1, sun_fog_density=.0005)
((fogged_blue, fogged_log), (fogged_red, _), (fogged_bare, _), (clear_red, _)) = run_parallel([
    (fog_frame, ('sky-clouds',), volume_options | thin_fog),
    (fog_frame, ('sky-clouds',), volume_options | thin_fog | {'skycloud_source': 'red'}),
    (fog_frame, ('sky-clouds',), thin_fog),
    (fog_frame, ('sky-clouds',), dict(volume_options, skycloud_source='red')),
])


def sky_contrast(first, second):
    return sum(abs(a - b) for line, other in zip(first[:SKY_ROWS], second) for p, q in zip(line, other)
               for a, b in zip(p[:3], q))


assert 'WORLDFOG active' in fogged_log and 'SKYCLOUDS volumetric active' in fogged_log
assert sky_contrast(fogged_bare, bare_sky) > W * SKY_ROWS, 'the fixture fog does not reach the sky'
clear_contrast, fogged_contrast = sky_contrast(clear_red, volume_sky), sky_contrast(fogged_red, fogged_blue)
assert 0 < fogged_contrast < clear_contrast * .9, ('world fog does not cover the clouds', fogged_contrast, clear_contrast)

# Test the shared solar shaders on both sides of the clear-sky depth boundary.
sun_art = fixture_dir.parent / 'world-cache' / 'celestial' / 'sun.fct'
sun_art.parent.mkdir(parents=True, exist_ok=True)
sun_rgba = bytes(value for y in range(32) for x in range(32) for value in
                 (255, 245, 210, 255 if (2*x + 1 - 32)**2 + (2*y + 1 - 32)**2 <= 28**2 else 0))
sun_art.write_bytes(struct.pack('<4sIII', b'FCT1', 1, 32, 32) + sun_rgba)
((solar_off, _), (solar_on, solar_log), (occluded, _), (occluded_off, _), (solar_unmasked, _)) = run_parallel([
    (fog_frame, ('solar-clear',), dict(enabled=0)),
    (fog_frame, ('solar-clear',), dict(enabled=0, celestialeffects=1)),
    (fog_frame, ('solar-occluded',), dict(enabled=0, celestialeffects=1)),
    (fog_frame, ('solar-occluded',), dict(enabled=0)),
    (fog_frame, ('solar-clear',), dict(masks=0, enabled=0, celestialeffects=1)),
])
assert 'solar glare' in solar_log and 'solar veil' in solar_log
assert solar_on[SKY_ROWS - 3][W//2][2] > solar_off[SKY_ROWS - 3][W//2][2] + 30
assert solar_on[SKY_ROWS + 3][W//2][2] > solar_off[SKY_ROWS + 3][W//2][2] + 5
assert solar_on[-1] == solar_off[-1], 'solar terms escaped their projected support'
assert all(a[3] == b[3] for row, control in zip(solar_on, solar_off) for a, b in zip(row, control))
# An open sky elsewhere cannot light the wall when it covers the entire source.
assert occluded == occluded_off, 'occluded sun leaked into the sky or onto geometry'
assert solar_unmasked == solar_off

# The layer uses mipmapped RGBA8 moon artwork and skips unreadable .fct files cleanly.
moon_art = fixture_dir.parent / 'world-cache' / 'celestial' / 'moon.fct'
moon_art.parent.mkdir(parents=True, exist_ok=True)
rgba = bytes(value for y in range(32) for x in range(32) for value in
             (198, 198, 198, 255 if (2*x + 1 - 32)**2 + (2*y + 1 - 32)**2 <= 28**2 else 0))
moon_bytes = struct.pack('<4sIII', b'FCT1', 1, 32, 32) + rgba
moon_art.write_bytes(b'BAD!')
lunar_off, _ = fog_frame('lunar-clear', enabled=0)
lunar_unverified, rejected_log = fog_frame('lunar-clear', enabled=0, celestialeffects=1)
assert lunar_unverified == lunar_off and 'CELESTIAL artwork unavailable body=moon' in rejected_log
moon_art.write_bytes(moon_bytes)
lunar_on, lunar_log = fog_frame('lunar-clear', enabled=0, celestialeffects=1)
assert 'CELESTIAL artwork loaded body=moon' in lunar_log and 'LUNARGLARE recorded' in lunar_log
moon_y, moon_x = round(.17 * H), W//2
assert lunar_on[moon_y][moon_x][2] > lunar_off[moon_y][moon_x][2] + 5, 'lunar disc missing'
assert lunar_on[moon_y][moon_x + 14][2] > lunar_off[moon_y][moon_x + 14][2] + 5, 'lunar halo missing'
assert lunar_on[SKY_ROWS:] == lunar_off[SKY_ROWS:], 'lunar halo crossed opaque depth'
# Fog can change the scene colour. Compare the halo with its own fog-matched control.
lunar_fog_off, _ = fog_frame('lunar-clear', enabled=1, celestialeffects=0)
lunar_fog_on, fogged_moon_log = fog_frame('lunar-clear', enabled=1, celestialeffects=1)
assert 'LUNARGLARE recorded' in fogged_moon_log
assert lunar_fog_on[moon_y][moon_x][2] >= lunar_fog_off[moon_y][moon_x][2]
assert lunar_fog_on[moon_y][moon_x + 14][2] >= lunar_fog_off[moon_y][moon_x + 14][2]
assert all(a[3] == b[3] for row, control in zip(lunar_on, lunar_off) for a, b in zip(row, control))
assert fog_frame('lunar-occluded', enabled=0, celestialeffects=1)[0] == fog_frame('lunar-occluded', enabled=0)[0]

night_off, _ = fog_frame('night-midnight', enabled=0)
night_on, log = fog_frame('night-midnight', enabled=0, night_brightness=100)
day, day_log = fog_frame('night-day', enabled=0, night_brightness=100)
assert 'NIGHTBRIGHTNESS active' in log and 'NIGHTBRIGHTNESS active' not in day_log
assert night_on[90][130][2] > night_off[90][130][2] and day == night_off
assert night_on[10] == night_off[10], 'night fill changed the sky'
assert all(a[3] == b[3] == 96 for row, other in zip(night_on, night_off) for a, b in zip(row, other))

# AO also opens a host frame on a partial pass. Reusing its views for a full pass must
# produce the same pixels as starting with that full pass, including on its left half.
options = dict(directory=fixture_dir, haze_scene='level', ao_strength=100, haze=100)
expected, _ = run(3, **options)
for change in ('area', 'layouts'):
    pixels, log = run(3, reuse_world=change, **options)
    assert pixels == expected, f'reusing world attachments changed pixels after switching {change}'
    if change == 'layouts':
        # Some drivers yield identical pixels despite an invalid oldLayout. Verify the two
        # recorded layout pairs for these very views after both passes completed on the GPU.
        frames = re.findall(r'EFFECTHOST frame over colour view (\w+) depth image (\w+) .*?'
                            r'colour format=\d+ layout=(\d+) depth format=\d+ layout=(\d+): ok=1', log)
        assert len(frames) == 2 and frames[0][:2] == frames[1][:2], frames
        assert [frame[2:] for frame in frames] == [('1', '1'), ('5', '3')], frames

# The updated client can draw the world with fewer than 4 secondaries. With nothing learned, a pass covering a
# whole SDR colour + depth framebuffer is learned as the world; once another pass proves itself it is not.
def world_passes(log):
    counts = re.findall(r'EFFECTS gpu ms per pass \(device destroyed, (\d+) world passes\)', log)
    assert len(counts) == 1, counts
    return int(counts[0])
_, log = run(3, world_secondaries=1, **options)
assert world_passes(log) == 1, 'a full-frame world pass with one secondary lost the world effects'
_, log = run(3, world_secondaries=1, reuse_world='other-framebuffer', **options)
assert world_passes(log) == 1, 'a one-secondary pass was learned as the world after another pass proved itself'
# Destroying the proven framebuffer forgets its pair, so the next world pass is learned again.
_, log = run(3, world_secondaries=1, reuse_world='destroyed-framebuffer', **options)
assert world_passes(log) == 2, 'a destroyed world framebuffer kept the next world pass from being learned'
# A later frame draws the learned world pass inline. The layer's passes run after it, and the overlay pass that follows
# draws with the pipeline, push constants, viewport and scissor bound before the world pass: they must be restored.
plain, _ = run(0, reuse_world='submitted', world_inline=True, **options)
pixels, log = run(3, reuse_world='submitted', world_inline=True, **options)
assert world_passes(log) == 2, 'the inline world pass did not get the world effects'
mark = [(x, y) for y in range(H * 5 // 100 + 2, H * 25 // 100 - 2) for x in range(W * 5 // 100 + 2, W * 25 // 100 - 2)]
assert plain[mark[0][1]][mark[0][0]][:3] == (0, 255, 0), plain[mark[0][1]][mark[0][0]]
assert all(pixels[y][x] == plain[y][x] for x, y in mark), 'the overlay after an inline world pass drew with the layer\'s state'
# Inside Stormwind the client draws the whole world inline from the first frame on, so no pass with secondaries ever
# shows which framebuffer is the world. An inline WMO or terrain draw has to do that. Models alone must not, since the
# login and character screens draw those.
world_manifest = shaders / 'manifest.txt'
stock_manifest = world_manifest.read_bytes()
try:
    for name, expected in (('MapObjDiffuse_T1', 1), ('TerrainFixture', 1), ('Diffuse_T1', 0)):
        world_manifest.write_bytes(stock_manifest + f'record abc vertex vs_3_0 quad.vert.spv\nname {name}:0\n'.encode('ascii'))
        _, log = run(3, reuse_world='submitted-inline', world_inline=True, **options)
        ran = world_passes(log) if 'world passes)' in log else 0   # the layer logs no total when its effects never ran
        assert ran == expected, f'{name} drawn inline before any world pass was learned: {ran} world passes'
finally:
    world_manifest.write_bytes(stock_manifest)
check_menu_weather_restore()

# Bright-pixel spill from bloom alone on a target with non-opaque alpha.
bloom_options = dict(bloom_scene=True, ao_strength=0, haze=0, rain_lens=0, masks=0)
dry_frame, dry_log = run(3, **bloom_options)
bloom_frame, bloom_log = run(3, bloom=1, **bloom_options)
assert 'CONTACTBLOOM active' in bloom_log and 'CONTACTBLOOM active' not in dry_log, (bloom_log[-1200:])
assert 'CONTACTBLOOM active path=matched' in bloom_log, bloom_log[-1200:]
assert bloom_frame[88][109][0] > dry_frame[88][109][0] + 1, ('bright emitter did not spill')
assert bloom_frame[88][120] == dry_frame[88][120], ('white source exceeded SDR white')
assert bloom_frame[88][205:227] == dry_frame[88][205:227], ('sub-threshold emitter produced bloom')
assert bloom_frame[20] == dry_frame[20], ('bloom reached distant background')
assert all(after[3] == before[3] == 96
           for after_row, before_row in zip(bloom_frame, dry_frame)
           for after, before in zip(after_row, before_row)), ('bloom changed world alpha')
assert 'ao masks' not in bloom_log, ('bloom alone must not allocate or render depth masks')
# The stock client uses the shared wide kernel with SDR highlights. Drive
# both the single-copy and post-AO paths through the real renderer settings.
wide_root = out / 'wide-bloom'
wide_root.mkdir(exist_ok=True)
for strength in (2, 0):
    (wide_root / 'northlight-renderer.ini').write_text(
        f'[Renderer]\nHDRPipelineVersion=2\nHDRWideBloom=1\nHDRBloomStrength={strength}\n', encoding='ascii')
    for ao in (0, 100):
        options_wide = dict(bloom_options, ao_strength=ao, settings_root=wide_root)
        base, _ = run(3, **options_wide)
        wide, wide_log = run(3, bloom=1, **options_wide)
        if not strength:
            assert wide == base and 'CONTACTBLOOM active' not in wide_log
            continue
        assert 'CONTACTBLOOM active path=matched wide=1' in wide_log, wide_log[-1200:]
        assert wide[88][103][0] > base[88][103][0], 'wide halo missing beyond the compact footprint'
        assert wide[88][120] == base[88][120] and wide[88][216] == base[88][216]
        assert all(a[3] == b[3] for row_a, row_b in zip(wide, base) for a, b in zip(row_a, row_b))

# NoBloom and Effects=0 each switch it off: no log line, the dry frame.
for off in (dict(bloom=1, no_bloom=1), dict(bloom=None, quality={'Effects': 0})):
    off_frame, off_log = run(3, **off, **bloom_options)
    assert 'CONTACTBLOOM' not in off_log, (off, off_log[-1200:])
    assert off_frame == dry_frame, (off, 'bloom halo present')


def luma(pixel):
    return 0.0722 * pixel[0] + 0.7152 * pixel[1] + 0.2126 * pixel[2]


# The matched path's halo: at least +4 in luma within 4 px of the bright emitter, which starts at x=112 on row 88.
matched = dict(bloom_options)
dry_frame, _ = run(3, **matched)
bloom_frame, _ = run(3, bloom=1, **matched)
halo = max(luma(bloom_frame[88][x]) - luma(dry_frame[88][x]) for x in range(108, 112))
assert halo >= 4, f'matched bloom halo {halo:.1f} < 4 in luma within 4 px'
# With AO on, the matched bloom samples the pre-AO scene copy and composites after AO (bloom #2): the halo and
# its far-field limit hold there too.
with_ao = dict(matched, ao_strength=100)
dry_frame, _ = run(3, **with_ao)
bloom_frame, bloom_log = run(3, bloom=1, **with_ao)
assert 'CONTACTBLOOM active path=matched' in bloom_log and 'CONTACTAO' in bloom_log, bloom_log[-1200:]
halo = max(luma(bloom_frame[88][x]) - luma(dry_frame[88][x]) for x in range(108, 112))
assert halo >= 4, f'matched bloom with AO: halo {halo:.1f} < 4 in luma within 4 px'
assert bloom_frame[20] == dry_frame[20], 'matched bloom with AO reached distant background'

# World names (AoBloom name mask): a dark, depth-writing, alpha-blended fixed-function quad over pixels 96..120 x 72..104,
# right beside the bright emitter (x 112..128 of the bloom scene). Names keep the game's colour: AO, bloom and the
# other layer effects skip them.
name_options = dict(bloom_scene=True, name_mask=True, quads=True, ao_strength=0, haze=0, rain_lens=0)
name_region = [(x, y) for y in range(76, 100) for x in range(98, 118)]
dry_names, dry_log = run(3, quality={'NameMask': 1}, **name_options)
assert 'CONTACTBLOOM' not in dry_log and 'NAMEMASK active' not in dry_log, dry_log[-1200:]
masked, masked_log = run(3, bloom=1, quality={'NameMask': 1}, **name_options)
assert 'CONTACTBLOOM active path=matched' in masked_log and 'NAMEMASK active path=matched' in masked_log, masked_log[-1500:]
assert all(masked[y][x] == dry_names[y][x] for x, y in name_region), 'NameMask=1 let bloom change the name pixels'
unmasked, unmasked_log = run(3, bloom=1, quality={'NameMask': 0}, **name_options)
assert 'NAMEMASK active' not in unmasked_log, unmasked_log[-1500:]
halo = max(luma(unmasked[88][x]) - luma(dry_names[88][x]) for x in range(112, 118))
assert halo >= 1, f'NameMask=0 left the name pixels without bloom (halo {halo:.1f})'
assert unmasked[88][140] == masked[88][140], 'NameMask changed pixels outside the name'
debug, debug_log = run(3, bloom=1, quality={'NameMask': 1, 'NameMaskDebug': 1}, **name_options)
b, g, r, _ = debug[88][108]
assert r > g + 40 and b > g + 40, f'NameMaskDebug did not tint the name magenta: {(b, g, r)}'
assert debug[20] == masked[20], 'NameMaskDebug changed pixels outside the name'

# The version.dll loader stub, as installed in the client folder: the exe beside version.dll and
# northlight/, nothing in the environment. The layer loads and runs contact AO, its default.
sys.path.insert(0, str(fp.REPO / 'scripts'))
import package_vulkan_layer as package  # noqa: E402
client = out / 'stub-client'
if client.exists():
    import shutil
    shutil.rmtree(client)
(client / 'northlight').mkdir(parents=True)
package.build_stub(client)
for name in package.LAYER_FILES:
    (client / 'northlight' / name).write_bytes((layer_dir / name).read_bytes())
(client / exe.name).write_bytes(exe.read_bytes())
env = {k: v for k, v in os.environ.items()
       if not k.startswith(('NORTHLIGHT_', 'VK_')) and k != 'GX_VULKAN_SHADERS'}
env['VK_LOADER_LAYERS_DISABLE'] = '~implicit~'
image = client / 'frame.bgra'
result = subprocess.run([str(client / exe.name), str(image)], env=env, capture_output=True, text=True, timeout=60)
print(f'stub: {result.stdout.strip()} {result.stderr.strip()}')
assert result.returncode == 0, f'stub run exited {result.returncode}'
log = (client / 'northlight' / 'northlight.vulkan.log').read_text(encoding='utf-8', errors='replace')
assert 'LAYER VK_LAYER_NORTHLIGHT loaded into' in log and 'marker=3' in log, log[:400]
assert 'CONTACTAO first injection after world pass' in log, log[-600:]
data = image.read_bytes()
pixels = [[tuple(data[(y * W + x) * 4:(y * W + x) * 4 + 4]) for x in range(W)] for y in range(H)]
stub_ring = min(map(luma, ring(pixels, 1, 6)))
print(f'contact AO through the stub: next to the box {stub_ring}')
assert 'CONTACTBLOOM active' in log, 'the stub did not load Contact Bloom by default'
# The stub client has no verified world: the environment run takes the same bounce.
default_frame, _ = run(3, bloom=1, world_ready=0)
assert pixels == default_frame, 'the stub run differs from the environment run'

# A shared pixel program does not identify snow. Snow and sand require
# their respective vertex records. Keep other scene effects disabled.
manifest = shaders / 'manifest.txt'
original = manifest.read_bytes()
weather_options = dict(quads=True, ao_strength=0, haze=0, masks=0)


def weather_record(stage, name):
    profile, module = ('vs_3_0', 'quad.vert.spv') if stage == 'vertex' else ('ps_3_0', 'quad.frag.spv')
    manifest.write_bytes(original + f'record abc {stage} {profile} {module}\nname {name}:0\n'.encode('ascii'))


def weather_pixels(frame):
    assert all(p[3] == WHITE[3] for row in frame for p in row)
    return sum(p != WHITE for row in frame for p in row)


def lens_environment(*, fire=False, roof=False, wall=False):
    z = 5 if roof else -2
    vertices = [(-10, -10, z), (10, -10, z), (10, 10, z), (-10, 10, z)]
    if wall:
        vertices += [(1, -2, -2), (1, 2, -2), (1, 2, 2), (1, -2, 2)]
    triangles = [(index, index + 1, index + 2, 0) for index in range(0, len(vertices), 4)]
    triangles += [(index, index + 2, index + 3, 0) for index in range(0, len(vertices), 4)]
    cache = write_world_geometry(vertices, triangles)
    lights = struct.pack('<4s3I', b'FGL1', 2, 48, int(fire))
    if fire:
        lights += struct.pack('<8fQII', 2, 0, 0, 10, .3, .1, 0, 8, 1, 3, 4)
    (cache / 'lights' / 'Kalimdor.fgl').write_bytes(lights)


try:
    weather_record('pixel', 'snowpoint')
    frame, log = run(3, **weather_options)
    assert weather_pixels(frame) == 0 and 'SNOWLENS active' not in log and 'RAINLENS active' not in log

    weather_record('pixel', 'rain')
    frame, log = run(3, **weather_options)
    assert 4 < weather_pixels(frame) < W*H//8 and 'RAINLENS active' in log
    dry, dry_log = run(3, rain_lens=0, **weather_options)
    assert weather_pixels(dry) == 0 and 'RAINLENS active' not in dry_log

    weather_record('vertex', 'snowpoint')
    frame, log = run(3, snow_frost=0, **weather_options)
    assert weather_pixels(frame) > 4 and 'SNOWLENS active' in log and 'RAINLENS active' not in log
    dry, dry_log = run(3, snow_lens=0, snow_frost=0, **weather_options)
    assert weather_pixels(dry) == 0 and 'SNOWLENS active' not in dry_log

    frost, frost_log = run(3, snow_lens=0, frost_warmup=True, **weather_options)
    assert weather_pixels(frost) > 4 and 'FROST active' in frost_log and 'SNOWLENS active' not in frost_log
    assert all(p == WHITE for row in frost[H*2//5:H*3//5] for p in row[W*2//5:W*3//5])
    assert any(p != WHITE for row in frost[:12] for p in row)

    # D3D9's WeatherWindDirection default (360) follows the game's wind; the fixture has none, so pin a heading.
    lens_root = out / 'lens-settings-root'
    lens_root.mkdir(parents=True, exist_ok=True)
    lens_options = dict(**weather_options, directory=fixture_dir, settings_root=lens_root, haze_scene='lens', snow_lens=0,
                        quality={'WeatherWindDirection': 0})
    lens_environment()
    cold, cold_log = run(3, frost_warmup=True, **lens_options)
    lens_environment(fire=True)
    warm, warm_log = run(3, frost_warmup=True, **lens_options)
    lens_environment(fire=True, wall=True)
    screened, screened_log = run(3, frost_warmup=True, **lens_options)
    lens_environment(roof=True)
    sheltered, sheltered_log = run(3, frost_warmup=True, **lens_options)
    assert 'WEATHERLENS exposure=outdoors' in cold_log and 'FROST active' in cold_log
    assert 'SNOWLENS fire heat=0.879' in warm_log
    assert 'WEATHERLENS exposure=outdoors' in screened_log and 'SNOWLENS fire heat=' not in screened_log
    assert 'WEATHERLENS exposure=sheltered' in sheltered_log and 'FROST active' not in sheltered_log
    def frost_coverage(frame):
        return sum(pixel[2] < control[2] for row, base in zip(frame, sheltered) for pixel, control in zip(row, base))
    assert frost_coverage(cold) > 20 and frost_coverage(screened) > 20
    assert frost_coverage(warm) < .75*min(frost_coverage(cold), frost_coverage(screened))
    assert all(pixel[3] == control[3] for frame in (cold, warm, screened)
               for row, base in zip(frame, sheltered) for pixel, control in zip(row, base))

    weather_record('pixel', 'rain')
    _, roof_rain_log = run(3, frost_warmup=True, **lens_options)
    assert 'WEATHERLENS exposure=sheltered' in roof_rain_log and 'RAINLENS active' not in roof_rain_log
    lens_environment()
    _, exposed_rain_log = run(3, frost_warmup=True, **lens_options)
    assert 'WEATHERLENS exposure=outdoors' in exposed_rain_log and 'RAINLENS active' in exposed_rain_log

    weather_record('vertex', 'sand')
    frame, log = run(3, **weather_options)
    assert weather_pixels(frame) > W*H//100 and 'SANDLENS active' in log and 'sand veil' in log and 'sand grains' in log
    attachment, _ = run(3, attachment_only_view=True, **weather_options)
    assert weather_pixels(attachment) > W*H//100, 'sand must work without sampling the world attachment'
    dry, dry_log = run(3, sand_lens=0, **weather_options)
    assert weather_pixels(dry) == 0 and 'SANDLENS active' not in dry_log
finally:
    manifest.write_bytes(original)

# The caster is present only in the world cache. It projects onto a separate
# opaque plane in the synthetic world image.
write_world_geometry([(24, -4, 0), (24, 4, 0), (24, 4, 12), (24, -4, 12)],
                     [(0, 1, 2, 0), (0, 2, 3, 0)])
shadow_options = dict(directory=fixture_dir, haze_scene='static-sun', ao_strength=0, haze=0)
clear, clear_log = run(3, static_shadows=0, **shadow_options)
shadowed, shadow_log = run(3, static_shadows=125, **shadow_options)
assert 'STATICSUN active' not in clear_log and 'STATICSUN active' in shadow_log, shadow_log[-1600:]
assert 'STATICSUN native owned=1 readable=1' in shadow_log, shadow_log[-1600:]
# Lights-gi step 5: the D3D9 lighting buffer is drawn into its own targets and changes no pixel yet. With the directional visibility
# resolved this frame the entry is WorldLightingSoft; both gates off draw nothing.
assert 'WORLDLIGHTING' not in shadow_log and 'WORLDLIGHTING' not in clear_log, shadow_log[-1600:]
lighting_shadowed, lighting_log = run(3, static_shadows=125, catalogue_lamps=1, **shadow_options)
# Lights-gi step 8: with Lights on, D3D9's WorldComposite replaces slice 3's apply (no STATICSUN active line, WORLDCOMPOSITE active
# instead); both gates off keep the apply unchanged. The composite is measured against slice 3's output, not required to equal it.
assert 'WORLDLIGHTING entry=WorldLightingSoft sun=1' in lighting_log and 'WORLDCOMPOSITE active' in lighting_log and \
       'STATICSUN active' not in lighting_log, lighting_log[-1600:]
assert 'WORLDCOMPOSITE' not in shadow_log and 'WORLDCOMPOSITE' not in clear_log, shadow_log[-1600:]
diff = [abs(a - b) for ra, rb in zip(lighting_shadowed, shadowed) for pa, pb in zip(ra, rb) for a, b in zip(pa[:3], pb[:3])]
print(f'WorldComposite vs slice 3 shadows (no lamps): max {max(diff)}, mean {sum(diff)/len(diff):.4f}, '
      f'{sum(d > 4 for d in diff)} of {len(diff)} channels differ by more than 4')
# Measured: max 47, mean .055, .27% of channels beyond 4 (the composite's own filtering at depth edges); the bounds leave room.
assert sum(diff)/len(diff) < .2 and sum(d > 4 for d in diff) < len(diff)//100, 'WorldComposite is not close to slice 3'
assert all(pa[3] == pb[3] for ra, rb in zip(lighting_shadowed, shadowed) for pa, pb in zip(ra, rb))
# Lights off, GI on: no local-lighting buffer, so the composite runs on the 1x1 zero texel with CompositeWork.y = 1 and is not black.
gi_shadowed, gi_log = run(3, static_shadows=125, probe_gi=1, **shadow_options)
assert 'WORLDCOMPOSITE active map=Kalimdor local=0 shadowed=1 gi=1' in gi_log and 'LOCALLIGHTS' not in gi_log, gi_log[-1600:]
gi_luma = sum(sum(px[:3]) for row in gi_shadowed for px in row) / (3 * W * H)
assert gi_luma > 20, gi_luma
print(f'WorldComposite, Lights off and GI on (no local texel): mean channel {gi_luma:.1f}')
# Lights-gi step 6: the light history. Four recordings of the same pose (sun_step='same'): the first has nothing to accept, the next
# three accumulate. The produced light is read by steps 7-8, so the convergence itself is asserted through the accept state log.
# With the directional visibility resolved the distance pass and RemovalSmooth run and TemporalLight leaves its distance unbound.
_, history_log = run(3, sun_step='same', static_shadows=125, catalogue_lamps=1, **shadow_options)
history_lines = [l for l in history_log.splitlines() if 'LIGHTHISTORY' in l]
assert len(history_lines) == 2 and 'LIGHTHISTORY reset removal=1 distance=normals' in history_lines[0] and \
       'LIGHTHISTORY accepted removal=1 distance=normals' in history_lines[1], history_lines
# A 50-yard camera jump on the fourth frame drops the history (TemporalInfo c57.x = 0).
_, jump_log = run(3, sun_step='same', static_shadows=125, catalogue_lamps=1, light_history_jump=50, **shadow_options)
jump_lines = [l.split('LIGHTHISTORY ')[1].split()[0] for l in jump_log.splitlines() if 'LIGHTHISTORY' in l]
assert jump_lines == ['reset', 'accepted', 'reset'], jump_lines
_, native_log = run(3, static_shadows=125, native_shadow_on=1, **shadow_options)
assert 'STATICSUN active' not in native_log and 'STATICSUN native owned=0 readable=1' in native_log, native_log[-1600:]
print('static sun: client producer on -> Northlight static sun stays off')
_, provider_log = run(3, static_shadows=125, shadow_provider=0, pivot_correction=0, cache_slices=2, **shadow_options)
assert 'STATICSUN active' not in provider_log, provider_log[-1600:]   # ShadowProvider=0 leaves the client's own shadows
print('static sun: ShadowProvider=0 -> no Northlight static sun')
changed = sum(px[2] < ref[2] - 4 for row, control in zip(shadowed, clear) for px, ref in zip(row, control))
assert 20 < changed < W*H//3, f'static caster changed {changed} pixels'
assert shadowed[:SKY_ROWS] == clear[:SKY_ROWS], 'static sun darkened the sky'
assert all(px[3] == ref[3] for row, control in zip(shadowed, clear) for px, ref in zip(row, control))
print(f'static sun: {changed} receiver pixels darkened by the cached caster')

# Lights-gi step 16: the lighting buffer (step 5) through the fixture's magnified view (NORTHLIGHT_TEST_LOCAL_LIGHTING_VIEW=2; 3 shows the
# light history's output). Its values are zero where the sun lights the receiver and non-zero in the cached caster's shadow, so the
# non-zero texels cover the shadowed pixels the apply darkened above and (within the half-resolution filtering) nothing else.
shadow_mask = {(x, y) for y, (row, control) in enumerate(zip(shadowed, clear)) for x, (px, ref) in enumerate(zip(row, control)) if px[2] < ref[2] - 4}
near_mask = {(x + dx, y + dy) for x, y in shadow_mask for dx in range(-3, 4) for dy in range(-3, 4)}
for view in (2, 3):
    buffer, _ = run(3, static_shadows=125, catalogue_lamps=1, local_lighting_view=view, **shadow_options)
    marked = {(x, y) for y, row in enumerate(buffer) for x, px in enumerate(row) if max(px[:3]) > 8}
    assert shadow_mask <= marked and len(marked - near_mask) < len(shadow_mask) // 4, (view, len(shadow_mask), len(marked), len(marked - near_mask))
unlit, _ = run(3, static_shadows=0, catalogue_lamps=1, local_lighting_view=2, **shadow_options)
assert all(max(px[:3]) <= 8 for row in unlit for px in row), 'the lighting buffer holds light with no shadow'
print(f'lighting buffer: {len(shadow_mask)} shadowed pixels non-zero in the buffer view, none without shadows')

def shadow_darkness_total(frame, baseline):
    return sum(max(0, ref[2]-px[2]) for row, control in zip(frame, baseline) for px, ref in zip(row, control))

# D3D9 shades shadows after its pre-AO copy, so the copy that AO and bloom read holds none.
_, order_log = run(3, static_shadows=125, **dict(shadow_options, ao_strength=100))
assert 'STATICSUN active map=Kalimdor strength=125 afterPreAo=1' in order_log, order_log[-1600:]
# Pass timings merge passes by name and list each at its first occurrence. The pre-AO copy and the apply's copy have
# names of their own, so the apply provably comes after the copy that AO and bloom read.
timing = [l for l in order_log.splitlines() if 'EFFECTS gpu ms per pass' in l][-1]
names = [part.rsplit(' ', 1)[0].strip() for part in timing.split(': ', 1)[1].split(', ')]
assert names.index('actor sun map') < names.index('pre-ao copy') < names.index('static sun copy') < names.index('static sun resolve') < names.index('ao'), names
assert names.index('static sun map convert') < names.index('static sun visibility') < names.index('static sun resolve'), names
print('static sun: actor map first, AO last')

# The AO composite replaces the colour from a copy, so that copy must hold the shadow or AO erases it.
ao_options = dict(shadow_options, ao_strength=100)
ao_clear, _ = run(3, static_shadows=0, **ao_options)
ao_shadowed, _ = run(3, static_shadows=125, **ao_options)
ao_changed = sum(px[2] < ref[2] - 4 for row, control in zip(ao_shadowed, ao_clear) for px, ref in zip(row, control))
assert ao_changed > changed // 2, f'AO erased the static shadow: {ao_changed} darkened pixels with AO vs {changed} without'
assert 'ao shadowed copy' in [part.rsplit(' ', 1)[0].strip() for part in
                              [l for l in order_log.splitlines() if 'EFFECTS gpu ms per pass' in l][-1].split(': ', 1)[1].split(', ')]
print(f'static sun with AO: {ao_changed} receiver pixels darkened')

# D3D9's receiver keys: SoftShadows, ShadowStrength, ShadowContactRadius and ShadowSoftness change the image as on D3D9.
soft_frame, _ = run(3, static_shadows=125, soft_shadows=1, **shadow_options)
hard_frame, _ = run(3, static_shadows=125, soft_shadows=0, **shadow_options)
assert soft_frame != hard_frame, 'SoftShadows=0 and 1 gave the same penumbra'
assert shadow_darkness_total(hard_frame, clear) > 20, 'the hard filter drew no shadow'
weak_frame, _ = run(3, static_shadows=20, **shadow_options)
assert shadow_darkness_total(weak_frame, clear) < shadow_darkness_total(shadowed, clear), 'ShadowStrength=20 is not lighter than 125'
zero_frame, _ = run(3, static_shadows=0, **shadow_options)
assert zero_frame == clear, 'ShadowStrength=0 changed the image'
wide_frame, _ = run(3, static_shadows=125, shadow_contact=250, **shadow_options)
tight_frame, _ = run(3, static_shadows=125, shadow_contact=50, **shadow_options)
assert wide_frame != tight_frame, 'ShadowContactRadius did not change the contact band'
print('static sun receiver: SoftShadows, ShadowStrength and ShadowContactRadius change the image')

# A sun direction step crossfades the old and the new occlusion over one second, as D3D9 does (src/world/shadow_transition.h). The exe
# records four frames over the same images with a fake clock (1000, 1100, 1600, 2600 ms): the sun moves one ShadowDirectionSteps=512
# lattice cell (a jump of .00186, under .002, so the history is kept) at the second frame, which starts the fade at weight 0; the third
# is half-way, the fourth is past the end. A steep sun and a tall caster put the shadow's top edge in view, where one cell moves it by
# a few map texels (the default pose's shadow moves under a texel, which a hard filter cannot show).
write_world_geometry([(24, -4, -60), (24, 4, -60), (24, 4, 18), (24, -4, 18)], [(0, 1, 2, 0), (0, 2, 3, 0)])
def sun_fade_frames(sun_step, **options):
    sun_frames.clear()
    first, log = run(3, sun_step=sun_step, static_shadows=125, shadow_direction_steps=512, **dict(shadow_options, **options))
    raw = {'': bytes(c for row in first for px in row for c in px)}
    raw.update(sun_frames)
    return raw, log

def frame_diff(a, b):
    return sum(abs(a[i] - b[i]) for i in range(0, len(a), 4)), sum(a[i:i + 3] != b[i:i + 3] for i in range(0, len(a), 4))

for soft in (1, 0):
    stepped, step_log = sun_fade_frames('step', soft_shadows=soft)
    still, still_log = sun_fade_frames('same', soft_shadows=soft)
    assert step_log.count('STATICSUN fade start cascade=near') == 1, step_log[-1600:]
    assert 'STATICSUN fade start' not in still_log, still_log[-1600:]
    assert len(set(still.values())) == 1, 'a still sun changed the image'
    assert stepped[''] != stepped['.sunend'], f'SoftShadows={soft}: one lattice cell did not move the shadow'
    assert stepped['.sunfade'] != stepped[''] and stepped['.sunfade'] != stepped['.sunend'], f'SoftShadows={soft}: the mid-fade frame equals an endpoint'
    assert stepped['.sunfade'] != stepped['.sunstep'], f'SoftShadows={soft}: the fade did not advance'
    print(f'static sun fade SoftShadows={soft}: shadow pixels vs start {frame_diff(stepped[".sunfade"], stepped[""])[1]}, vs end {frame_diff(stepped[".sunfade"], stepped[".sunend"])[1]}')
write_world_geometry([(24, -4, 0), (24, 4, 0), (24, 4, 12), (24, -4, 12)], [(0, 1, 2, 0), (0, 2, 3, 0)])
print('static sun fade: a direction step crossfades; a still sun does not (SoftShadows=1 and 0)')

# Lights-gi step 16: light-history convergence. With Lights on, four recordings of a still scene give one image (the accepted history
# keeps its light), and a camera jump that drops the history converges to that same image on the next frames.
steady_history, _ = sun_fade_frames('same', catalogue_lamps=1)
jumped_history, _ = sun_fade_frames('same', catalogue_lamps=1, light_history_jump=50)
assert len(set(steady_history.values()) | set(jumped_history.values())) == 1, 'the light history did not converge to a steady image'
print('light history: a still scene and a dropped history converge to one image')

# Move the wall closer so its shadow covers enough of the fog between the camera and the receiver.
write_world_geometry([(12, -4, 0), (12, 4, 0), (12, 4, 12), (12, -4, 12)], [(0, 1, 2, 0), (0, 2, 3, 0)])
fog_shadow_options = dict(shadow_options, haze_scene='static-sun-fog', static_shadows=125, worldfog=1,
                          fogterrain=0, fognoise=0, static_shadow_far=0)
clear_fog, clear_fog_log = run(3, godrays=0, **fog_shadow_options)
shadow_fog, shadow_fog_log = run(3, godrays=1, **fog_shadow_options)
assert all('STATICSUN active' in log for log in (clear_fog_log, shadow_fog_log))
assert 'WORLDFOG static sun shadows active' not in clear_fog_log
assert 'WORLDFOG static sun shadows active' in shadow_fog_log
changed_fog = sum(max(ref[i] - px[i] for i in range(3)) >= 2
                  for row, control in zip(shadow_fog, clear_fog) for px, ref in zip(row, control))
assert changed_fog > 20, f'static shadows did not change imported scattering ({changed_fog} pixels)'
assert all(px[3] == ref[3] for row, control in zip(shadow_fog, clear_fog) for px, ref in zip(row, control))
print(f'static sun fog: {changed_fog} pixels darkened by shadowing the medium')

# Beyond the near fade, only the far cascade darkens the scene. The far
# arena's packed alpha keeps the transparent half of the stored caster open.
faces = [(0, 1, 2, 0), (0, 2, 3, 0)]
write_world_geometry([(138, -20, 0), (138, 20, 0), (138, 20, 28), (138, -20, 28)], faces, cutout=True)
far_options = dict(shadow_options, haze_scene='static-sun-far')
clear, _ = run(3, static_shadows=0, **far_options)
near_only, near_log = run(3, static_shadows=125, static_shadow_far=0, **far_options)
with_far, far_log = run(3, static_shadows=125, **far_options)
assert near_only == clear and 'STATICSUN far active' not in near_log
assert 'STATICSUN far active' in far_log, far_log[-1500:]
def shadow_darkness(frame, baseline, start=0, end=W):
    return sum(max(0, ref[2]-px[2]) for row, control in zip(frame, baseline)
               for px, ref in zip(row[start:end], control[start:end]))

assert shadow_darkness(with_far, clear, W//2) > 400, 'far caster did not shade the opaque half'
assert shadow_darkness(with_far, clear, 0, W//2-2) < 30, 'far alpha cutout shaded the clear half'
assert with_far[:SKY_ROWS] == clear[:SKY_ROWS], 'far cascade darkened the sky'
assert all(px[3] == ref[3] for row, control in zip(with_far, clear) for px, ref in zip(row, control))

# Terrain casters load out to the regional reach (1120 by default), models only to the far crop (512). The sun sits
# up-sun along +y, behind the receiver's facing side: the same plane 560 yards out shades the far receiver as terrain
# (category 0) and does not as a model (category 2). Its distance along the light stays inside the 1280-yard depth span.
low_sun = dict(far_options, sun_direction='-.2,.96,.2')
both_sides = faces + [(0, 2, 1, 0), (0, 3, 2, 0)]
near_quad = [(100, 90, 0), (100, 91, 0), (100, 91, 1), (100, 90, 1)]
far_quad = [(-300, 560, 0), (300, 560, 0), (300, 560, 120), (-300, 560, 120)]
def far_plane(category):
    for stale in (out / 'world-cache' / 'Kalimdor').glob('*.fg3'):
        stale.unlink()
    write_world_geometry(near_quad, faces)
    write_world_geometry(far_quad, both_sides, tile='30_32', category=category, scene_hash='1' * 64)
clear, _ = run(3, static_shadows=0, **low_sun)
far_plane(2)
as_model, model_log = run(3, static_shadows=125, **low_sun)
far_plane(0)
as_terrain, terrain_log = run(3, static_shadows=125, **low_sun)
assert 'STATICSUN terrain cache ready' in terrain_log and 'SHADOWRANGE map=Kalimdor zone=0 reach=1120' in terrain_log, terrain_log[-1500:]
assert shadow_darkness(as_model, clear) < 100, 'a model beyond the far crop cast a shadow'
assert shadow_darkness(as_terrain, clear) > 400, 'terrain beyond the far crop did not shade the receiver'
# Without the neighbouring tile the world cache has no terrain: the client renders, the reach logs, the terrain is skipped.
(out / 'world-cache' / 'Kalimdor' / '30_32.fg3').unlink()
no_terrain, missing_log = run(3, static_shadows=125, **low_sun)
assert 'STATICSUN terrain cache refused' in missing_log and shadow_darkness(no_terrain, clear) < 100, missing_log[-1500:]
print(f'static sun terrain reach: terrain beyond the far crop shades ({shadow_darkness(as_terrain, clear)}), a model does not')
write_world_geometry([(138, -20, 0), (138, 20, 0), (138, 20, 28), (138, -20, 28)], faces, cutout=True)

# Within the overlap, shared coverage interpolates toward the far result
# instead of fading a continuous shadow into the lit scene.
write_world_geometry([(31, -4.3, -2.2), (31, 4.3, -2.2), (31, 4.3, 10.8), (31, -4.3, 10.8)], faces, untextured_cutoff=.5)  # receiver depth .9364 sits in the near fade band (D3D9's .72-.90 of NearRadius); a depth sweep showed near-only darkness falling from full at .9361 to none at .9367 while the far map fills it in
blend_options = dict(shadow_options, haze_scene='static-sun-blend')
clear, _ = run(3, static_shadows=0, **blend_options)
near_only, _ = run(3, static_shadows=125, static_shadow_far=0, **blend_options)
with_far, _ = run(3, static_shadows=125, **blend_options)
near_darkness = shadow_darkness(near_only, clear)
blended_darkness = shadow_darkness(with_far, clear)
# D3D9's receiver weights the far cascade only past .72 of the near radius in light space (shadowNearBlend). This receiver
# lies inside that, so the far map must not change what the near map already shades; the blend math itself is D3D9's compiled HLSL.
assert near_darkness > 400 and blended_darkness >= near_darkness * .98, (near_darkness, blended_darkness)
print(f'static sun far: cutout coverage and near/far overlap passed ({near_darkness}, {blended_darkness})')

# The cascades follow ShadowDirectionSteps and the near/far intervals (log: first pass renders both, with the interval).
_, cadence_log = run(3, static_shadows=125, far_shadow_interval=4, near_shadow_interval=1, shadow_direction_steps=256, **blend_options)
assert 'STATICSUN cascade near action=R reason=invalid interval=1' in cadence_log, cadence_log[-1600:]
assert 'STATICSUN cascade far action=R reason=invalid interval=4' in cadence_log, cadence_log[-1600:]
steps_frame, _ = run(3, static_shadows=125, shadow_direction_steps=256, **blend_options)
fine_frame, _ = run(3, static_shadows=125, shadow_direction_steps=2048, **blend_options)
print(f'static sun cascades: cadence logged; coarse vs fine direction lattice differ in {sum(a != b for ra, rb in zip(steps_frame, fine_frame) for a, b in zip(ra, rb))} pixels')

# The receiver is behind the model. The static caster in the separate cache
# lies farther from the sun and cannot shade the receiver.
write_world_geometry([(46, -3, 0), (46, 3, 0), (46, 3, 4), (46, -3, 4)], faces)
actor_options = dict(shadow_options, haze_scene='static-sun-actor', static_shadows=125, static_shadow_far=0)
clear, _ = run(3, actor_shadows=0, **actor_options)
shadowed, actor_log = run(3, actor_shadows=1, **actor_options)
# The real client's rigid (one-bone) M2 draws reach the layer with a palette like skinned ones; their pipeline has bone indices
# (location 7) and no blend weights (location 6). The fixture's rigid pose is the same draw on such a pipeline.
rigid_options = dict(actor_options, haze_scene='static-sun-actor-rigid')
rigid, rigid_log = run(3, actor_shadows=1, **rigid_options)
assert 'STATICSUN actors active' in actor_log and 'STATICSUN actors active' in rigid_log, rigid_log[-1600:]
assert shadow_darkness(shadowed, clear) > 400 and shadow_darkness(rigid, clear) > 400, 'a direct actor did not cast its world shadow'
assert rigid == shadowed, 'a rigid pipeline cast a different shadow from the skinned one'
assert shadowed[:SKY_ROWS] == clear[:SKY_ROWS]
assert all(px[3] == ref[3] for row, control in zip(shadowed, clear) for px, ref in zip(row, control))
print('actor sun map: skinned and rigid direct draws cast the same shadow')

# Selection (D3D9's ActorShadowRadius, ActorShadowBudgetMiB, MinSkinnedTriangles, ActorShadowCpuMs). The fixture actor is one
# four-index strip (the layer counts indices/3 = 1), so a floor of 500 removes it and a floor of 1 keeps it. The radius and the budget keep a lone actor (D3D9's radius filter judges
# actors against the player's own body, and the fixture has one actor); the log line carries the effective radius.
floor_frame, floor_log = run(3, actor_shadows=1, min_skinned=500, **actor_options)
assert floor_frame == clear and 'ACTORSHADOW selected=0' in floor_log, floor_log[-1600:]
kept_frame, kept_log = run(3, actor_shadows=1, min_skinned=1, actor_radius=40, actor_budget=16, actor_cpu=3, **actor_options)
assert kept_frame == shadowed and 'ACTORSHADOW selected=1 radius=40 level=0' in kept_log, kept_log[-1600:]
open_frame, open_log = run(3, actor_shadows=1, actor_radius=0, **actor_options)
assert open_frame == shadowed and 'ACTORSHADOW selected=1 radius=0 level=0' in open_log, open_log[-1600:]
# A rigid draw is exempt from the floor, as D3D9's small() exempts rigid draws: the same one-triangle draw on a rigid pipeline stays.
rigid_floor, rigid_floor_log = run(3, actor_shadows=1, min_skinned=500, **rigid_options)
assert rigid_floor == shadowed and 'ACTORSHADOW selected=1' in rigid_floor_log, rigid_floor_log[-1600:]
print('actor selection: the triangle floor removes the actor; radius, budget and CPU budget keep a lone actor; rigid is exempt')

# ActorShadowDetail: 1 rasters the actor into D3D9's 1024 map of 24 yards around the pivot and filters it with the compiled
# contact-hardening entry; 0 puts the actor into the near cascade (merged into the converted near map). Both cast; the edges differ.
coarse_frame, coarse_log = run(3, actor_shadows=1, actor_detail=0, **actor_options)
near_frame, near_log = run(3, actor_shadows=1, actor_detail=1, **actor_options)  # the fixture root is 11 yards from the pivot: outside the map
fine_frame, fine_log = run(3, actor_shadows=1, actor_detail=1, actor_in_detail=1, **actor_options)
assert near_frame == coarse_frame, 'an actor outside the detail map left the near cascade'
assert 'ACTORSHADOW detail map inside=0' not in fine_log and 'ACTORSHADOW detail map' in fine_log and 'ACTORSHADOW detail map' not in coarse_log, fine_log[-1600:]
assert shadow_darkness(coarse_frame, clear) > 400 and shadow_darkness(fine_frame, clear) > 400, 'an actor detail setting lost the shadow'
assert coarse_frame != fine_frame, 'ActorShadowDetail 0 and 1 gave the same actor shadow edges'
# The detail map is 4x finer than the near cascade, so its shadow is no wider. A visibility pass that read the 1024 map at the 256 tile
# step (ActorInfo.y left at 1/256) spread the same actor over 22% more pixels (550 against 452); the sharp map gives 442.
actor_clear, _ = run(3, actor_shadows=0, **actor_options)
def shadow_pixels(frame):
    dark = [max(0, ref[2] - px[2]) for row, control in zip(frame, actor_clear) for px, ref in zip(row, control)]
    limit = max(dark) * .1
    return sum(1 for v in dark if v > limit)
assert shadow_pixels(fine_frame) < shadow_pixels(coarse_frame) * 1.1, (shadow_pixels(fine_frame), shadow_pixels(coarse_frame))
print(f'actor detail map: detail 0 and 1 differ in {sum(a != b for ra, rb in zip(coarse_frame, fine_frame) for a, b in zip(ra, rb))} pixels')
# Project just the actor onto the wall. The static caster cannot shade it.
# The uniform entry and PCSS with zero softness must reconstruct the same edge.
def actor_edge(soft, softness):
    frame, log = run(3, actor_shadows=1, actor_detail=1, actor_in_detail=1,
                     soft_shadows=soft, shadow_softness=softness, **actor_options)
    assert 'ACTORSHADOW detail map inside=1' in log
    assert shadow_darkness(frame, actor_clear) > 400
    return frame

hard_actor = actor_edge(0, 100)
assert actor_edge(1, 0) == hard_actor, 'zero softness changed the uniform actor shadow'
def changed_actor_pixels(frame):
    return sum(a != b for row, control in zip(frame, hard_actor) for a, b in zip(row, control))

mid_changes = changed_actor_pixels(actor_edge(1, 25))
wide_changes = changed_actor_pixels(actor_edge(1, 100))
assert 0 < mid_changes < wide_changes, (mid_changes, wide_changes)
print(f'actor PCSS: zero matches uniform, changed pixels at 25 and 100 are {mid_changes} and {wide_changes}')

# The far cascade replays the selected actors with its own matrix (D3D9 world_directional_pass.inl:324-346). The actor is 100 yards out,
# beyond the near map (48 yards around the pivot), under a low sun that throws its shadow onto the far wall; only the far map can
# carry it. A small far caster out of view keeps the far map alive. Sweep, 2026-12-07: 24 yd casts with either map, 100 yd only with the far one.
write_world_geometry([(150, -1, 60), (150, 1, 60), (150, 1, 62), (150, -1, 62)], faces)
far_scene = dict(shadow_options, haze_scene='static-sun-actor-far', static_shadows=125, actor_distance=100, sun_direction='-.8,0,.6')
((far_off, _), (far_on, far_actor_log), (near_off, _), (near_on, _)) = run_parallel([
    (3, dict(actor_shadows=0, **far_scene)),
    (3, dict(actor_shadows=1, **far_scene)),
    (3, dict(actor_shadows=0, **dict(far_scene, static_shadow_far=0))),
    (3, dict(actor_shadows=1, **dict(far_scene, static_shadow_far=0))),
])
assert 'actor far map' in far_actor_log, far_actor_log[-1600:]
assert shadow_darkness(far_on, far_off) > 400, 'an actor beyond the near cascade did not cast on a far receiver'
assert shadow_darkness(near_on, near_off) == 0, 'the near cascade shaded an actor that lies beyond it'
print(f'actor far cascade: shadow {shadow_darkness(far_on, far_off)} on the far wall with the far map, {shadow_darkness(near_on, near_off)} without')
write_world_geometry([(46, -3, 0), (46, 3, 0), (46, 3, 4), (46, -3, 4)], faces)

# Indirect actor draws are split per sub-draw: the ones whose palette root lies in the detail map go there, the rest stay in the near cascade.
indirect_detail_options = dict(actor_options, haze_scene='static-sun-actor-indirect-indexed')
((indirect_coarse, indirect_coarse_log), (indirect_outside, indirect_outside_log),
 (indirect_fine, indirect_fine_log), (indirect_clear, _)) = run_parallel([
    (3, dict(actor_shadows=1, actor_detail=0, **indirect_detail_options)),
    (3, dict(actor_shadows=1, actor_detail=1, **indirect_detail_options)),
    (3, dict(actor_shadows=1, actor_detail=1, actor_in_detail=1, **indirect_detail_options)),
    (3, dict(actor_shadows=0, **indirect_detail_options)),
])
assert 'ACTORSHADOW detail map' in indirect_fine_log and 'split=1' in indirect_fine_log, indirect_fine_log[-1600:]
assert shadow_darkness(indirect_coarse, indirect_clear) > 400 and shadow_darkness(indirect_fine, indirect_clear) > 400, 'a split indirect actor lost its shadow'
assert indirect_fine != indirect_coarse, 'the detail map did not change the indirect actor shadow'
assert indirect_outside == indirect_coarse, 'an indirect actor outside the detail map left the near cascade'
print('indirect actor detail map: sub-draws split between the near cascade and the detail map')

# The executed GPU commands supply firstInstance and the count. Only the
# skinned draw whose projection rows match the active world can cast a shadow.
indirect_actor_sun = []
for indirect_kind in ('indexed', 'nonindexed'):
    options = dict(actor_options, haze_scene=f'static-sun-actor-indirect-{indirect_kind}')
    clear, _ = run(3, actor_shadows=0, **options)
    shadowed, log = run(3, actor_shadows=1, **options)
    rejected_options = dict(options, haze_scene=options['haze_scene']+'-rejected')
    rejected, _ = run(3, actor_shadows=1, **rejected_options)
    rejected_ref, _ = run(3, actor_shadows=0, **rejected_options)
    darkness = shadow_darkness(shadowed, clear)
    assert 'STATICSUN actor indirect replay batches=1' in log, log[-1600:]
    assert darkness > 400, f'{indirect_kind} actor did not cast a shadow'
    assert rejected == rejected_ref, f'{indirect_kind} foreign projection or zero valid count cast a shadow'
    assert shadowed[:SKY_ROWS] == clear[:SKY_ROWS]
    assert all(px[3] == ref[3] for row, control in zip(shadowed, clear) for px, ref in zip(row, control))
    indirect_actor_sun.append((shadowed, darkness))
assert indirect_actor_sun[0] == indirect_actor_sun[1]
print(f'actor sun map: indexed-count and non-indexed GPU indirect casters passed ({darkness} levels)')

# Mirror the same recorded model through a known horizontal plane. The
# inspector obtains occupancy from the reflected depth, not the RGB output.
mirror_options = dict(directory=fixture_dir, ao_strength=0, haze=0)
left, mirror_log = run(3, actor_mirror=True, haze_scene='static-sun-actor-mirror', **mirror_options)
right, moved_log = run(3, actor_mirror=True, haze_scene='static-sun-actor-mirror-moved', **mirror_options)
rigid, rigid_log = run(3, actor_mirror=True, haze_scene='static-sun-actor-mirror-rigid', **mirror_options)
rigid_ref, _ = run(3, haze_scene='static-sun-actor-mirror-rigid', **mirror_options)

def reflected_pixels(image):
    return {(x, y) for y, row in enumerate(image) for x, pixel in enumerate(row) if pixel[3] == 255 and any(pixel[:3])}

left_pixels, right_pixels = reflected_pixels(left), reflected_pixels(right)
assert 400 < len(left_pixels) < 1600 and len(left_pixels) == len(right_pixels)
assert max(x for x, _ in left_pixels) < W//2 < min(x for x, _ in right_pixels)
assert all(y > H*2//3 for _, y in left_pixels | right_pixels)
assert all('TIDEGLASS actor mirror fixture direct=1' in log for log in (mirror_log, moved_log))
assert 'TIDEGLASS actor mirror fixture' not in rigid_log and rigid == rigid_ref
print(f'Tideglass reflected actor snapshot: {len(left_pixels)} colour and depth hits moved across the waterline view')

# The reflected direct M2 is around 24 yards away. An off-screen archive wall
# at 10 yards protects it, while a wall at 38 yards leaves the actor in front.
(plane_layer.parent / 'water.ini').write_text(
    '[Water]\nEnable = 1\nSurface = 1\nAnimationSeconds = 2.75\nTestRain = 0\n'
    'ReflectionSurfaceFlat = 1\nReflectionResolution = 100\n', encoding='ascii')
receiver_archive(-1)


def reflected_occlusion_batch(wall, specs):
    cache = plane_layer.parent/'world-cache'
    if wall is None:
        (cache/'Kalimdor'/'32_32.fg3').unlink(missing_ok=True)
    else:
        write_world_geometry([(wall, -30, -.8), (wall, 30, -.8), (wall, 30, 30), (wall, -30, 30)], faces,
                             cache_root=cache)
    return run_parallel([
        (3, dict(plane_options, haze_scene='static-sun-actor-mirror', water_scene=scene,
                 actor_occlusion=actors, static_mirror=1, tideglass_actor_mirror=int(actors),
                 tideglass_reflection_view=6))
        for actors, scene in specs
    ])


((far_wall, far_wall_log), (far_ref, _),
 (screen_wall, screen_wall_log), (screen_ref, _),
 (subpixel, subpixel_log), (subpixel_ref, _)) = reflected_occlusion_batch(38, [
    (True, 'reflection-pools'), (False, 'reflection-pools'),
    (True, 'reflection-pools-screen'), (False, 'reflection-pools-screen'),
    (True, 'reflection-pools-subpixel'), (False, 'reflection-pools-subpixel'),
])
((near_wall, near_wall_log), (near_ref, _)) = reflected_occlusion_batch(10, [
    (True, 'reflection-pools'), (False, 'reflection-pools'),
])
((no_archive, no_archive_log), (no_archive_ref, _)) = reflected_occlusion_batch(None, [
    (True, 'reflection-pools'), (False, 'reflection-pools'),
])
assert all('TIDEGLASS actor reflection submitted flat-plane static-cache' in log
           for log in (far_wall_log, near_wall_log, screen_wall_log, subpixel_log)), far_wall_log[-2400:]
assert near_wall == near_ref and screen_wall == screen_ref and no_archive == no_archive_ref
assert 'TIDEGLASS actor reflection submitted' not in no_archive_log and 'TIDEGLASS static mirror active' not in no_archive_log
actor_pixels = [(x,y) for y in range(H) for x in range(W) if far_wall[y][x] != far_ref[y][x]]
assert len(actor_pixels) > 40 and all(10 <= x < W//2 and y > H//2 for x,y in actor_pixels)
assert all(far_wall[y][x] == (255,0,255,far_ref[y][x][3]) for x,y in actor_pixels)
assert sum(a != b and a[:3] == (255,0,255) for row, control in zip(subpixel, subpixel_ref) for a,b in zip(row, control)) > 40
print(f'Tideglass actor reflection: {len(actor_pixels)} pixels in front of scenery; nearer static and screen hits won')

# One authored catalogue record lights the opaque plane. The second record is a
# kind 2 model emitter, which D3D9 parity now admits too (count=2).
catalogue = out / 'world-cache/lights/Kalimdor.fgl'
catalogue.parent.mkdir(parents=True, exist_ok=True)
catalogue.write_bytes(b'FGL1' + struct.pack('<3I', 2, 48, 2) +
                      struct.pack('<8fQII', 24, 0, -4, .8, .2, .08, 1, 9, 1, 3, 0) +
                      struct.pack('<8fQII', 24, -12, -4, 0, 0, 1, 1, 9, 2, 2, 0))
lamp_options = dict(directory=fixture_dir, haze_scene='catalogue-lamps', ao_strength=0, haze=0, static_shadows=0)
# Lights-gi step 7: the lamps are summed into D3D9's half-resolution local-lighting buffer. The buffer is read through the
# fixture debug view (NORTHLIGHT_TEST_LOCAL_LIGHTING_VIEW replaces the frame by it) until step 8 composites it into the image.
plain, plain_log = run(3, catalogue_lamps=0, **lamp_options)
clear, clear_log = run(3, catalogue_lamps=0, local_lighting_view=1, **lamp_options)
lit, lamp_log = run(3, catalogue_lamps=1, local_lighting_view=1, **lamp_options)
assert 'LOCALLIGHTS' not in clear_log and clear == plain, 'a gate that is off produced a local-lighting buffer'
assert 'LOCALLIGHTS active map=Kalimdor count=2 batches=1 ' in lamp_log, lamp_log[-1500:]
assert 'WORLDLIGHTING' not in clear_log and 'WORLDLIGHTING entry=WorldLightingUnshadowed sun=0' in lamp_log, lamp_log[-1500:]
# Directional shadows off: no visibility, so no distance pass or RemovalSmooth, and TemporalLight writes the distance itself.
assert 'LIGHTHISTORY reset removal=0 distance=temporal' in lamp_log, lamp_log[-1500:]
# The red lamp (24, 0, -4) and the blue lamp (24, -12, -4) have 9-yard radii: each lights its own receiver pixels, nothing else.
red_lit = sum(px[2] > 4 for row in lit for px in row)
blue_lit = sum(px[0] > 4 for row in lit for px in row)
assert red_lit > 20 and blue_lit > 20 and red_lit + blue_lit < W*H//3, (red_lit, blue_lit)
assert all(px[:3] == (0, 0, 0) for row in lit[:SKY_ROWS] for px in row), 'catalogue lamp lit the sky'
# Outside the radii: the red lamp is centred on screen (its 9-yard sphere spans about x 127-192), the blue lamp lies to its left
# (x 49-120). Nothing is lit left of 40 or right of 220, the blue light stays left of the red lamp's centre, and the red light
# stays out of the blue lamp's side.
lit_x = [x for row in lit for x, px in enumerate(row) if px[:3] != (0, 0, 0)]
assert min(lit_x) >= 40 and max(lit_x) < 220, (min(lit_x), max(lit_x))
assert all(x < W//2 for row in lit for x, px in enumerate(row) if px[0] > 4), 'blue light beyond its lamp'
assert all(x >= W//3 for row in lit for x, px in enumerate(row) if px[2] > 4), 'red light beyond its lamp'
# Lights-gi step 8: WorldComposite reads the buffer, so the lamps are in the final image (the pixel check step 7 moved to the view).
final, final_log = run(3, catalogue_lamps=1, **lamp_options)
assert 'WORLDCOMPOSITE active map=Kalimdor local=1 ' in final_log and 'STATICSUN active' not in final_log, final_log[-1500:]
final_red = sum(px[2] > ref[2] + 4 for row, control in zip(final, plain) for px, ref in zip(row, control))
final_blue = sum(px[0] > ref[0] + 4 for row, control in zip(final, plain) for px, ref in zip(row, control))
print(f'WorldComposite lamps: final image red {final_red} and blue {final_blue} pixels lit (buffer: {red_lit}, {blue_lit})')
assert final_red > 20 and final_blue > 20 and final_red + final_blue < W*H//3, (final_red, final_blue)
assert final[:SKY_ROWS] == plain[:SKY_ROWS], 'catalogue lamp lit the sky'
assert all(px[3] == ref[3] for row, control in zip(final, plain) for px, ref in zip(row, control))
assert all(x < W//2 for row, control in zip(final, plain) for x, (px, ref) in enumerate(zip(row, control)) if px[0] > ref[0] + 4), 'blue light beyond its lamp'
assert all(x >= W//3 for row, control in zip(final, plain) for x, (px, ref) in enumerate(zip(row, control)) if px[2] > ref[2] + 4), 'red light beyond its lamp'
# The scene copy is taken whenever the composite runs, with AO and bloom both off, and so is the post-composite copy.
composite_timing = [l for l in final_log.splitlines() if 'EFFECTS gpu ms per pass' in l][-1]
composite_names = [part.rsplit(' ', 1)[0].strip() for part in composite_timing.split(': ', 1)[1].split(', ')]
assert composite_names.index('pre-ao copy') < composite_names.index('world composite') < composite_names.index('ao shadowed copy'), composite_names
# One lamp (the nearer red one) lights only its own side.
final_one, _ = run(3, catalogue_lamps=1, catalogue_lamp_limit=1, **lamp_options)
assert sum(px[2] > ref[2] + 4 for row, control in zip(final_one, plain) for px, ref in zip(row, control)) > 20
assert all(px[0] <= ref[0] + 4 for row, control in zip(final_one, plain) for px, ref in zip(row, control)), 'limit 1 lit the blue lamp'
# AO on with one lamp: the AO composite reads the post-composite copy, so the lamp's light survives it.
ao_lamp_options = dict(lamp_options, ao_strength=100)
ao_plain, _ = run(3, catalogue_lamps=0, **ao_lamp_options)
ao_final, ao_final_log = run(3, catalogue_lamps=1, **ao_lamp_options)
ao_red = sum(px[2] > ref[2] + 4 for row, control in zip(ao_final, ao_plain) for px, ref in zip(row, control))
print(f'WorldComposite lamps with AO: {ao_red} red pixels lit (without AO: {final_red})')
assert 'WORLDCOMPOSITE active' in ao_final_log and ao_red > final_red // 2, f'AO erased the lamp light: {ao_red} vs {final_red}'
# LocalLightLimit=1 keeps one lamp (the nearer red one).
one, one_log = run(3, catalogue_lamps=1, catalogue_lamp_limit=1, local_lighting_view=1, **lamp_options)
assert 'LOCALLIGHTS active map=Kalimdor count=1 batches=1 ' in one_log, one_log[-1500:]
assert sum(px[2] > 4 for row in one for px in row) == red_lit and all(px[0] <= 4 for row in one for px in row), 'limit 1 kept the wrong lamp'
print(f'local lights: red lamp {red_lit} and blue lamp {blue_lit} pixels in the local-lighting buffer; limit 1 keeps one')

# Lights-gi step 16: with the world cache present, neither missing-cache line is logged (AC-9's negative).
assert 'cache missing' not in lamp_log and 'cache missing' not in final_log, lamp_log[-1500:]
# Every Lights and Gi key set but no Lights/Gi evidence token (only Shadows is requested).
no_token = dict(LocalLights=1, LocalLightLimit=64, EquipmentLights=1, AttachedLightShadows=1, AttachedShadowInner=50, PointShadows=1,
                PointShadowLimit=4, PointShadowDistance=48, PointShadowRefreshMs=0, PointShadowFacesPerFrame=1,
                PointShadowAdaptiveRefresh=1, ShadowRefreshCpuMs=2, GI=1, GIStrength=100, GIBrightness=100, GIChunkRadius=1,
                GIDistance=36, GIDynamicProbes=1, GIPrelitMix=50, GIPreserveRigidRoomLight=1, GIProbeAhead=1, GIProbeMoveStep=1,
                GIThreads=2, GIRays=64, GIBounces=2, GIFastBVH=1)
no_token_frame, no_token_log = run(3, quality=no_token, **lamp_options)
# Lights and Gi are accepted families: their keys take effect without a token, so the gates are open and the frame is not the plain one.
assert 'GATE evidence=Shadows accepted=' in no_token_log and 'Local lights' in no_token_log and 'GI' in no_token_log, no_token_log[-800:]
assert no_token_frame != plain and 'LOCALLIGHTS active' in no_token_log and 'WORLDLIGHTING' in no_token_log, no_token_log[-1500:]
# A flash record (kind 2, source id 0xfed...) draws as a LocalFlash batch and lights its receiver; D3D9's flash lights come from this
# batch alone (no particle lights exist on the layer, step 11).
catalogue_records = catalogue.read_bytes()
catalogue.write_bytes(b'FGL1' + struct.pack('<3I', 2, 48, 1) + struct.pack('<8fQII', 24, 0, -4, .8, .8, .2, 1, 9, (0xfed << 52) | 1, 2, 32))
flash_frame, flash_log = run(3, catalogue_lamps=1, local_lighting_view=1, **lamp_options)
catalogue.write_bytes(catalogue_records)
assert 'LOCALLIGHTS active map=Kalimdor count=1 batches=1 wide=0 flash=1 ' in flash_log, flash_log[-1500:]
flash_lit = sum(max(px[:3]) > 4 for row in flash_frame for px in row)
assert 20 < flash_lit < W*H//3 and all(px[:3] == (0, 0, 0) for row in flash_frame[:SKY_ROWS] for px in row), flash_lit
print(f'lights: gated keys without a token change nothing; a flash batch lights {flash_lit} buffer pixels')

# Lights-gi step 9 Part B: the receiver marks (src/vklayer/receiver_marks.inl).
check_receiver_marks(run, manifest, original, lamp_options, W, H)

# The same authored catalog lights the atmosphere even with direct lamps off.
fog_options = dict(lamp_options, worldfog=1, fognoise=0, catalogue_lamps=0, haze_scene='catalogue-fog')
for medium, options in (('imported', fog_options),
                        ('regional', dict(fog_options, worldfog=0, regionalfog=1, haze_scene='catalogue-fog-regional'))):
    clear, _ = run(3, catalogue_fog=0, **options)
    glow, log = run(3, catalogue_fog=1, **options)
    assert f'CATALOGUEFOG active map=Kalimdor medium={medium}' in log, log[-2400:]
    assert 'LOCALLIGHTS' not in log
    changed = sum(p[2] > b[2] + 1 for row, control in zip(glow, clear) for p, b in zip(row, control))
    assert 20 < changed < W*H//3, (medium, changed)
    assert glow[H//2][W//2] == clear[H//2][W//2], f'{medium} lamp crossed foreground depth'
    assert all(p[3] == b[3] for row, control in zip(glow, clear) for p, b in zip(row, control))
    print(f'catalogue fog ({medium}): {changed} pixels lit behind foreground depth')

missing = dict(fog_options, haze_scene='catalogue-fog-no-terrain')
clear, _ = run(3, catalogue_fog=0, **missing)
glow, log = run(3, catalogue_fog=1, **missing)
assert glow == clear and 'CATALOGUEFOG active' not in log, 'lamp scattering used an unavailable terrain field'

clear, _ = run(3, quads=True, catalogue_fog=0, **fog_options)
glow, log = run(3, quads=True, catalogue_fog=1, **fog_options)
assert 'CATALOGUEFOG active' in log, log[-2400:]
# The transparent effect (left) keeps its own colour; liquid (right) writes depth, so the scattering reaches it.
assert all(g[:W//2] == c[:W//2] for g, c in zip(glow[SKY_ROWS:], clear[SKY_ROWS:])), 'lamp scattering covered transparent effects'
assert all(a[3] == b[3] for g, c in zip(glow, clear) for a, b in zip(g, c)), 'lamp scattering changed world alpha'

# Exercise the exact secondary, register storage and world-pass ownership path
# with one synthetic source and the shared Native lamp scattering shaders.
equipment_hash = 14695981039346656037
for byte in (shaders/'model.vert.spv').read_bytes():
    equipment_hash = ((equipment_hash ^ byte) * 1099511628211) & ((1 << 64) - 1)
equipment_options = dict(fog_options, equipment_fog_hash=f'{equipment_hash:016x}')
clear, _ = run(3, equipment_fog=0, equipment_fog_bank='valid', **equipment_options)
light, log = run(3, equipment_fog=1, equipment_fog_trace=1, equipment_fog_bank='valid', **equipment_options)
assert 'STOCKM2FOGLIGHT active map=Kalimdor medium=imported' in log, log[-2400:]
assert re.search(r'STOCKM2FOGLIGHT trace .*result=accepted binds=1 draws=1 direct=1 indirect=0 withoutJournal=0 .*reads=1 missing=0', log), log[-2400:]
assert 'LOCALLIGHTS' not in log and 'CATALOGUEFOG active' not in log
changed = sum(px[2] > base[2] + 1 for row, control in zip(light, clear) for px, base in zip(row, control))
assert 20 < changed < W*H//3, changed
assert light[H//2][W//2] == clear[H//2][W//2]
assert all(px[3] == base[3] for row, control in zip(light, clear) for px, base in zip(row, control))
for bank in ('invalid', 'unexecuted'):
    clear, _ = run(3, equipment_fog=0, equipment_fog_bank=bank, **equipment_options)
    dark, log = run(3, equipment_fog=1, equipment_fog_bank=bank, **equipment_options)
    assert dark == clear and 'STOCKM2FOGLIGHT active' not in log, bank
clear, _ = run(3, catalogue_fog=1, equipment_fog=0, equipment_fog_bank='duplicate', **equipment_options)
dark, log = run(3, catalogue_fog=1, equipment_fog=1, equipment_fog_bank='duplicate', **equipment_options)
assert dark == clear and 'STOCKM2FOGLIGHT active' not in log, log[-2400:]
print(f'stock M2 light fog: {changed} pixels lit. Invalid, unexecuted and already-authored sources were ignored')

# Lights-gi step 10: the same fixture bank lights the receiver through the direct pass with Fog off (lamp fog is a Fog-family
# feature and stays out). The extra frames give the equipment tracker's fade-in a running session.
equipment_lamp_options = dict(lamp_options, equipment_fog_hash=f'{equipment_hash:016x}', extra_frames=12)
((eq_off, eq_off_log), (eq_on, eq_log),
 (inv_clear, _), (inv_dark, inv_log),
 (unex_clear, _), (unex_dark, unex_log)) = run_parallel([
    (3, dict(catalogue_lamps=1, equipment_lights=0, equipment_fog_bank='valid', **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=1, equipment_fog_bank='valid', **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=0, equipment_fog_bank='invalid', **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=1, equipment_fog_bank='invalid', **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=0, equipment_fog_bank='unexecuted', **equipment_lamp_options)),
    (3, dict(catalogue_lamps=1, equipment_lights=1, equipment_fog_bank='unexecuted', **equipment_lamp_options)),
])
assert 'EQUIPMENTLIGHTS active map=Kalimdor banks=1' in eq_log and 'EQUIPMENTLIGHTS' not in eq_off_log, eq_log[-2400:]
assert 'STOCKM2FOGLIGHT' not in eq_log and 'CATALOGUEFOG active' not in eq_log
eq_lit = sum(px[2] > ref[2] + 4 for row, control in zip(eq_on, eq_off) for px, ref in zip(row, control))
assert 20 < eq_lit < W*H//3, eq_lit
assert eq_on[:SKY_ROWS] == eq_off[:SKY_ROWS], 'equipment light lit the sky'
assert all(px[3] == ref[3] for row, control in zip(eq_on, eq_off) for px, ref in zip(row, control))
for bank, clear, dark, log in (('invalid', inv_clear, inv_dark, inv_log),
                               ('unexecuted', unex_clear, unex_dark, unex_log)):
    assert dark == clear and 'EQUIPMENTLIGHTS' not in log, bank
print(f'equipment lights: {eq_lit} receiver pixels lit by one light bank with Fog off; invalid and unexecuted banks add none')

# The nearer blue source lights the receiver. Only the red lamp initially casts a shadow.
point_shadow_layer = out / 'catalogue-shadow/northlight'
point_shadow_layer.mkdir(parents=True, exist_ok=True)
for name in ('northlight.vulkan.dll', 'northlight.vulkan.manifest.json'):
    copy2(fixture_dir / name, point_shadow_layer / name)
point_shadow_cache = write_world_geometry([(26, -13.2, -5.2), (26, -10.8, -5.2), (26, -10.8, -2.8), (26, -13.2, -2.8)],
                                          [(0, 1, 2, 0), (0, 2, 3, 0)], cache_root=point_shadow_layer.parent / 'world-cache')
point_shadow_tile = point_shadow_cache / 'Kalimdor/32_31.fg3'
copy2(point_shadow_cache / 'Kalimdor/32_32.fg3', point_shadow_tile)
(point_shadow_cache / 'lights/Kalimdor.fgl').write_bytes(b'FGL1' + struct.pack('<3I', 2, 48, 2) +
    struct.pack('<8fQII', 20, -13, -4, 0, 0, .8, 1, 13, 30, 3, 0) +
    struct.pack('<8fQII', 24, -12, -4, .95, 0, 0, 1, 9, 40, 3, 2))
point_shadow_options = dict(lamp_options, directory=point_shadow_layer, haze_scene='catalogue-point-shadow')
base, _ = run(3, catalogue_lamps=0, **point_shadow_options)
unshadowed, _ = run(3, catalogue_lamps=1, **point_shadow_options)
assert unshadowed != base and unshadowed[:SKY_ROWS] == base[:SKY_ROWS], 'the composite did not light the lamps'
shadowed, log = run(3, recreate=True, catalogue_lamps=1, catalogue_point_shadows=1,
                    catalogue_point_shadow='repeat', **point_shadow_options)
assert 'POINTSHADOW cubes ready slots=4' in log and 'POINTSHADOW refresh' in log, log[-2400:]
assert 'POINTSHADOW unavailable' not in log, log[-2400:]
assert log.count('CATALOGUEPOINTSHADOW caster cache ready map=Kalimdor id=40 triangles=2') >= 1, log[-2400:]
assert shadowed[:SKY_ROWS] == unshadowed[:SKY_ROWS] == base[:SKY_ROWS]
# A cube can only remove light: no pixel gets brighter than the unshadowed composite, and the occluder shades some of it.
assert all(s[i] <= u[i] + 2 for a, original in zip(shadowed, unshadowed) for s, u in zip(a, original) for i in range(3)), \
    'a shadowed lamp added light'
shaded = sum(any(s[i] < u[i] - 4 for i in range(3)) for a, original in zip(shadowed, unshadowed) for s, u in zip(a, original))
assert 20 < shaded < W*H//2, shaded
print(f'point shadow cubes: {shaded} receiver pixels shaded by the red lamp')
# Enable the blue shadow and add a second piece only its wider crop sees. The repeat fixture
# waits after each slot, while the normal path builds both crops from the same device cache.
lamp_file = point_shadow_cache / 'lights/Kalimdor.fgl'
original_lamps = lamp_file.read_bytes()
lamp_file.write_bytes(original_lamps[:16] + struct.pack('<8fQII', 20, -13, -4, 0, 0, .8, 1, 13, 30, 3, 2) + original_lamps[64:])
wide_tile = point_shadow_cache / 'Kalimdor/31_31.fg3'
write_world_geometry([(20, 0, -5), (20, 0.1, -5), (20, 0.1, -3), (20, 0, -3)],
                     [(0, 1, 2, 0), (0, 2, 3, 0)], cache_root=point_shadow_cache,
                     tile='31_31', category=1, scene_hash='1' * 64)
both = dict(point_shadow_options, catalogue_lamps=1, catalogue_point_shadows=1)
serial, _ = run(3, catalogue_point_shadow='repeat', **both)
concurrent, worker_log = run(3, extra_frames=8, **both)
for source, triangles in ((30, 4), (40, 2)):
    assert f'caster cache ready map=Kalimdor id={source} triangles={triangles} ' in worker_log, worker_log[-2400:]
assert concurrent == serial, 'concurrent point-shadow crops changed the final frame'
unclipped, full_log = run(3, catalogue_point_shadow='unclipped', **both)
assert unclipped == serial, 'per-face clipping changed the lamp shadow'
def face_refs(text, source):
    return int(re.search(rf'caster cache ready map=Kalimdor id={source} .*?faceRefs=(\d+)', text).group(1))
for source, triangles in ((30, 4), (40, 2)):
    assert face_refs(worker_log, source) < face_refs(full_log, source) == triangles * 6
lamp_file.write_bytes(original_lamps)
wide_tile.unlink()
# The limit and the face budget: one slot still lights both lamps (the second stays unshadowed); one face per frame converges on later frames.
one, one_log = run(3, catalogue_lamps=1, catalogue_point_shadows=1, point_shadow_limit=1, catalogue_point_shadow='repeat', **point_shadow_options)
assert 'POINTSHADOW cubes ready slots=1' in one_log, one_log[-2400:]
assert all(o[i] >= s[i] - 2 for a, original in zip(one, shadowed) for o, s in zip(a, original) for i in range(3)), 'one slot shaded more than two'
budget, log = run(3, catalogue_lamps=1, catalogue_point_shadows=1, catalogue_point_shadow='budget', **point_shadow_options)
assert budget == unshadowed and 'POINTSHADOW refresh' not in log, 'over-budget geometry reached the point cubes'
assert 'reason=triangle limit exceeded' in log, log[-2400:]
# PointShadowFacesPerFrame (quality key): a cold cube draws all six faces on its first refresh; with one face per frame the later
# refreshes of the same cube cycle one face each (the log line follows every change of slots and faces).
def point_refreshes(text):
    return [line.split('POINTSHADOW refresh map=Kalimdor ')[1] for line in text.splitlines() if 'POINTSHADOW refresh' in line]
cycle_options = dict(point_shadow_options, catalogue_lamps=1, point_shadows=1, point_shadow_slots=4, point_shadow_distance=48,
                     point_shadow_refresh_ms=0, extra_frames=10, quality={'WorldShadows': 1, 'ShadowStrength': 0})
_, six_log = run(3, point_shadow_faces_per_frame=6, **cycle_options)
_, cycle_log = run(3, point_shadow_faces_per_frame=1, **cycle_options)
assert point_refreshes(six_log) == ['slots=1 faces=6 limit=4'], six_log[-1500:]
assert point_refreshes(cycle_log) == ['slots=1 faces=6 limit=4', 'slots=1 faces=1 limit=4'], cycle_log[-1500:]
point_shadow_tile.unlink()
incomplete, log = run(3, catalogue_lamps=1, catalogue_point_shadows=1, catalogue_point_shadow='missing', **point_shadow_options)
assert incomplete == unshadowed and 'POINTSHADOW refresh' not in log, 'incomplete geometry reached the point cubes'
assert 'reason=missing required tiles' in log, log[-2400:]

# AttachedShadowInner (hundredths of a yard): a held light's own holder sits inside this radius and is not a caster. The equipment bank's
# light is at (24, -11, -4); a caster quad 0.6 yards in front of it shades the receiver unless the inner sphere covers it. The sphere only
# applies below the light's range (about 2 yards here), so 3 yards leaves the caster in.
write_world_geometry([(24.6, -11.6, -4.6), (24.6, -10.4, -4.6), (24.6, -10.4, -3.4), (24.6, -11.6, -3.4)], [(0, 1, 2, 0), (0, 2, 3, 0)],
                     cache_root=point_shadow_cache)
for tile in ('31_31', '31_32', '32_31', '32_33', '33_31', '33_32', '33_33', '31_33'):
    copy2(point_shadow_cache / 'Kalimdor/32_32.fg3', point_shadow_cache / f'Kalimdor/{tile}.fg3')
(point_shadow_cache / 'lights/Kalimdor.fgl').write_bytes(struct.pack('<4s3I', b'FGL1', 2, 48, 0))
attached_options = dict(point_shadow_options, catalogue_lamps=1, equipment_lights=1, equipment_fog_hash=f'{equipment_hash:016x}',
                        equipment_fog_bank='valid', extra_frames=14, catalogue_point_shadow='wait', point_shadows=1,
                        point_shadow_slots=4, point_shadow_distance=48, quality={'WorldShadows': 1, 'ShadowStrength': 0})
((held_plain, _), (held_cast, held_log), (held_inner, _), (held_wide, _)) = run_parallel([
    (3, dict(attached_light_shadows=0, **attached_options)),
    (3, dict(attached_light_shadows=1, attached_shadow_inner=0, **attached_options)),
    (3, dict(attached_light_shadows=1, attached_shadow_inner=150, **attached_options)),
    (3, dict(attached_light_shadows=1, attached_shadow_inner=300, **attached_options)),
])
assert 'POINTSHADOW refresh map=Kalimdor slots=1' in held_log, held_log[-1500:]
held_shaded = sum(any(px[i] < ref[i] - 4 for i in range(3)) for row, control in zip(held_cast, held_plain) for px, ref in zip(row, control))
assert held_shaded > 100, f'the attached light cast no shadow: {held_shaded}'
assert held_inner == held_plain, 'a caster inside AttachedShadowInner still shaded the receiver'
assert held_wide == held_cast, 'AttachedShadowInner at or past the light range changed the shadow'
print(f'attached light: {held_shaded} receiver pixels shaded by a caster; the inner sphere removes it')
check_lamp_shadows(run, write_world_geometry, fixture_dir, out)

# The reflector is offscreen and present only in the world cache. The GPU sees
# its bounced light through the CPU-solved probes surrounding the receiver.
write_world_geometry([(-5, -24, -18), (-5, 24, -18), (-5, 24, 18), (-5, -24, 18)],
                     [(0, 1, 2, 0), (0, 2, 3, 0)], normal=(1, 0, 0))
probe_options = dict(directory=fixture_dir, haze_scene='local-probe-gi', ao_strength=0, haze=0,
                     static_shadows=0, catalogue_lamps=0)
clear, clear_log = run(3, probe_gi=0, **probe_options)
lit, probe_log = run(3, probe_gi=1, **probe_options)
assert 'LOCALPROBEGI active' not in clear_log
assert re.search(r'LOCALPROBEGI active map=Kalimdor n=\d+ valid=[1-9]\d* ', probe_log), probe_log[-2000:]
assert 'geometry missing' not in probe_log, probe_log[-2000:]   # AC-9's negative: the cache exists
changed = sum(px[2] > ref[2] + 3 for row, control in zip(lit, clear) for px, ref in zip(row, control))
assert 20 < changed < W*H, f'local probe GI changed {changed} receiver pixels'
assert lit[:SKY_ROWS] == clear[:SKY_ROWS], 'local probe GI applied to the sky'
assert all(px[3] == ref[3] for row, control in zip(lit, clear) for px, ref in zip(row, control))
print(f'local probe GI: {changed} receiver pixels lit by a cached offscreen reflector')

# The unpulsed catalogue source is behind the camera. Its influence sphere
# reaches the offscreen reflector and ends before the visible receiver.
catalogue.write_bytes(struct.pack('<4s3I', b'FGL1', 2, 48, 1) +
                      struct.pack('<8fQII', -4, 0, 0, 0, 25, 0, 0, 3.5, 1, 3, 0))
point_options = dict(probe_options, catalogue_lamps=1)
direct_only, _ = run(3, probe_gi=0, **point_options)
assert direct_only == clear, 'direct catalogue lighting reached the visible receiver'
point_bounce, point_log = run(3, probe_gi=1, **point_options)
assert 'LOCALPROBEGI catalogue bounce map=Kalimdor points=1' in point_log, point_log[-2000:]
changed = sum(px[1] > ref[1] + 3 for row, control in zip(point_bounce, lit) for px, ref in zip(row, control))
assert changed > 20, f'catalogue lamp bounce changed {changed} receiver pixels'
assert point_bounce[:SKY_ROWS] == lit[:SKY_ROWS], 'catalogue bounce lit the sky'
assert all(px[3] == ref[3] for row, control in zip(point_bounce, lit) for px, ref in zip(row, control))
print(f'local probe GI catalogue bounce: {changed} receiver pixels lit by the offscreen lamp')
# D3D9 has no night or outdoor gate on GI; its strength is the only control. Zero removes the bounce, a larger value brightens it.
off, off_log = run(3, probe_gi=1, probe_gi_strength=0, **probe_options)
assert 'LOCALPROBEGI active' not in off_log and off == clear, 'GIStrength=0 left probe GI on'
strong, _ = run(3, probe_gi=1, probe_gi_strength=200, **probe_options)
gain = sum(px[2] > ref[2] + 3 for row, control in zip(strong, lit) for px, ref in zip(row, control))
assert gain > 20, f'a stronger GI brightened {gain} receiver pixels'

# Lights-gi step 15: dynamic probes. An actor draw's palette root becomes a box in the probe solver's scene (the log line follows the
# change from none to some); the key off sends none. The fixture's actor stands next to the camera, far from the receiver, so the frame
# itself is not asserted to change.
dyn_options = dict(directory=fixture_dir, haze_scene='static-sun-actor', ao_strength=0, haze=0, static_shadows=0, extra_frames=60)
# Lights-gi step 16 (AC-9): no world cache beside the layer. Each missing-cache line is logged once for the map, though the lamp load runs
# on every region reload and probe GI retries every 3 seconds (75 frames 50 ms apart cover more than one retry).
no_cache_layer = out / 'no-cache/northlight'
no_cache_layer.mkdir(parents=True, exist_ok=True)
for name in ('northlight.vulkan.dll', 'northlight.vulkan.manifest.json'):
    copy2(fixture_dir / name, no_cache_layer / name)
((_, dyn_off_log), (_, dyn_on_log), (_, no_cache_log)) = run_parallel([
    (3, dict(probe_gi=1, gi_dynamic_probes=0, **dyn_options)),
    (3, dict(probe_gi=1, gi_dynamic_probes=1, **dyn_options)),
    (3, dict(catalogue_lamps=1, probe_gi=1, extra_frames=75, **dict(lamp_options, directory=no_cache_layer))),
])
assert 'LOCALPROBEGI active map=Kalimdor' in dyn_off_log and 'LOCALPROBEGI active map=Kalimdor' in dyn_on_log, dyn_on_log[-1500:]
assert 'LOCALPROBEGI actors' not in dyn_off_log, dyn_off_log[-1500:]
assert 'LOCALPROBEGI actors map=Kalimdor count=1' in dyn_on_log, dyn_on_log[-1500:]
assert no_cache_log.count('LOCALLIGHTS cache missing map=Kalimdor') == 1, no_cache_log[-1500:]
assert no_cache_log.count('LOCALPROBEGI geometry missing map=Kalimdor') == 1, no_cache_log[-1500:]
print('missing world cache: one LOCALLIGHTS and one LOCALPROBEGI line for the map')

# Sky parity slice GPU checks (Step 3+): Horizon Haze, NightBrightness, twilight fill, etc.
check_sky_gpu(out, fixture_dir, run, W, H, SKY_ROWS)
check_fog_gpu(out, fixture_dir, run, W, H, SKY_ROWS, write_world_geometry)

# Lights-gi step 16 (AC-6): with both gates off the output equals the build from before the Lights/Gi split.
check_gates_off(run, write_world_geometry, fixture_dir)
vk_validation.check_logs(validation_logs)
print('vklayer gpu: all checks passed')
