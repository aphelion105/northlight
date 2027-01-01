"""Render translated surface samples through the stock layer on both texture paths."""
import os
import struct
import subprocess
from pathlib import Path
from shutil import copy2
from tempfile import TemporaryDirectory

import build_vulkan_layer as layer
import northlight_paths as fp
import vk_validation
from vklayer_gpu_harness import write_world_geometry
from vklayer_fixture_files import stage_boundary_shaders, stage_layer


def particle_scene(root, runtime, env, settings, glow, equipment):
    # Same visible particle throughout. Only its entry in the local
    # emission catalogue and the equipment/effect light switch change.
    art = struct.pack('<BB6xHHI', 255, 0, 0xfc20, 0, 0) * 16
    digest = 14695981039346656037
    for value in art:
        digest = ((digest ^ value) * 1099511628211) & ((1 << 64) - 1)
    (root / 'glow.bc3').write_bytes(art)
    stage_layer(runtime, root / 'layer')
    kinds = [glow] if glow else []
    (root / 'northlight-emission.bin').write_bytes(
        struct.pack('<4sIII', b'NLE1', 1, 24, len(kinds)) + b''.join(
            struct.pack('<Q4I', digest, 16, 16, 0x35545844, kind) for kind in kinds))
    env.update(VK_ADD_LAYER_PATH=str(root / 'layer'), NORTHLIGHT_TEST_PARTICLE_ART=str(root / 'glow.bc3'),
               NORTHLIGHT_TEST_WMO_BLEND='1', NORTHLIGHT_TEST_GROUND_PLANE='-2',
               NORTHLIGHT_TEST_GROUND_WALL='2', NORTHLIGHT_TEST_EXTRA_FRAMES='6',
               NORTHLIGHT_TEST_FOG_END='5000', NORTHLIGHT_VKLAYER_EVIDENCE='Lights')
    settings.update(LocalLights=1, EquipmentLights=int(equipment), LocalLightLimit=8, PointShadows=0)


def grass_scene(root, runtime, env, settings, blades, cast):
    stage_layer(runtime, root / 'layer')
    write_world_geometry([(46, -3, 0), (46, 3, 0), (46, 3, 4), (46, -3, 4)],
                         [(0, 1, 2, 0), (0, 2, 3, 0)], cache_root=root / 'world-cache')
    env.update(VK_ADD_LAYER_PATH=str(root / 'layer'), NORTHLIGHT_TEST_GRASS_FRAME=blades,
               NORTHLIGHT_VKLAYER_EVIDENCE='Shadows', NORTHLIGHT_TEST_GROUND_PLANE='-2',
               NORTHLIGHT_TEST_GROUND_WALL='4.8', NORTHLIGHT_TEST_SUN_DIRECTION='-.8,0,.6',
               NORTHLIGHT_TEST_STATIC_SHADOW_FAR='0')
    if blades == 'fade':
        env['NORTHLIGHT_TEST_WMO_BLEND'] = '1'
    settings.update(WorldShadows=1, ShadowStrength=125, ActorShadows=1, GrassShadows=int(cast),
                    ShadowProvider=1, ActorShadowDetail=0, Diagnostics=1)


def material_scene(out, exe, runtime, *, validation_logs):
    tool = layer.glslang(None)
    families = (
        ('Terrain', 'Terrain:0', 'Terrain0:0', ['EXTRA_COLOUR', 'TERRAIN_STAGE']),
        ('Walls', 'MapObjDiffuse_T1:0', 'MapObjDiffuse:0', []),
        ('Grass', 'DetailDoodad:0', 'DetailDoodad:3', ['EXTRA_COLOUR']),
        ('Models', 'Diffuse_T1:1', 'Combiners_Mod:0', []),
    )

    def render(folder, name, mode, *, evidence='Materials', camera='static-sun', reusable=False,
               glow=None, equipment=True, blades=None, cast=False, marker=None):
        root = folder / name
        root.mkdir(exist_ok=True)
        short_tmp = None
        if os.name == 'nt' and blades and len(str(root / 'world-cache' / 'models' / ('0' * 64 + '.fgs'))) >= 250:
            short_parent = Path(os.environ['LOCALAPPDATA']) / 'Temp' if 'LOCALAPPDATA' in os.environ else None
            short_tmp = TemporaryDirectory(prefix='nl-g-', dir=str(short_parent) if short_parent and short_parent.is_dir() else None)
            root = Path(short_tmp.name)
        try:
            return _render_in(root, folder, name, mode, evidence=evidence, camera=camera, reusable=reusable,
                              glow=glow, equipment=equipment, blades=blades, cast=cast, marker=marker)
        finally:
            if short_tmp is not None:
                short_tmp.cleanup()

    def _render_in(root, folder, name, mode, *, evidence='Materials', camera='static-sun', reusable=False,
                   glow=None, equipment=True, blades=None, cast=False, marker=None):
        image = root / 'surface.bgra'
        log = root / 'surface.log'
        env = {k: v for k, v in os.environ.items()
               if not k.startswith(('NORTHLIGHT_VKLAYER_', 'NORTHLIGHT_TEST_', 'VK_LOADER_LAYERS_', 'VK_INSTANCE_LAYERS'))}
        env.update(VK_ADD_LAYER_PATH=str(runtime), VK_LOADER_LAYERS_ENABLE='VK_LAYER_NORTHLIGHT',
                   VK_LOADER_LAYERS_DISABLE='~implicit~', GX_VULKAN_SHADERS=str(folder),
                   NORTHLIGHT_TEST_LOG_PATH=str(log), NORTHLIGHT_TEST_SETTINGS_ROOT=str(root),
                   NORTHLIGHT_VKLAYER_MARKER='3', NORTHLIGHT_VKLAYER_EVIDENCE=evidence,
                   NORTHLIGHT_TEST_WMO_CAVITY='surface.frag.spv', NORTHLIGHT_TEST_WMO_GEOMETRY='1',
                   NORTHLIGHT_TEST_MATERIAL_FRAME='1', NORTHLIGHT_TEST_BACKDROP_ROWS='lit',
                   NORTHLIGHT_VKLAYER_DEPTH_MAX='1',  # both fixture viewports span [0,1]
                   NORTHLIGHT_TEST_BACKDROP_FULL='1', NORTHLIGHT_TEST_HAZE_SCENE=camera,
                   NORTHLIGHT_TEST_BLOOM='0', NORTHLIGHT_TEST_TERRAIN_WEATHER_MODE='none',
                   NORTHLIGHT_TEST_REGIONAL_APPEARANCE='0', NORTHLIGHT_TEST_WORLD_READY='1')
        if reusable:
            env['NORTHLIGHT_TEST_TERRAIN_REUSABLE'] = '1'
        settings = {'AOStrength': 0, 'WorldFog': 0, 'FogClouds': 0, 'HorizonHaze': 0, 'NightBrightness': 0,
                    'GI': 0, 'LocalLights': 0, 'WorldShadows': 0, 'CelestialEffects': 0, 'Weather': 0, 'SpellFog': 0,
                    'TreeCrown': 0, 'TreeCanopy': 0, 'AutoBump': int(bool(mode)), 'AutoBumpStrength': 145,
                    'AutoParallaxDepth': 165, 'AutoCavity': 1, 'AutoCavityStrength': 75}
        settings.update({'AutoBump' + family: mode if family == folder.name else 0 for family, *_ in families})
        if glow is not None:
            particle_scene(root, runtime, env, settings, glow, equipment)
        if blades:
            grass_scene(root, runtime, env, settings, blades, cast)
        if marker:
            mip, indices, indirect, protect, admitted = marker
            env.update(NORTHLIGHT_TEST_WMO_BLEND='1', NORTHLIGHT_TEST_REUSE_WORLD='submitted',
                       NORTHLIGHT_TEST_QUEST_ART=str(mip), NORTHLIGHT_TEST_QUEST_INDICES=str(indices))
            if indirect:
                env['NORTHLIGHT_TEST_QUEST_INDIRECT'] = '1'
            settings.update(NameMask=int(protect))
        vk_validation.from_knob(env, logs=validation_logs)
        (root / 'northlight-quality.ini').write_text('[Quality]\n' + ''.join(
            f'{key}={value}\n' for key, value in settings.items()), encoding='ascii')
        result = subprocess.run([str(exe), str(image), str(folder)], env=env, capture_output=True, text=True, timeout=60)
        assert not result.returncode, (folder.name, name, result.stdout, result.stderr)
        text = log.read_text(encoding='utf-8', errors='replace')
        active = mode and evidence == 'Materials' and camera != 'no-camera' and not reusable
        assert ('MATERIALS active' in text) == bool(active), (folder.name, name, text[-2800:])
        if glow is not None:
            lights = glow == 1 and equipment
            assert ('PARTICLELIGHTS active samples=' in text) == lights, (name, text[-2100:])
            if lights:
                assert 'LOCALLIGHTS active' in text, text[-2100:]
        if blades:
            assert ('STATICSUN actors active' in text) == (cast and blades != 'foreign'), (name, text[-2200:])
        if marker:
            expected = f'QUESTMARKER active tone=3 indirect={int(indirect)}'
            assert ('QUESTMARKER active' in text) == admitted, (name, text[-2100:])
            assert not admitted or expected in text, (name, text[-2100:])
        data = image.read_bytes()
        assert len(data) == 320 * 180 * 4
        return data

    def programs(family, vertex, pixel, options):
        folder = out / 'material-scene' / family
        folder.mkdir(parents=True, exist_ok=True)
        for stage, source, output in [('vert', 'vklayer_material_world.vert', 'wmo.vert.spv'),
                                       ('frag', 'vklayer_material_sampling.glsl', 'surface.frag.spv')]:
            subprocess.run([str(tool), '-V', '--target-env', 'vulkan1.2', '-S', stage, '-DWORLD_STAGE=1',
                            *[f'-D{define}=1' for define in options], '-o', str(folder / output), str(fp.TESTS / source)],
                           check=True, stdout=subprocess.DEVNULL)
        (folder / 'manifest.txt').write_text(
            f'record 70000000000000000000000000000000 vertex vs_3_0 wmo.vert.spv\nname {vertex}\n'
            f'record 80000000000000000000000000000000 pixel ps_3_0 surface.frag.spv\nname {pixel}\n', encoding='ascii')
        stage_boundary_shaders(exe, folder)
        return folder

    return programs, render, families


def check_quest_markers(client, programs, render):
    """Use a local client for the exact mip and pooled index proof. Never ship either."""
    from build_d3d11_quest_markers import Assets, blp_mips, rows

    assets = Assets(client=client, archives='all')
    try:
        skin = assets.read(r'interface\buttons\talktomegrey00.skin')
        art = assets.read(r'interface\buttons\questbang_journey_bwglow.blp')
    finally:
        assets.close()
    first, count = next(section[4:6] for section in rows(skin, 28, '<10H7f') if section[5] == 384)
    batch = rows(skin, 12, '<H')[first:first+count]
    indices = [value - batch[0][0] for value, in batch]
    assert indices[:3] == [0, 1, 2] and min(indices) == 0 and max(indices) < 128
    folder = programs('Markers', 'Diffuse_T1:1', 'Combiners_Mod:0', ['QUEST_STAGE'])
    with TemporaryDirectory(prefix='nl-marker-') as tmp:
        mip, pool = Path(tmp) / 'glow.bc3', Path(tmp) / 'pool.bin'
        mip.write_bytes(next(art[o:o+n] for _, w, h, o, n in blp_mips(art) if w == h == 32))
        pool.write_bytes(struct.pack('<384H', *indices))
        original = render(folder, 'off', 0, marker=(mip, pool, False, False, False))
        direct = render(folder, 'direct', 0, marker=(mip, pool, False, True, True))
        assert direct == render(folder, 'indirect', 0, marker=(mip, pool, True, True, True))
        assert original == render(folder, 'gated', 0, evidence='Settings', marker=(mip, pool, False, True, False))
        # Change only a degenerate triangle. A matching mip alone must be insufficient.
        indices[3] = indices[4]
        pool.write_bytes(struct.pack('<384H', *indices))
        assert original == render(folder, 'other', 0, marker=(mip, pool, False, True, False))
    assert direct[3::4] == original[3::4]
    assert all(direct[y:y+640] == original[y:y+640] for y in range(0, len(direct), 1280))
    brighter = sum(direct[i+2] > original[i+2]+4 for i in range(0, len(direct), 4))
    assert brighter > 20, brighter
    print(f'Quest glow protected {brighter} pixels with direct and indirect draws')


def check_stock_materials(out, exe, runtime, *, validation_logs):
    programs, render, families = material_scene(out, exe, runtime, validation_logs=validation_logs)
    if client := os.environ.get('NORTHLIGHT_TEST_QUEST_CLIENT'):
        check_quest_markers(Path(client), programs, render)

    folder = programs('Blades', 'DetailDoodad:0', 'DetailDoodad:3', ['EXTRA_COLOUR', 'GRASS_CAST'])
    for shader in ('model.vert.spv', 'quad.frag.spv'):
        copy2(out / 'vklayer-shaders' / shader, folder / shader)
    with (folder / 'manifest.txt').open('a', encoding='ascii') as manifest:
        manifest.write('record 00112233445566778899aabbccddeeff vertex vs_3_0 model.vert.spv\nname Diffuse_T1:0\n')
    for blades in ('cutout', 'fade'):
        base = render(folder, blades + '-off', 0, blades=blades)
        shade = render(folder, blades + '-on', 0, blades=blades, cast=True)
        if blades == 'cutout':
            assert base == render(folder, 'foreign', 0, blades='foreign', cast=True)
            assert shade == render(folder, 'inline', 0, blades='inline', cast=True)
        darker = sum(shade[i] + 3 < base[i] for i in range(0, len(base), 4))
        assert 20 < darker < 320 * 180 // 3, (blades, darker)
        print(f'Grass {blades} shaded {darker} pixels')

    folder = programs('Particles', 'CDiffuse_T1:0', 'Combiners_Mod:0', ['PARTICLE_STAGE'])
    baseline = render(folder, 'untagged', 0, glow=0)
    lit = render(folder, 'tagged', 0, glow=1)
    assert baseline == render(folder, 'lightning', 0, glow=7)
    assert baseline == render(folder, 'disabled', 0, glow=1, equipment=False)
    # The triangle lies wholly in the right scissor. Require the wall to
    # brighten on the left where there is no contribution from particle RGB.
    brighter = sum(lit[i+2] > baseline[i+2] + 3
                   for y in range(180) for i in range(y*1280, y*1280+640, 4))
    assert brighter > 20, brighter
    print(f'Catalogued particle lit {brighter} wall pixels outside its scissor')

    for family, vertex, pixel, options in families:
        folder = programs(family, vertex, pixel, options)
        flat = render(folder, 'flat', 0)
        relief = render(folder, 'relief', 2)
        assert flat[3::4] == relief[3::4] and len(set(flat[3::4])) > 1, family
        # The left scissor uses the set-0 fallback. The right uses draw 1 in the set-2 array.
        changed = [sum(flat[i:i+3] != relief[i:i+3] for y in range(180)
                       for i in range((320*y+x)*4, (320*y+x+160)*4, 4)) for x in (0, 160)]
        assert min(changed) > 100, (family, changed)
        raised = render(folder, 'raised', 3)
        assert raised != relief, f'{family} did not displace a textured triangle'
        if family == 'Models':
            assert flat == render(folder, 'unverified', 2, camera='no-camera')
            assert flat == render(folder, 'disabled', 2, evidence='Settings')
            assert flat == render(folder, 'reused', 2, reusable=True)
        print(f'{family} relief changed {changed[0]} inline and {changed[1]} indexed pixels, alpha intact')
