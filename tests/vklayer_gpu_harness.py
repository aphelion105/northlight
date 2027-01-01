"""Private working files and rendering helpers for each Vulkan GPU test process."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from shutil import copy2
import shutil
import os
import struct
import subprocess
import sys
import threading

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer  # noqa: E402
import vk_validation  # noqa: E402
from vklayer_fixture_files import stage_layer  # noqa: E402

W, H = 320, 180
BOX = (W * 3 // 8, H * 3 // 8, W * 3 // 8 + W // 4, H * 3 // 8 + H // 3)   # x0, y0, x1, y1 (exclusive)
SKY_ROWS = H // 4

out = fp.output_dir()
layer_dir = out / 'layer'
fixture_dir = out / 'haze-layer'
exe = out / 'vklayer-gpu.exe'
shaders = out / 'vklayer-shaders'

# The runner publishes only a completed build. Direct script runs build locally.
# Even the manifest and DLL directories must be private (settings, logs and caches).
if shared := os.environ.get('NORTHLIGHT_TEST_SHARED_BUILD'):
    source = Path(shared)
    for directory in (layer_dir, fixture_dir):
        stage_layer(source / directory.name, directory)
    try:
        os.link(source / exe.name, exe)
    except OSError:
        copy2(source / exe.name, exe)
    shaders.mkdir(parents=True, exist_ok=True)
    for item in (source / shaders.name).iterdir():
        dst = shaders / item.name
        if item.suffix == '.spv' and not dst.exists():
            try:
                os.link(item, dst)
            except OSError:
                copy2(item, dst)
        elif item.is_file():
            copy2(item, dst)
else:
    subprocess.run([sys.executable, str(fp.TESTS / 'vklayer_gpu_build.py')], check=True,
                   env=dict(os.environ, NORTHLIGHT_TEST_OUTPUT_DIR=str(out)))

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
                      'min_skinned': 'MinSkinnedTriangles', 'actor_cpu': 'ActorShadowCpuMs', 'contact_shadows': 'ContactShadows', 'actor_detail': 'ActorShadowDetail',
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
                    'tideglass_wakes': 'TIDEGLASS_WAKES', 'tideglass_ripples': 'TIDEGLASS_RIPPLES',
                    'tideglass_slime': 'TIDEGLASS_SLIME', 'tideglass_slime_reflections': 'TIDEGLASS_SLIME_REFLECTIONS',
                    'tideglass_slime_mirror': 'TIDEGLASS_SLIME_MIRROR',
                    'tideglass_underwater_scenery': 'TIDEGLASS_UNDERWATER_SCENERY', 'tideglass_wetness': 'TIDEGLASS_WETNESS',
                    'tideglass_puddles': 'TIDEGLASS_PUDDLES'}
# Per-zone Fog medium keys: they live in celestial-profiles.ini, not [Quality]; run() writes them to the settings root.
ZONE_KEYS = ('fog_strength', 'sun_fog_density', 'moon_fog_density', 'sun_fog_gain', 'moon_fog_gain',
             'sun_fog_height_scale', 'moon_fog_height_scale')
# Family token each gated kwarg needs (AO and bloom are accepted: no token); NORTHLIGHT_VKLAYER_EVIDENCE lists only these.
KWARG_FAMILIES = {'skyclouds': 'Sky', 'skycloudcoverage': 'Sky', 'celestialeffects': 'Sky', 'celestialstyle': 'Sky', 'actor_shadows': 'Shadows',
                  'static_shadows': 'Shadows', 'shadow_direction_steps': 'Shadows', 'far_shadow_interval': 'Shadows',
                  'near_shadow_interval': 'Shadows', 'soft_shadows': 'Shadows', 'shadow_softness': 'Shadows',
                  'shadow_contact': 'Shadows', 'actor_radius': 'Shadows', 'actor_budget': 'Shadows', 'min_skinned': 'Shadows',
                  'actor_cpu': 'Shadows', 'contact_shadows': 'Shadows', 'actor_detail': 'Shadows', 'shadow_provider': 'Shadows',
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
                     'ACTOR_MIRROR', 'WAKES', 'RIPPLES', 'SLIME', 'SLIME_REFLECTIONS', 'SLIME_MIRROR',
                     'UNDERWATER_SCENERY', 'PUDDLES'):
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


import atexit
sun_frames = {}   # the extra frames of the last run(sun_step=...), by file suffix
_run_seq = 0
_run_lock = threading.Lock()
_run_pool = None
validation_logs = []


def _get_run_pool():
    global _run_pool
    with _run_lock:
        if _run_pool is None:
            _run_pool = ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 4))
            atexit.register(_run_pool.shutdown, wait=False)
        return _run_pool


def run(mode, quads=False, color_only=False, recreate=False, *, directory=fixture_dir, settings_root=None, shaders_dir=None, sun_frames_out=None, stencil_out=None, attachment_only_view=False, haze_scene=None, reuse_world=None, world_secondaries=None, world_inline=False, bloom_scene=False, overlay_draw=False, ao_groove=False, frost_warmup=False, actor_scene=False, water_scene=None, water_view=None, underwater_medium=None, spell_fog=None, spell_fog_layer=False, actor_mirror=False, hdr_presentation=None, receiver_plane=False, actor_occlusion=None, catalogue_point_shadow=False, world_ready=None, name_mask=False, quality=None, write_quality=True, sun_step=None, actor_distance=None, sun_direction=None, sky_band=None, sun_hash=None, extra_frames=None, test_env=None, _isolated=False, **settings):
    """Render the Vulkan scene with NORTHLIGHT_VKLAYER_MARKER=mode and optional mask quads. Return
    (pixels as (b, g, r, a) rows, layer log)."""
    active_shaders = Path(shaders_dir) if shaders_dir is not None else shaders
    env = {k: v for k, v in os.environ.items()
           if not k.startswith(('NORTHLIGHT_VKLAYER_', 'NORTHLIGHT_TEST_')) and k not in ('VK_INSTANCE_LAYERS', 'VK_LOADER_LAYERS_ENABLE')}
    env.update(VK_ADD_LAYER_PATH=str(directory), VK_LOADER_LAYERS_ENABLE='VK_LAYER_NORTHLIGHT',
               VK_LOADER_LAYERS_DISABLE='~implicit~',   # ReShade and other implicit layers stay out
               NORTHLIGHT_VKLAYER_MARKER=str(mode), GX_VULKAN_SHADERS=str(active_shaders))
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
            'local_lighting_view', 'receiver_marks', 'receiver_fixture', 'receiver_keep_marks', 'fixed_clock', 'day_fraction', 'rain',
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
    # Tideglass is accepted and on by default; only the cases with its evidence token draw it.
    env.setdefault('NORTHLIGHT_TEST_CLOSED_FAMILIES', 'Tideglass')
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
    result = subprocess.run([str(exe), str(image)] + ([str(active_shaders)] if quads or haze_scene or actor_scene or water_scene or spell_fog or hdr_presentation else []), env=env,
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
    # Compare each sequence in its own slot before returning pixels to the caller.
    if 'NORTHLIGHT_TEST_MAGMA_SHADE_SEQUENCE' in env:
        assert Path(str(image) + '.magma-reuse').read_bytes() == data, 'magma bake reuse changed pixels'
    if catalogue_point_shadow == 'repeat':
        assert Path(str(image) + '.repeat').read_bytes() == data, 'reused point casters changed pixels'
    if sun_step:
        target_frames = sun_frames_out if sun_frames_out is not None else sun_frames
        target_frames.update({suffix: Path(str(image) + suffix).read_bytes() for suffix in ('.sunstep', '.sunfade', '.sunend')})
    if stencil_out is not None:
        stencil_path = Path(str(image) + '.stencil')
        stencil_out['data'] = stencil_path.read_bytes() if stencil_path.exists() else None
    assert len(data) == W * H * 4
    flat = list(struct.iter_unpack('4B', data))
    pixels = [flat[y * W:(y + 1) * W] for y in range(H)]
    return pixels, log_path.read_text(encoding='utf-8', errors='replace')


def manifest_shaders(name, manifest_bytes):
    """Create a private shader directory sharing the compiled SPIR-V files with a custom manifest.txt."""
    target = out / 'shader-variants' / name
    target.mkdir(parents=True, exist_ok=True)
    for spv in shaders.glob('*.spv'):
        dst = target / spv.name
        if not dst.exists():
            try:
                os.link(spv, dst)
            except OSError:
                copy2(spv, dst)
    (target / 'manifest.txt').write_bytes(manifest_bytes)
    return target


def private_layer(name, *, source_dir=fixture_dir):
    """Create a private copy of the fixture layer with its own world-cache directory."""
    base = out / name
    if os.name == 'nt' and len(str(base / 'world-cache' / 'models' / ('0' * 64 + '.fgs'))) >= 250:
        import tempfile
        short_parent = Path(os.environ['LOCALAPPDATA']) / 'Temp' if 'LOCALAPPDATA' in os.environ else None
        base = Path(tempfile.mkdtemp(prefix='nl-pl-', dir=str(short_parent) if short_parent and short_parent.is_dir() else None))
        atexit.register(shutil.rmtree, base, ignore_errors=True)
    target = base / 'northlight'
    stage_layer(source_dir, target)
    return target, target.parent / 'world-cache'


def run_parallel(calls):
    """Run independent GPU cases concurrently; each item is (fn, args, kwargs) or (mode, kwargs)."""
    def invoke(item):
        if callable(item[0]):
            fn, args, kwargs = item
            return fn(*args, _isolated=True, **kwargs)
        mode, kwargs = item
        return run(mode, _isolated=True, **kwargs)
    return list(_get_run_pool().map(invoke, calls))


BLACK = (0, 0, 0, 255)
WHITE, MAGENTA = (255, 255, 255, 255), (255, 0, 255, 255)

def check_menu_weather_restore(test_env=None):
    # Menu weather runs right after the backdrop's inline pass; the UI pass that follows draws with the state bound before it.
    menu = dict(quads=True, world_inline=True, extra_frames=1, ao_strength=0, haze=0, quality={'Weather': 1},
                test_env=dict(test_env or {}, NORTHLIGHT_TEST_MENU_BACKDROP='ui_dwarf', NORTHLIGHT_TEST_MENU_CLIMATE='snow'))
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


def write_probe_reflector():
    """The offscreen wall used by both indirect lighting and sky fill checks."""
    write_world_geometry([(-5, -24, -18), (-5, 24, -18), (-5, 24, 18), (-5, -24, 18)],
                         [(0, 1, 2, 0), (0, 2, 3, 0)], normal=(1, 0, 0))


def write_probe_lamp():
    catalogue = out / 'world-cache/lights/Kalimdor.fgl'
    catalogue.write_bytes(struct.pack('<4s3I', b'FGL1', 2, 48, 1) +
                          struct.pack('<8fQII', -4, 0, 0, 0, 25, 0, 0, 3.5, 1, 3, 0))
