#!/usr/bin/env python3
"""Build the Northlight Vulkan layer (src/vklayer) into <out>/vklayer.

Compiles src/vklayer/*.vert and *.frag to SPIR-V headers, then writes northlight.vulkan.dll and its
loader manifest northlight.vulkan.manifest.json. Load it into the stock client with
scripts/launch_vulkan_layer.ps1 (development), or package it for players with scripts/package_vulkan_layer.py.
Vulkan headers: --vulkan-headers, VULKAN_SDK, or tools/Vulkan-Headers-*/ (KhronosGroup/Vulkan-Headers).
glslang: --glslang, VULKAN_SDK, tools/glslang-*/bin or a native compiler on the POSIX PATH.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths  # noqa: E402
sys.path.insert(0, str(Path(__file__).resolve().parent / 'shaders'))
import shader_sources  # noqa: E402

LAYER = 'VK_LAYER_NORTHLIGHT'
SOURCE = northlight_paths.SRC / 'vklayer' / 'vk_layer_northlight.cpp'
OVERLAY_SOURCES = (('overlay', 'settings_overlay.cpp'), ('overlay', 'settings_panel.cpp'),
                   *(('imgui', name + '.cpp') for name in ('imgui', 'imgui_draw', 'imgui_tables', 'imgui_widgets', 'imgui_impl_dx9')))


def headers(explicit):
    candidates = [Path(explicit)] if explicit else []
    if os.environ.get('VULKAN_SDK'):
        sdk = Path(os.environ['VULKAN_SDK'])
        candidates.extend((sdk / 'Include', sdk / 'include') if sys.platform == 'win32' else (sdk / 'include', sdk / 'Include'))
    candidates += [p / 'include' for p in sorted(northlight_paths.tools().glob('Vulkan-Headers-*'), reverse=True)]
    for c in candidates:
        if (c / 'vulkan' / 'vk_layer.h').is_file():
            return c
    raise SystemExit('build_vulkan_layer.py: Vulkan headers not found (pass --vulkan-headers, set VULKAN_SDK, '
                     'or place KhronosGroup/Vulkan-Headers in tools/Vulkan-Headers-<tag>).')


def glslang(explicit):
    candidates = [Path(explicit)] if explicit else []
    # A shared WSL checkout can contain both toolchains. A Windows compiler
    # cannot consume the POSIX fixture paths passed by the Linux runner.
    windows = sys.platform == 'win32'
    names = ('glslang.exe', 'glslangValidator.exe') if windows else ('glslang', 'glslangValidator')
    folders = []
    if os.environ.get('VULKAN_SDK'):
        folders.append(Path(os.environ['VULKAN_SDK']) / ('Bin' if windows else 'bin'))
    folders.extend(sorted(northlight_paths.tools().glob('glslang-*/bin'), reverse=True))
    candidates.extend(folder / name for folder in folders for name in names)
    for c in candidates:
        if c.is_file() and (windows or os.access(c, os.X_OK)):
            return c
    if not windows:
        for name in names:
            native = shutil.which(name)
            if native:
                return Path(native)
    raise SystemExit('build_vulkan_layer.py: glslang not found (pass --glslang, set VULKAN_SDK, '
                     'or extract a KhronosGroup/glslang release to tools/glslang-<version>).')


_shader_pool = None
_shader_futures = None


def _run_glslang(command, label, *, input=None):
    kwargs = {'capture_output': True, 'encoding': 'utf-8'} if input is not None else {'capture_output': True, 'text': True}
    if input is not None:
        kwargs['input'] = input
    result = subprocess.run(command, **kwargs)
    if result.returncode:
        raise SystemExit(f'glslang failed on {label}: {result.stdout}{result.stderr}')


def _submit_shader(fn, *args, **kwargs):
    if _shader_pool is not None:
        _shader_futures.append(_shader_pool.submit(fn, *args, **kwargs))
    else:
        fn(*args, **kwargs)


def compile_shaders(tool, generated):
    """src/vklayer/*.vert|*.frag -> <generated>/<name>_<stage>.h, a uint32_t array named like the file."""
    global _shader_pool, _shader_futures
    generated.mkdir(parents=True, exist_ok=True)
    layer = northlight_paths.SRC / 'vklayer'
    haze = Path(__file__).resolve().parent / 'integrations/wowdecomp/shaders/HorizonHaze.frag'
    lens = haze.with_name('WeatherLens.vert')
    bloom = haze.with_name('BloomComposite.frag')
    atmosphere = [haze.with_name(name) for name in ('AtmosphereVolume.frag', 'AtmosphereComposite.frag')]
    regional_fog = [haze.with_name(name) for name in ('RegionalFog.frag', 'RegionalFogComposite.frag')]
    local_fog = [haze.with_name(name) for name in ('LocalFog.frag', 'LocalFogComposite.frag')]
    static_sun = haze.with_name('StaticSunComposite.frag')
    prepare_stock_wmo_cavity(haze.with_name('MaterialRelief.glsl'), generated)
    sources = [layer / 'stock_wall.tesc', layer / 'stock_wall.tese', *sorted(layer.glob('*.vert')), *sorted(layer.glob('*.frag')), haze, lens, bloom, static_sun,
               *atmosphere, *regional_fog, *local_fog, haze.with_name('RegionalAppearance.frag'),
               northlight_paths.SHADERS / 'menu_palette.frag']
    variants = [
        (atmosphere[1], 'DepthBlur', ['-DATMOSPHERE_DEPTH_BLUR=1']),
        (layer / 'stock_hdr_stars.frag', 'Dual', ['-DSTAR_MASK=1']),
        (haze.with_name('PointLighting.frag'), 'Catalogue', ['-DNORTHLIGHT_VKLAYER_CATALOGUE_LIGHTS=1']),
        (haze.with_name('PointLighting.frag'), 'CatalogueShadow', ['-DNORTHLIGHT_VKLAYER_CATALOGUE_LIGHTS=1',
            '-DNORTHLIGHT_VKLAYER_CATALOGUE_SHADOWS=1']),
        (static_sun, 'External', ['-DEXTERNAL_DIRECTIONAL_VISIBILITY=1']),
        (layer / 'static_sun_map.vert', 'PointAtlas',['-DNORTHLIGHT_VKLAYER_POINT_ATLAS=1', '-I' + str(haze.parent)]),
        (layer / 'stock_wmo_diffuse.frag', 'Cavity', ['-DNORTHLIGHT_STOCK_WMO_CAVITY=1']),
        (layer / 'stock_wmo_diffuse.frag', 'Shadowed', ['-DNORTHLIGHT_STOCK_WMO_SHADOWED=1']),
        (layer / 'stock_wmo_diffuse.frag', 'ShadowedCavity', ['-DNORTHLIGHT_STOCK_WMO_SHADOWED=1',
                                                           '-DNORTHLIGHT_STOCK_WMO_CAVITY=1']),
        (layer / 'stock_terrain_weather.frag', 'Rain', ['-DNORTHLIGHT_STOCK_TERRAIN_WEATHER=1']),
        (layer / 'stock_terrain_weather.frag', 'Snow', ['-DNORTHLIGHT_STOCK_TERRAIN_WEATHER=2']),
        (layer / 'stock_terrain_weather.frag', 'Auto', ['-DNORTHLIGHT_STOCK_TERRAIN_WEATHER=3']),
        (layer / 'stock_terrain_weather.frag', 'RainNoShadow', ['-DNORTHLIGHT_STOCK_TERRAIN_WEATHER=1', '-DNORTHLIGHT_NO_TERRAIN_SHADOW=1']),
        (layer / 'stock_terrain_weather.frag', 'SnowNoShadow', ['-DNORTHLIGHT_STOCK_TERRAIN_WEATHER=2', '-DNORTHLIGHT_NO_TERRAIN_SHADOW=1']),
        (layer / 'stock_terrain_weather.frag', 'AutoNoShadow', ['-DNORTHLIGHT_STOCK_TERRAIN_WEATHER=3', '-DNORTHLIGHT_NO_TERRAIN_SHADOW=1']),
        (atmosphere[0], 'Clouds', ['-DNORTHLIGHT_VKLAYER_TERRAIN=1', '-DNORTHLIGHT_VKLAYER_NOISE=1',
                                   '-DNORTHLIGHT_VKLAYER_FOG_CLOUDS=1']),
        (atmosphere[0], 'ReflectedClouds', ['-DNORTHLIGHT_VKLAYER_TERRAIN=1', '-DNORTHLIGHT_VKLAYER_NOISE=1',
                                            '-DNORTHLIGHT_VKLAYER_FOG_CLOUDS=1', '-DNORTHLIGHT_VKLAYER_FOG_REFLECTION=1']),
        (atmosphere[0], 'Terrain', ['-DNORTHLIGHT_VKLAYER_TERRAIN=1']),
        (atmosphere[0], 'Noise', ['-DNORTHLIGHT_VKLAYER_NOISE=1']),
        (atmosphere[0], 'TerrainNoise', ['-DNORTHLIGHT_VKLAYER_TERRAIN=1', '-DNORTHLIGHT_VKLAYER_NOISE=1']),
    ]
    early_curve = ['-DNORTHLIGHT_VKLAYER_EARLY_SPELL_FOG=1', f'-DNORTHLIGHT_SPELL_FOG_ROWS={spell_fog_rows()}']
    variants.extend(
        (atmosphere[0], prefix + suffix, ['-DSPELL_FOG_CURVE=1', *extra, *defines])
        for prefix, extra in (('SpellCurve', []), ('EarlySpellCurve', early_curve))
        for suffix, defines in (
            ('', []),
            ('Terrain', ['-DNORTHLIGHT_VKLAYER_TERRAIN=1']),
            ('Noise', ['-DNORTHLIGHT_VKLAYER_NOISE=1']),
            ('TerrainNoise', ['-DNORTHLIGHT_VKLAYER_TERRAIN=1', '-DNORTHLIGHT_VKLAYER_NOISE=1']),
        )
    )
    # The regional curve keeps its shafts except in the early variant, which has no descriptor for world depth or the
    # later light/shadow maps.
    variants.extend(
        (regional_fog[0], prefix, ['-DSPELL_FOG_CURVE=1', *extra])
        for prefix, extra in (('SpellCurve', []), ('EarlySpellCurve', early_curve))
    )
    with ThreadPoolExecutor(max_workers=min(32, (os.cpu_count() or 4) * 2)) as pool:
        _shader_pool, _shader_futures = pool, []
        try:
            for source, suffix, variant in [*((source, '', []) for source in sources), *variants]:
                name = source.stem + suffix + '_' + source.suffix[1:]
                defines = ['-DNORTHLIGHT_VKLAYER_MASKS=1'] if source in (haze, static_sun) else []
                if source == lens:
                    defines.append('-DNORTHLIGHT_LAYER_RAIN=1')
                if source in atmosphere or source in regional_fog:
                    defines.append('-DNORTHLIGHT_VKLAYER_ATMOSPHERE=1')
                    # RegionalField.glsl multiplies the ground term by the profile's fog_strength (row 111.z).
                    defines.append('-DNORTHLIGHT_VKLAYER_FOG_STRENGTH=1')
                # Shadowed shafts: the moon's static cascades on samplers 9/10 in every volume variant that has
                # the shadow samplers (the early spell curve has none), and the sun's cascades in the regional
                # volume and the fog clouds.
                if source == atmosphere[0] and not suffix.startswith('EarlySpellCurve'):
                    defines.append('-DNORTHLIGHT_VKLAYER_ALTERNATE=1')
                regional_shafts = source == regional_fog[0] and not suffix.startswith('EarlySpellCurve')
                if (source == atmosphere[0] and suffix == 'Clouds') or regional_shafts:
                    defines.append('-DNORTHLIGHT_VKLAYER_SHAFTS=1')
                if regional_shafts:
                    defines.append('-DNORTHLIGHT_VKLAYER_ALTERNATE=1')
                if source in local_fog:
                    defines.append('-DNORTHLIGHT_VKLAYER_LOCAL_FOG=1')
                defines.extend(variant)
                defines.append('-I' + str(northlight_paths.SHADERS))
                if source.name == 'stock_terrain_weather.frag':
                    defines.append('-I' + str(haze.parent))
                if source.name == 'stock_wmo_diffuse.frag':
                    defines.append('-I' + str(generated))
                target = 'vulkan1.0' if source.name == 'stock_quest_colour.frag' else 'vulkan1.2'
                _submit_shader(
                    _run_glslang,
                    [str(tool), '-V', '--target-env', target, *defines, '--vn', name + '_spv',
                     '-o', str(generated / (name + '.h')), str(source)],
                    source.name,
                )
            compile_ao_variants(tool, generated)
            compile_directional_shadow(tool, generated)
            compile_world_lighting(tool, generated)
            compile_menu_weather(tool, generated)
            compile_atmosphere_froxels(tool, generated)
            compile_spell_fog(tool, generated)
            compile_material_donors(tool, generated)
            compile_material_geometry(tool, generated)
            compile_celestial_veil(tool, generated)
            compile_celestial_sky(tool, generated)
            compile_aurora(tool, generated)
            compile_probe_first_hit(tool, generated)
            compile_gpu_probe_solve(tool, generated)
            compile_sky_clouds(tool, generated)
            compile_tideglass(tool, generated)
            for fut in _shader_futures:
                fut.result()
        finally:
            _shader_pool = None
            _shader_futures = None


def prepare_stock_wmo_cavity(source, generated):
    """Keep the shared cavity math and compile its settings as constants."""
    header, separator, body = source.read_text(encoding='utf-8').partition('} nl;')
    declaration = 'layout(push_constant) uniform MaterialRelief {'
    if not separator or header.count(declaration) != 1:
        raise SystemExit('MaterialRelief.glsl: native material settings changed')
    params = """
// Texture-space cavity only. The stock pipeline owns its push range.
const MaterialRelief nl = MaterialRelief(
    vec4(0.0), vec4(0.0), vec4(0.0, 64.0, 0.0, 0.0),
    vec4(0.85, 0.0, 64.0, 4.0), vec4(0.0, 0.0, 1.0, 0.0),
    vec4(1.0, 0.0, 0.0, 1.0), vec4(0.0, 1.0, 0.0, 0.0), vec4(0.0));
"""
    adapted = header.replace(declaration, 'struct MaterialRelief {') + '};\n' + params + body
    (generated / 'StockMaterialRelief.glsl').write_text(adapted, encoding='utf-8')


def compile_material_geometry(tool, generated):
    from shaders.stock_material_stages import generate
    native = Path(__file__).resolve().parent / 'integrations/wowdecomp/shaders'
    generate(native, generated, northlight_paths.SRC / 'vklayer', northlight_paths.SHADERS, tool,
             lambda command, label: _submit_shader(_run_glslang, command, label))


def compile_material_donors(tool, generated):
    """Compile the native relief and leaf functions with the layer's frame binding."""
    native = Path(__file__).resolve().parent / 'integrations/wowdecomp/shaders'
    source = northlight_paths.SRC / 'vklayer/stock_material_donor.glsl'
    block = (native / 'MaterialRelief.glsl').read_text(encoding='utf-8')
    declaration = 'layout(push_constant) uniform MaterialRelief {'
    if block.count(declaration) != 1 or block.count('} nl;') != 1:
        raise SystemExit('MaterialRelief.glsl: native material block changed')
    (generated / 'LayerMaterialRelief.glsl').write_text(
        block.replace(declaration, 'struct MaterialRelief {').replace('} nl;', '};\nMaterialRelief nl;'), encoding='utf-8')
    leaf = (native / 'MaterialCanopy.glsl').read_text(encoding='utf-8')
    (generated / 'LayerMaterialCanopy.glsl').write_text(
        leaf.replace('regs.p[18]', 'frame.leafLight').replace('regs.p[19]', 'frame.leafColor'), encoding='utf-8')
    for name, defines in [('SurfaceDonor', []), ('ModelDonor', ['-DNORTHLIGHT_MODEL_RELIEF=1'])]:
        _submit_shader(_run_glslang, [str(tool), '-V', '-S', 'frag', '--target-env', 'vulkan1.0', '--spirv-val',
                                     '-I' + str(generated), '-I' + str(northlight_paths.SHADERS), *defines,
                                     '--vn', name + '_spv', '-o', str(generated / (name + '.h')), str(source)], name)


def compile_hlsl_fragment(tool, generated, shader, source, entry, output_type, swizzle='', defines=()):
    wrapper = (source + f'\n{output_type} main([[vk::location(0)]] float2 uv : TEXCOORD0) : SV_Target0 {{ '
               f'return {entry}(uv){swizzle}; }}\n')
    _submit_shader(
        _run_glslang,
        [str(tool), '--stdin', '-D', '-V', '-S', 'frag', '-e', 'main', '--hlsl-dx9-compatible',
         '--target-env', 'vulkan1.2', '-Os', '--spirv-val', *(d if d.startswith('-D') else f'-D{d}' for d in defines), '--vn', shader + '_spv',
         '-o', str(generated / (shader + '.h'))],
        entry,
        input=wrapper,
    )


def compile_atmosphere_froxels(tool, generated):
    """The imported-fog froxel atlas, compiled from the Native sources exactly as build_vulkan_effects.py derives them:
    AtmosphereVolume.frag as a compute shader that builds the prefix atlas (Compute) or only injects coefficients
    (InjectCompute), in the layer's plain, Terrain, Noise and TerrainNoise variants; the history reprojection and prefix
    passes (AtmosphereFroxelHistory.comp); and the resolve into the half-resolution volume."""
    shaders = Path(__file__).resolve().parent / 'integrations/wowdecomp/shaders'
    common = ['-DNORTHLIGHT_VKLAYER_ATMOSPHERE=1', '-DNORTHLIGHT_VKLAYER_FOG_STRENGTH=1', '-I' + str(northlight_paths.SHADERS)]

    def submit(name, source, stage, defines):
        _submit_shader(
            _run_glslang,
            [str(tool), '-V', '--target-env', 'vulkan1.2', '-S', stage, *common, *defines, '--vn', name + '_spv',
             '-o', str(generated / (name + '.h')), str(source)],
            source.name,
        )

    for prefix, stage_defines in (('AtmosphereFroxelCompute', ['-DATMOSPHERE_FROXEL=1']),
                                  ('AtmosphereFroxelInjectCompute', ['-DATMOSPHERE_FROXEL=1', '-DATMOSPHERE_COEFFICIENTS=1'])):
        for suffix, variant in (('', []), ('Terrain', ['-DNORTHLIGHT_VKLAYER_TERRAIN=1']),
                                ('Noise', ['-DNORTHLIGHT_VKLAYER_NOISE=1']),
                                ('TerrainNoise', ['-DNORTHLIGHT_VKLAYER_TERRAIN=1', '-DNORTHLIGHT_VKLAYER_NOISE=1'])):
            submit(prefix + suffix + '_comp', shaders / 'AtmosphereVolume.frag', 'comp',
                   ['-DNORTHLIGHT_VKLAYER_ALTERNATE=1', *stage_defines, *variant])
    history = shaders / 'AtmosphereFroxelHistory.comp'
    submit('AtmosphereFroxelReprojectCompute_comp', history, 'comp', [])
    submit('AtmosphereFroxelPrefixCompute_comp', history, 'comp', ['-DATMOSPHERE_PREFIX=1'])
    # The Native resolve has no include extension line: Native Vulkan inlines FogReceiverDepth.glsl by text, the layer
    # lets glslang find it next to the Native sources.
    resolve = (shaders / 'AtmosphereFroxelResolve.frag').read_text(encoding='utf-8')
    if resolve.count('#version 450') != 1 or resolve.count('#include "FogReceiverDepth.glsl"') != 1:
        raise SystemExit('AtmosphereFroxelResolve.frag: native shader header changed')
    derived = generated / 'AtmosphereFroxelResolveSource.frag'
    derived.write_text(resolve.replace('#version 450', '#version 450\n#extension GL_GOOGLE_include_directive : require'),
                       encoding='utf-8')
    submit('AtmosphereFroxelResolve_frag', derived, 'frag', ['-I' + str(shaders)])


def spell_fog_rows():
    """Screen-row curves in a published spell-fog slot: SpellFogConsumerState::Rows."""
    state = (Path(__file__).resolve().parent.parent / 'src/vklayer/spell_fog_consumer_state.h').read_text(encoding='utf-8')
    match = re.search(r'\bRows=(\d+)', state)
    if not match:
        raise SystemExit('spell_fog_consumer_state.h: Rows constant not found')
    return int(match.group(1))


def compile_spell_fog(tool, generated, *, fixture=False):
    """Build the donor module the layer folds spell fog from (the Native SpellFog shader), or the GPU fixture."""
    patch = Path(__file__).resolve().parent / 'integrations/wowdecomp/northlight-x64.patch'
    path = 'Engine/Source/Gx/CGxDeviceVulkan/Shaders/SpellFog.glsl'
    body = patch.read_text(encoding='utf-8').split(f'+++ b/{path}\n', 1)[1]
    hunk = body.split('\ndiff --git ', 1)[0].splitlines()
    if not hunk[0].startswith('@@') or any(not line.startswith('+') for line in hunk[1:]):
        raise SystemExit('SpellFog.glsl: expected a complete native shader addition')
    shared = '\n'.join(line[1:] for line in hunk[1:])
    binding = 'layout(set = 0, binding = 15) uniform sampler2D nlSpellFog;'
    medium = 'vec4 medium = textureLod(nlSpellFog, vec2(log2(1.0 + z) / 12.0, 0.5), 0.0);'
    if shared.count(binding) != 1 or shared.count(medium) != 1:
        raise SystemExit('SpellFog.glsl: native medium binding changed')
    # The published slot is Rows curves of the medium along the centre column, one per screen row, then a row whose first texel
    # holds the viewport height (SpellFogConsumerState). A zeroed slot has height 0 and reads as no fog.
    rows = spell_fog_rows()
    packed = f'''layout(std430, set = 4, binding = 0) readonly buffer SpellMedium {{
    uvec2 texels[64 * {rows + 1}];
}} nlSpellMedium;
vec4 nlSpellTexel(int index) {{
    uvec2 texel = nlSpellMedium.texels[index];
    return vec4(unpackHalf2x16(texel.x), unpackHalf2x16(texel.y));
}}
vec4 nlSpellRow(vec2 rowAndU) {{
    float pixel = clamp(rowAndU.y * 64.0 - 0.5, 0.0, 63.0);
    int base = int(rowAndU.x) * 64;
    int lo = int(floor(pixel));
    return mix(nlSpellTexel(base + lo), nlSpellTexel(base + min(lo + 1, 63)), fract(pixel));
}}
vec4 nlSpellCurve(float u) {{
    float height = nlSpellTexel({rows * 64}).x;
    if (!(height > 0.0)) return vec4(0.0);
    float row = clamp(gl_FragCoord.y / height * {rows}.0 - 0.5, 0.0, {rows - 1}.0);
    float lo = floor(row);
    return mix(nlSpellRow(vec2(lo, u)), nlSpellRow(vec2(min(lo + 1.0, {rows - 1}.0), u)), row - lo);
}}'''
    gain = 'vec4 medium = nlSpellCurve(log2(1.0 + z) / 12.0);'
    packed_kernel = shared.replace(binding, packed).replace(medium, gain)
    if not fixture:
        compile_spell_fog_donor(tool, generated, packed_kernel)
        return
    # A synthetic homogeneous volume with exactly 75% opacity at clip W=1.
    kernel = shared.replace(binding, '').replace(medium, 'vec4 medium = vec4(0.0, 0.0, 0.0, 1.0 - exp(-1.38629436 * z));')
    template = northlight_paths.TESTS / 'vklayer_spell_fog_fixture.glsl'
    source = template.read_text(encoding='utf-8')
    marker = '// NORTHLIGHT_NATIVE_SPELL_FOG'
    if source.count(marker) != 1:
        raise SystemExit(f'{template.name}: native shader marker changed')
    path = generated / 'SpellFogFixture.frag'
    path.write_text(source.replace(marker, kernel), encoding='utf-8')
    _submit_shader(
        _run_glslang,
        [str(tool), '-V', '--target-env', 'vulkan1.2', '--spirv-val', '-o', str(generated / 'SpellFogFixture.spv'), str(path)],
        'SpellFogFixture',
    )


def compile_spell_fog_donor(tool, generated, packed_kernel):
    """The donor module nlvk::foldSpellFog imports nlFogSpell from (src/vklayer/spell_fog_spirv.h).

    Keep a SPIR-V 1.0 donor for stock shaders. SPIR-V 1.4+ forbids BufferBlock, so those modules
    import the same function compiled with StorageBuffer and Block. Do not inline nlFogSpell with -Os."""
    template = northlight_paths.SRC / 'vklayer/spell_fog_donor.glsl'
    marker = '// NORTHLIGHT_NATIVE_SPELL_FOG'
    source = template.read_text(encoding='utf-8')
    if source.count(marker) != 1:
        raise SystemExit(f'{template.name}: native shader marker changed')
    path = generated / 'SpellFogDonor.frag'
    path.write_text(source.replace(marker, packed_kernel), encoding='utf-8')

    def build(name, target):
        output = generated / f'{name}_frag.h'
        _run_glslang([str(tool), '-V', '--target-env', target, '--spirv-val', '--vn', f'{name}_frag_spv',
                      '-o', str(output), str(path)], name)
        words = [int(w, 16) for w in re.findall(r'0x[0-9a-fA-F]{8}', output.read_text(encoding='ascii'))]
        if b'nlFogSpell(vf3;f1;\0' not in struct.pack(f'<{len(words)}I', *words):
            raise SystemExit(f'{name}: nlFogSpell was inlined or its OpName is missing')

    _submit_shader(build, 'SpellFogDonor', 'vulkan1.0')
    _submit_shader(build, 'SpellFogDonor13', 'vulkan1.1')


def compile_celestial_veil(tool, generated):
    """Bind the Native Vulkan celestial shader source to the layer's effect host."""
    path = northlight_paths.SHADERS / 'celestial_disc_effects.hlsl'
    source, separator, _ = path.read_text(encoding='utf-8').partition('\nrow_major float4x4 TerrainMaskMatrix')
    if not separator:
        raise SystemExit(f'{path.name}: celestial shader entry layout changed')
    for profile in ('celestial_glare_profile.hlsli', 'sky_dome_gradient.hlsli'):
        source = source.replace(f'#include "{profile}"', path.with_name(profile).read_text(encoding='utf-8'))
    register_pattern = r'^((?:row_major )?float4(?:x4)? \w+(?:\[\d+\])?) : register\((c\d+)\);[^\n]*'
    registers = re.findall(register_pattern, source, flags=re.MULTILINE)
    if not registers or registers[0] != ('float4 DiscSkyComposition', 'c49'):
        raise SystemExit(f'{path.name}: celestial constant layout changed')
    source = re.sub(register_pattern, '', source, flags=re.MULTILINE)
    source = re.sub(r'^sampler2D (\w+) : register\(s(\d+)\);',
                    r'[[vk::binding(\2, 0)]] sampler2D \1;', source, flags=re.MULTILINE)
    # The celestial passes discard every pixel the effect or water mask marks (any effect channel, water r). A draw that
    # lands in the effect mask by mistake therefore hides the sun or moon there with no log line: see nlvk::maskDraw.
    mask_adapter = '''
[[vk::binding(8, 0)]] sampler2D LayerWater;
[[vk::binding(9, 0)]] sampler2D LayerEffect;
bool protectedCelestialPixel(float2 uv) {
    return tex2Dlod(LayerWater, float4(uv, 0, 0)).r > 0 ||
           any(tex2Dlod(LayerEffect, float4(uv, 0, 0)) > 0);
}
'''
    disc_sample = 'float4 texel=tex2Dlod(DiscTexture,float4(local*.5+.5,0,DiscTerrainPolicy.z));'
    if source.count(disc_sample) != 1:
        raise SystemExit(f'{path.name}: celestial body sampler changed')
    adapter = '[[vk::binding(16, 0)]] cbuffer Regs {\n' + '\n'.join(
        f'    {decl} : packoffset({slot});' for decl, slot in registers
    ) + '\n    float4 LayerCelestialBounds : packoffset(c57);\n};\n' + mask_adapter
    transfer = path.with_name('world_effects_transfer.hlsl').read_text(encoding='utf-8')
    emission = path.with_name('hdr_emission.hlsli').read_text(encoding='utf-8')
    shared = '#define NORTHLIGHT_LAYER_HDR\n' + adapter + transfer + emission + source
    compile_hlsl_fragment(tool, generated, 'solar_visibility', '#define NORTHLIGHT_SOLAR_WATER_MASK\n' + shared,
                          'SolarVisibilityPS', 'float4')
    for shader, entry in (('celestial_glare', 'CelestialDiscPS'), ('celestial_veil', 'CelestialVeilPS')):
        wrapped = shared + f'''
[[vk::binding(7, 0)]] sampler2D LayerCelestialScene;
float4 applyLayerCelestial(float2 uv) {{
    if (any(uv < LayerCelestialBounds.xy) || any(uv >= LayerCelestialBounds.zw)) discard;
    if (protectedCelestialPixel(uv)) discard;
    float4 light = {entry}(uv);
    if (DiscPolicy.x > 1.5) {{
        if (!any(light.rgb > 0)) discard;
        float3 scene = tex2Dlod(LayerCelestialScene, float4(uv, 0, 0)).rgb;
        float transmission = {"light.a" if entry == "CelestialDiscPS" else "1.0"};
        return float4(hdrCompositeEmission(scene, light.rgb, transmission), 1.0);
    }}
    return light;
}}
'''
        compile_hlsl_fragment(tool, generated, shader, wrapped, 'applyLayerCelestial', 'float4')


def compile_celestial_sky(tool, generated):
    """Compile CelestialSkyPS and MoonSkyboxTransmissionPS from celestial_disc_effects.hlsl."""
    path = northlight_paths.SHADERS / 'celestial_disc_effects.hlsl'
    full = path.read_text(encoding='utf-8')
    before, sep, after = full.partition('\nrow_major float4x4 TerrainMaskMatrix')
    if not sep:
        raise SystemExit(f'{path.name}: celestial shader entry layout changed')
    _, sky_sep, sky_body = after.partition('\nfloat4 CelestialSkyPS(')
    if not sky_sep:
        raise SystemExit(f'{path.name}: CelestialSkyPS entry not found')
    source = before + '\nfloat4 CelestialSkyPS(' + sky_body
    for profile in ('celestial_glare_profile.hlsli', 'sky_dome_gradient.hlsli'):
        source = source.replace(f'#include "{profile}"', path.with_name(profile).read_text(encoding='utf-8'))
    register_pattern = r'^((?:row_major )?float4(?:x4)? \w+(?:\[\d+\])?) : register\((c\d+)\);[^\n]*'
    registers = re.findall(register_pattern, source, flags=re.MULTILINE)
    if not registers or registers[0] != ('float4 DiscSkyComposition', 'c49'):
        raise SystemExit(f'{path.name}: celestial sky constant layout changed')
    source = re.sub(register_pattern, '', source, flags=re.MULTILINE)
    source = re.sub(r'^sampler2D (\w+) : register\(s(\d+)\);',
                    r'[[vk::binding(\2, 0)]] sampler2D \1;', source, flags=re.MULTILINE)
    adapter = '[[vk::binding(16, 0)]] cbuffer Regs {\n' + '\n'.join(
        f'    {decl} : packoffset({slot});' for decl, slot in registers
    ) + '\n};\n'
    shared = '#define NORTHLIGHT_LATE_SDR_SKY 1\n' + adapter + source
    compile_hlsl_fragment(tool, generated, 'celestial_sky_bg', shared, 'CelestialSkyPS', 'float4')
    compile_hlsl_fragment(tool, generated, 'moon_skybox_transmission', shared, 'MoonSkyboxTransmissionPS', 'float4')
    (generated / 'celestial_sky.h').write_text(
        '#pragma once\n#include "celestial_sky_bg.h"\n#include "moon_skybox_transmission.h"\n',
        encoding='utf-8',
    )


# Both water masks are R8_UNORM. The kernels and filter also accept the
# partial coverage of a retreating shore, so they skip only full water.
AO_WATER_SAMPLE = 'tex2Dlod(WaterMask,float4(uv,0,0)).r'
AO_FULL_WATER = f'{AO_WATER_SAMPLE} >= 0.995'


def compile_ao_variants(tool, generated):
    """Compile the shared HLSL AO kernels against the layer's sampled-world ABI."""
    source = '\n'.join((northlight_paths.SHADERS / name).read_text(encoding='utf-8') for name in
                       ('world_effects_transfer.hlsl', 'hdr_contact_transfer.hlsli', 'effects.hlsl'))
    register_pattern = r'^float4 (\w+)\s*:\s*register\((c\d+)\);[^\n]*'
    registers = re.findall(register_pattern, source, flags=re.MULTILINE)
    if any((name, f'c{slot}') not in registers for slot, name in enumerate(
            ('ImageAndClip', 'Lighting', 'Options', 'DepthRange'))):
        raise SystemExit('effects.hlsl: AO constant layout changed')
    block = '\n'.join(f'    float4 {name} : packoffset({slot});' for name, slot in registers)
    source = ('[[vk::binding(16, 0)]] cbuffer Regs {\n' + block + '\n};\n'
              + re.sub(register_pattern, '', source, flags=re.MULTILINE))
    for name, source_slot, layer_slot in (('Depth', 1, 0), ('WaterMask', 3, 3)):
        declaration = f'sampler2D {name} : register(s{source_slot});'
        if source.count(declaration) != 1:
            raise SystemExit(f'effects.hlsl: AO {name} sampler layout changed')
        source = source.replace(declaration, f'[[vk::binding({layer_slot}, 0)]] sampler2D {name};')
    source, water_count = re.subn(
        r'bool IsWater\(float2 uv,float depth\) \{.*?\n\}',
        f'bool IsWater(float2 uv,float depth) {{ return {AO_FULL_WATER}; }}',
        source, flags=re.DOTALL)
    if water_count != 1:
        raise SystemExit('effects.hlsl: AO water predicate changed')

    shared_source = source
    actor_text = (northlight_paths.SHADERS / 'ao_actor.hlsl').read_text(encoding='utf-8')
    methods = ('HDAO', 'HBAOPlus', 'GTAO', 'ASSAO')
    tiers = ('', 'Medium', 'Low')
    actor = (northlight_paths.SHADERS / 'ao_actor.hlsl').read_text(encoding='utf-8')
    ambient_declaration = 'sampler2D Ambient : register(s2);'
    mask_declaration = 'sampler2D AOActorMask : register(s4);'
    for text, declaration in ((source, ambient_declaration), (actor, mask_declaration)):
        if text.count(declaration) != 1:
            raise SystemExit(f'ao_actor.hlsl: expected sampler declaration {declaration}')
    source = source.replace(ambient_declaration, '[[vk::binding(2, 0)]] sampler2D Ambient;')
    actor = actor.replace(mask_declaration, '[[vk::binding(5, 0)]] sampler2D AOActorMask;')
    if actor.count('#include "effects.hlsl"') != 1 or actor.count('return tex2Dlod(AOActorMask') != 1:
        raise SystemExit('ao_actor.hlsl: expected shared source and mask sample')
    actor = actor.replace('#include "effects.hlsl"', source).replace(
        'return tex2Dlod(AOActorMask', 'return 1.0 - tex2Dlod(AOActorMask')
    compile_hlsl_fragment(tool, generated, 'actor_AOActorPrepare', actor, 'AOActorPrepare', 'float4', '')
    compile_matched_ao_bloom(tool, generated, shared_source, actor_text, methods, tiers)


def compile_matched_ao_bloom(tool, generated, shared_source, actor_text, methods, tiers):
    """D3D9's own AO, bounce, blur, apply and bloom entries, four-channel, for the layer's new path.

    Bindings: 0 depth, 1 AO nearest (Ambient), 2 AO linear (AmbientLinear), 3 water, 4 effect mask
    (EffectCoverage), 5 actor mask, 6 scene. The layer's effect mask keeps a = coverage of alpha
    layers (rgb = additive light), so D3D9's r (coverage) and g (lit-alpha share) both read a,
    which makes AOBlur's coverage term the identity and Composite's weight saturate(a)."""
    def replace_once(text, old, new, what):
        if text.count(old) != 1:
            raise SystemExit(f'effects.hlsl: AO {what} changed')
        return text.replace(old, new)

    source = shared_source
    for old, new, what in (
            ('sampler2D Scene : register(s0);', '[[vk::binding(6, 0)]] sampler2D Scene;', 'Scene sampler'),
            ('sampler2D Ambient : register(s2);', '[[vk::binding(1, 0)]] sampler2D Ambient;', 'Ambient sampler'),
            ('sampler2D AmbientLinear : register(s0);', '[[vk::binding(2, 0)]] sampler2D AmbientLinear;',
             'AmbientLinear sampler'),
            ('sampler2D EffectCoverage : register(s7);', '[[vk::binding(4, 0)]] sampler2D EffectCoverage;',
             'EffectCoverage sampler'),
            ('    float4 EffectCoverageInfo : packoffset(c79);\n',
             '#define EffectCoverageInfo float4(1, 0, 0, 0)\n', 'EffectCoverageInfo constant'),
            ('tex2Dlod(EffectCoverage,float4(uv,0,0)).rg', 'tex2Dlod(EffectCoverage,float4(uv,0,0)).aa',
             'blur coverage read'),
            ('saturate(effect.r)', 'saturate(effect.a)', 'composite coverage weight')):
        source = replace_once(source, old, new, what)

    # Only the shore depth override has fractional coverage. Keep the ordinary
    # composite free of five extra water samples and the exposure blend.
    shore = source
    for old, new, what in (
            ('if (depth < SKY_DEPTH && !IsWater(uv,depth)) {',
             f'float waterCoverage = {AO_WATER_SAMPLE};\n    if (depth < SKY_DEPTH && waterCoverage < 0.995) {{',
             'composite water coverage gate'),
            ('[branch] if (ad < SKY_DEPTH) {',
             '[branch] if (ad < SKY_DEPTH && !IsWater(auv, ad)) {',
             'composite upsample water guard'),
            ('ambient = sumWeight > 0.00001 ? ambient / max(sumWeight, 0.00001)\n                                 : float4(0, 0, 0, 1);',
             'ambient = sumWeight > 0.00001 ? ambient / max(sumWeight, 0.00001)\n                                 : float4(0, 0, 0, 1);\n    ambient.a = lerp(ambient.a, 1.0, waterCoverage);\n    ambient.rgb *= 1.0 - waterCoverage;',
             'composite shoreline exposed weight')):
        shore = replace_once(shore, old, new, what)

    outputs = []

    def build(name, text, entry):
        compile_hlsl_fragment(tool, generated, 'matched_' + name, text, entry, 'float4')
        outputs.append('matched_' + name)

    kernels = ['AOOnly']
    for method in methods:
        kernels += [method + 'Only' + tier for tier in tiers]
    for kernel in kernels:
        build(kernel, source, kernel)
    vbao_source = shader_sources.vbao_source_text(northlight_paths.SHADERS, source)
    vbao_kernels = shader_sources.VBAO_ONLY_ENTRIES
    for kernel in vbao_kernels:
        build(kernel, vbao_source, kernel)
    for entry in ('AO', 'AOBlur', 'AOBlurNoWater', 'ContactBloom', 'CompositeNeutral'):
        build(entry, source, entry)
    binary = replace_once(source, AO_FULL_WATER, f'{AO_WATER_SAMPLE} > .5', 'binary water predicate')
    build('Composite', binary, 'Composite')
    build('ShoreComposite', shore, 'Composite')
    # Stock Vulkan has SDR scene colour. Reuse its bright transfer, then
    # run the exact same reductions, resolve and reconstruction as HDR.
    wide = source + '''
#define HdrScene Scene
#define HdrExtra AmbientLinear
#define HdrParams Options
#define hdrBright Bright
''' + (northlight_paths.SHADERS / 'wide_bloom.hlsl').read_text(encoding='utf-8') + '''
float4 WideBloomComposite(float2 uv : TEXCOORD0) : COLOR0 {
    float4 colour = tex2D(Scene, uv);
    float3 glow = hdrWideHalo(uv, Options.zw) * Options.x;
    return float4(saturate(colour.rgb + glow * (1 - saturate(colour.rgb))), colour.a);
}
'''
    wide_entries = ('HdrBloomWideHorizontal', 'HdrBloomWideVertical', 'HdrBloomWideResolve', 'WideBloomComposite')
    for entry in wide_entries:
        build(entry, wide, entry)
    # Debug views 3-7 (Composite covers 1-2). Ambient holds the filtered (4) or raw (5) AO in alpha.
    debug_view = '''
float4 DebugView(float2 uv : TEXCOORD0) : COLOR0
{
    float depth = ReadDepth(uv);
    float3 p = Position(uv, depth);
    float4 effect = saturate(tex2Dlod(EffectCoverage, float4(uv, 0, 0)));
    if (Options.z > 6.5) {
        float fogShare = 0;
        if (LegacyFog.w > .5 && depth < SKY_DEPTH) {
            float b = max(p.z * LegacyFog.x + LegacyFog.y, 0);
            float v = b == 0 ? 0 : min(pow(b, LegacyFog.z), 1);
            fogShare = 1 - v;
        }
        return float4(fogShare.xxx, 1);
    }
    if (Options.z > 5.5)
        return float4(effect.a, max(max(effect.r, effect.g), effect.b), tex2Dlod(WaterMask, float4(uv, 0, 0)).r, 1);
    if (Options.z > 3.5) return float4(tex2Dlod(Ambient, float4(uv, 0, 0)).aaa, 1);
    if (Options.z > 2.5) return float4(depth < SKY_DEPTH ? NeighbourNormal(uv, p) * .5 + .5 : float3(0, 0, 0), 1);
    return float4(0, 0, 0, 1);
}
'''
    build('DebugView', source + debug_view, 'DebugView')
    fused = ''.join(
        f'float4 FusedBounce_{k}(float2 uv : TEXCOORD0) : COLOR0 {{ return float4(AOImpl(uv, true).rgb, {k}(uv).a); }}\n'
        for k in kernels[1:])
    for k in kernels[1:]:
        build('AOBounce_' + k, source + fused, 'FusedBounce_' + k)
    vbao_fused = ''.join(
        f'float4 FusedBounce_{k}(float2 uv : TEXCOORD0) : COLOR0 {{ return float4(AOImpl(uv, true).rgb, {k}(uv).a); }}\n'
        for k in vbao_kernels)
    for k in vbao_kernels:
        build('AOBounce_' + k, vbao_source + vbao_fused, 'FusedBounce_' + k)

    mask = 'sampler2D AOActorMask : register(s4);'
    actor = replace_once(actor_text, mask, '[[vk::binding(5, 0)]] sampler2D AOActorMask;', 'actor mask sampler')
    actor = replace_once(actor, '#include "effects.hlsl"', source, 'actor include')
    actor = replace_once(actor, 'return tex2Dlod(AOActorMask', 'return 1.0 - tex2Dlod(AOActorMask', 'actor mask sample')
    actor_kernels = ('HBAOActorOnly', 'GTAOActorOnly')
    actor += ''.join(
        f'float4 FusedBounce_{k}(float2 uv : TEXCOORD0) : COLOR0 {{ return float4(AOImpl(uv, true).rgb, {k}(uv).a); }}\n'
        for k in actor_kernels)
    for k in actor_kernels:
        build('actor_' + k, actor, k)
        build('AOBounce_actor_' + k, actor, 'FusedBounce_' + k)

    def table(names):
        return ', '.join(f'{{{n}_spv, sizeof {n}_spv}}' for n in names)

    all_methods = (*methods, 'VBAO')
    method_tables = [[f'matched_{m}Only{t}' for t in tiers] for m in all_methods]
    bounce_tables = [[f'matched_AOBounce_{m}Only{t}' for t in tiers] for m in all_methods]
    (generated / 'ao_bloom_matched.h').write_text('\n'.join([
        '#pragma once', '#include <cstddef>', '#include <cstdint>',
        *(f'#include "{n}.h"' for n in outputs),
        'namespace nlvk {',
        'struct MatchedShader { const uint32_t* code; std::size_t bytes; };',
        '// Method 0 (SSAO) has one kernel for every quality; methods 1-5 are HDAO, HBAO+, GTAO, ASSAO, VBAO.',
        'inline MatchedShader matchedAoKernel(unsigned method, unsigned quality) {',
        '    static constexpr MatchedShader shaders[5][3] = {',
        *('        {' + table(row) + '},' for row in method_tables), '    };',
        '    if (method == 0) return {matched_AOOnly_spv, sizeof matched_AOOnly_spv};',
        '    if (method > 5 || quality > 2) return {};',
        '    return shaders[method - 1][quality];', '}',
        '// Bounce rgb plus the same method kernel\'s alpha in one draw (method 1-5; method 0 uses matchedAo).',
        'inline MatchedShader matchedAoBounceKernel(unsigned method, unsigned quality) {',
        '    static constexpr MatchedShader shaders[5][3] = {',
        *('        {' + table(row) + '},' for row in bounce_tables), '    };',
        '    if (method == 0 || method > 5 || quality > 2) return {};',
        '    return shaders[method - 1][quality];', '}',
        'inline MatchedShader matchedAo() { return {matched_AO_spv, sizeof matched_AO_spv}; }',
        'inline MatchedShader matchedAoBlur() { return {matched_AOBlur_spv, sizeof matched_AOBlur_spv}; }',
        'inline MatchedShader matchedAoBlurNoWater() { return {matched_AOBlurNoWater_spv, sizeof matched_AOBlurNoWater_spv}; }',
        'inline MatchedShader matchedDebugView() { return {matched_DebugView_spv, sizeof matched_DebugView_spv}; }',
        'inline MatchedShader matchedComposite() { return {matched_Composite_spv, sizeof matched_Composite_spv}; }',
        'inline MatchedShader matchedCompositeNeutral() { return {matched_CompositeNeutral_spv, sizeof matched_CompositeNeutral_spv}; }',
        'inline MatchedShader matchedShoreComposite() { return {matched_ShoreComposite_spv, sizeof matched_ShoreComposite_spv}; }',
        'inline MatchedShader matchedContactBloom() { return {matched_ContactBloom_spv, sizeof matched_ContactBloom_spv}; }',
        *(f'inline MatchedShader matched{n}() {{ return {{matched_{n}_spv, sizeof matched_{n}_spv}}; }}' for n in wide_entries),
        'inline MatchedShader matchedActorKernel(unsigned method) {',
        '    if (method == 2) return {matched_actor_HBAOActorOnly_spv, sizeof matched_actor_HBAOActorOnly_spv};',
        '    if (method == 3) return {matched_actor_GTAOActorOnly_spv, sizeof matched_actor_GTAOActorOnly_spv};',
        '    return {};', '}',
        'inline MatchedShader matchedActorBounceKernel(unsigned method) {',
        '    if (method == 2) return {matched_AOBounce_actor_HBAOActorOnly_spv, sizeof matched_AOBounce_actor_HBAOActorOnly_spv};',
        '    if (method == 3) return {matched_AOBounce_actor_GTAOActorOnly_spv, sizeof matched_AOBounce_actor_GTAOActorOnly_spv};',
        '    return {};', '}',
        '}', '',
    ]), encoding='utf-8')


def inline_hlsl_includes(text, seen=None):
    """Expand every local #include once, so one translation unit can take the layer's register rewrite."""
    seen = set() if seen is None else seen

    def expand(match):
        name = match[1]
        if name in seen:
            return ''
        seen.add(name)
        return inline_hlsl_includes((northlight_paths.SHADERS / name).read_text(encoding='utf-8'), seen)

    return re.sub(r'^[ \t]*#[ \t]*include[ \t]+"([^"\r\n]+)"[^\n]*$', expand, text, flags=re.MULTILINE)


# Layer bindings of the samplers D3D9's directional shadow entries read (set 0). Constants share binding 16
# (`Regs`, D3D9's row numbers), as in the AO and bloom shaders.
DIRECTIONAL_SHADOW_BINDINGS = {
    'Depth': 0, 'NormalBuffer': 1, 'ShadowNear': 2, 'ShadowFar': 3, 'WaterMask': 4, 'ActorMap': 5, 'ActorTileMap': 6,
    'PreviousStaticNear': 7, 'PreviousStaticFar': 8, 'CurrentDynamicNear': 9, 'CurrentDynamicFar': 10,
}
PARKED_SAMPLER_BINDING = 32


CONSTANT_DECL = (r'^(?:uniform\s+)?((?:row_major\s+)?float4(?:x4)?)\s+(\w+)(\[\d+\])?'
                 r'\s*:\s*register\((c\d+)\)\s*;[^\n]*')
SAMPLER_DECL = r'^(sampler2D|samplerCUBE) (\w+)\s*:\s*register\(s\d+\);[^\n]*'


def rebind_source(text, table, extra_block=(), keep=None, cbuffer=('Regs', 16)):
    """Move D3D9 register(cN)/register(sN) declarations into the layer's ABI (set 0).

    Constants go into one cbuffer at D3D9's row numbers; `keep` (a set of names) limits that to the
    constants one pass reads, the others stay plain, unused globals. Samplers named in `table` get
    their binding. An unlisted sampler is parked at 32+, which check_pass_bindings rejects if the entry reads it."""
    registers = re.findall(CONSTANT_DECL, text, flags=re.MULTILINE)
    text = re.sub(CONSTANT_DECL, lambda m: '' if keep is None or m[2] in keep else f'{m[1]} {m[2]}{m[3] or ""};',
                  text, flags=re.MULTILINE)
    seen = set()
    block = []
    for kind, name, size, slot in registers:
        if name not in seen and (keep is None or name in keep):
            seen.add(name)
            block.append(f'    {kind} {name}{size} : packoffset({slot});')
    block += extra_block

    def sampler(match):
        kind, name = match[1], match[2]
        # Declared-but-unlisted samplers keep a parking binding; glslang drops them unless an entry reads them.
        binding = table.get(name, PARKED_SAMPLER_BINDING + len(parked))
        if name not in table:
            parked.append(name)
        return f'[[vk::binding({binding}, 0)]] {kind} {name};'

    parked = []
    text = re.sub(SAMPLER_DECL, sampler, text, flags=re.MULTILINE)
    return f'[[vk::binding({cbuffer[1]}, 0)]] cbuffer {cbuffer[0]} {{\n' + '\n'.join(block) + '\n};\n' + text


def directional_shadow_source(transition, bindings):
    """D3D9's world source (and the direction-step wrapper) with registers moved into the layer's ABI."""
    world = shader_sources.world_source_text(northlight_paths.SHADERS / 'world_effects.hlsl')
    if transition:
        text = (northlight_paths.SHADERS / 'shadow_transition.hlsl').read_text(encoding='utf-8').replace(
            '#include "world_effects.hlsl"', world)
    else:
        text = world
    text = inline_hlsl_includes(text.replace('\r\n', '\n'))
    # The actor entries take their matrices as uniform parameters; the wrapper reads them from the same rows.
    return rebind_source(text, bindings, ['    row_major float4x4 ActorMatrix : packoffset(c68);',
                                          '    float4 ActorInfo : packoffset(c72);'])


def compile_directional_shadow(tool, generated, bindings=None):
    """D3D9's directional shadow receiver, direction-step and actor entries, one shader each."""
    bindings = DIRECTIONAL_SHADOW_BINDINGS if bindings is None else bindings
    steady = directional_shadow_source(False, bindings)
    transition = directional_shadow_source(True, bindings)
    hard = '''
float4 NL_HardDirectionalShadow(float2 uv : TEXCOORD0) : COLOR0 {
    float2 screen = uv; uv = halfDepthUV(uv); float depth = normalizedDepth(uv);
    if (depth >= .99999 || waterDistance(uv, depth) > 0) return 1;
    float4 normal = shadowReceiver(screen, depth, tex2Dlod(NormalBuffer, float4(screen, 0, 0)));
    float3 p = worldPosition(uv, depth) + normal.xyz * (.08 * saturate(normal.w));
    float v = directionalShadowFiltered(p, normal.xyz, saturate(normal.w), false, normal.w);
    return float4(v, v, v, 1);
}
'''
    actors = ''.join(
        f'float4 NL_{entry}(float2 uv : TEXCOORD0) : COLOR0 {{ return {entry}(uv, ActorMatrix, ActorInfo); }}\n'
        for entry in ('ActorShadow', 'ActorShadowUniform', 'UnifiedDirectionalShadow'))
    tiles = ''.join(f'float4 NL_{entry}(float2 uv : TEXCOORD0) : COLOR0 {{ return {entry}(uv, ActorInfo); }}\n'
                    for entry in ('ActorTiles', 'ActorTilesWide'))
    outputs = []
    for name, text, entry in (
            ('UnifiedDirectionalShadow', steady + actors, 'NL_UnifiedDirectionalShadow'),
            ('DirectionalShadow', steady, 'DirectionalShadow'),
            ('HardDirectionalShadow', steady + hard, 'NL_HardDirectionalShadow'),
            ('ActorShadow', steady + actors, 'NL_ActorShadow'),
            ('ActorShadowUniform', steady + actors, 'NL_ActorShadowUniform'),
            ('ActorTiles', steady + tiles, 'NL_ActorTiles'),
            ('ActorTilesWide', steady + tiles, 'NL_ActorTilesWide'),
            ('DirectionalShadowTransitionCurrent', transition, 'DirectionalShadowTransitionCurrent'),
            ('DirectionalShadowTransitionPrevious', transition, 'DirectionalShadowTransitionPrevious')):
        compile_hlsl_fragment(tool, generated, 'directional_' + name, text, entry, 'float4')
        outputs.append('directional_' + name)
    accessors = [f'inline DirectionalShadowShader directional{n[len("directional_"):]}() '
                 f'{{ return {{{n}_spv, sizeof {n}_spv}}; }}' for n in outputs]
    (generated / 'directional_shadow.h').write_text('\n'.join([
        '#pragma once', '#include <cstddef>', '#include <cstdint>',
        *(f'#include "{n}.h"' for n in outputs),
        'namespace nlvk {',
        '// D3D9 directional shadow entries. Samplers: set 0 bindings 0 Depth, 1 NormalBuffer, 2 ShadowNear, 3 ShadowFar,',
        '// 4 WaterMask, 5 ActorMap, 6 ActorTileMap, 7-10 PreviousStaticNear/Far, CurrentDynamicNear/Far; constants: binding 16, D3D9 rows.',
        'struct DirectionalShadowShader { const uint32_t* code; std::size_t bytes; };',
        *accessors, '}', '',
    ]), encoding='utf-8')
    return outputs


# Layer bindings for D3D9's menu precipitation entries (shaders/surface_effects.hlsl).
MENU_WEATHER_BINDINGS = {'SnowMaterial': 2, 'FinalDepth': 3, 'WeatherRoof': 5}


def compile_menu_weather(tool, generated):
    """D3D9's precipitation entries (shaders/surface_effects.hlsl), rebound onto the layer's ABI."""
    source = inline_hlsl_includes((northlight_paths.SHADERS / 'surface_effects.hlsl').read_text(
        encoding='utf-8').replace('\r\n', '\n'))
    rebound = rebind_source(source, MENU_WEATHER_BINDINGS)
    outputs = []
    for name, entry in (
            ('menu_rain_quality', 'RainQuality'),
            ('menu_snow_quality', 'SnowQuality'),
            ('menu_rain_performance', 'RainPerformance'),
            ('menu_snow_performance', 'SnowPerformance')):
        compile_hlsl_fragment(tool, generated, name, rebound, entry, 'float4')
        outputs.append((name, entry))
    accessors = [f'inline MenuWeatherShader menu{entry}() {{ return {{{name}_spv, sizeof {name}_spv}}; }}'
                 for name, entry in outputs]
    bindings = ', '.join(f'{k} = {v}' for k, v in MENU_WEATHER_BINDINGS.items())
    (generated / 'menu_weather.h').write_text('\n'.join([
        '#pragma once', '#include <cstddef>', '#include <cstdint>',
        *(f'#include "{name}.h"' for name, _ in outputs),
        'namespace nlvk {',
        '// D3D9 precipitation entries from shaders/surface_effects.hlsl (constants at binding 16, D3D9 rows).',
        f'namespace menuWeather {{ enum : unsigned {{ {bindings} }}; }}',
        'struct MenuWeatherShader { const uint32_t* code; std::size_t bytes; };',
        *accessors, '}', '',
    ]), encoding='utf-8')
    return [name for name, _ in outputs]


# --- D3D9 screen-lighting family: lighting buffer, GI, light history, local lights, caster, composite ---
# One binding table per pass (name -> set 0 binding). Names are D3D9's sampler names; the lists are the sets
# glslang reflection measured per entry (lights-gi plan, "Sampler sets per entry"). Aliases of one D3D9
# register get their own bindings, so a table never exceeds 16 samplers.
def _table(*names):
    return {name: index for index, name in enumerate(names)}


WORLD_LIGHTING_TABLES = {
    'Lighting': _table('Depth', 'BumpMaterial', 'WaterMask', 'NormalBuffer', 'ShadowNear', 'ShadowFar',
                       'LocalVisibility', 'ProbeMetadata', 'ProbeVisibility', 'ProbeR', 'ProbeG', 'ProbeB',
                       'ProbePrevious', 'DirectionalVisibility', 'ActorVisibility', 'SurfaceMoonCloudAtlas'),
    'Gi': _table('Depth', 'WaterMask', 'LocalVisibility', 'ProbeMetadata', 'ProbeVisibility', 'ProbeR', 'ProbeG',
                 'ProbeB', 'ProbePrevious', 'NormalBuffer', 'DetailProbes'),
    'RemovalSmooth': _table('Depth', 'BaselineLighting', 'Scene', 'AmbientOcclusion', 'NormalBuffer',
                            'LightingBuffer', 'CurrentDistance'),
    'TemporalLight': _table('Depth', 'WaterMask', 'LightingBuffer', 'BaselineLighting', 'Scene', 'AmbientOcclusion',
                            'NormalBuffer', 'CurrentDistance', 'SmoothedLighting', 'DepthHistory', 'LightHistory'),
    'Distance': _table('Depth'),
    'FogTemporal': _table('Depth', 'FogBuffer', 'FogHistory', 'DepthHistory'),
    'LocalDirect': _table('Depth', 'BumpMaterial', 'WaterMask', 'NormalBuffer', 'BaselineLighting'),
    'LocalLighting': {'LocalDepth': 0, 'LocalCube': 1, 'LocalResolved': 1, 'LocalWater': 2, 'LocalNormals': 3,
                      'LocalBaseline': 4, 'BumpMaterial': 5},
    'Caster': {'LocalAlpha': 0},
    'Composite': _table('Depth', 'WaterMask', 'EffectCoverage', 'Scene', 'CurrentDistance', 'LightingBuffer',
                        'BaselineLighting', 'AmbientOcclusion', 'PrelitDaylight', 'CurrentLocalLighting',
                        'HdrLinearBase', 'DitherNoise', 'FogBuffer', 'WaterDiffuse', 'WaterBounce'),
    'Hdr': _table('HdrScene', 'HdrAux', 'HdrExtra'),
}
# Constants one local-light pass reads. They share rows c0-c13 with each other (own Regs upload per pass),
# so each pass declares only its own; LocalShadowVS gets a separate vertex-stage buffer at binding 18.
LOCAL_LIGHTING_CONSTANTS = {'LocalImage', 'LocalProjection', 'LocalDepthInfo', 'LocalInverseView', 'LocalPosition',
                            'LocalColor', 'LocalShadow', 'LocalGain', 'LocalSun', 'LocalShadowOffset', 'BumpControl'}
CASTER_VERTEX_BINDING = 18
UV_ONLY = 'float4 main([[vk::location(0)]] float2 uv : TEXCOORD0) : SV_Target0 { return {entry}(uv); }\n'
VPOS = ('float4 main([[vk::location(0)]] float2 uv : TEXCOORD0, float4 fragment : SV_Position) : SV_Target0 '
        '{ return {entry}(uv, fragment.xy - 0.5); }\n')  # D3D9's VPOS has no half-pixel offset
WIDE = ('float4 main([[vk::location(0)]] float2 uv : TEXCOORD0) : SV_Target0 '
        '{ return {entry}(uv, LampPos16, LampColor16); }\n')


def mrt_wrapper(struct, fields):
    out = ''.join(f'    float4 t{i} : SV_Target{i};\n' for i in range(len(fields)))
    body = ''.join(f'    r.t{i} = o.{field};\n' for i, field in enumerate(fields))
    return (f'struct NL_Out {{\n{out}}};\n'
            f'NL_Out main([[vk::location(0)]] float2 uv : TEXCOORD0) {{\n'
            f'    {struct} o = {{entry}}(uv);\n    NL_Out r;\n{body}    return r;\n}}\n')


CASTER_VERTEX = '''struct NL_VertexOut {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] float4 clip : TEXCOORD7;
    [[vk::location(2)]] float4 diffuse : COLOR0;
};
NL_VertexOut main([[vk::location(0)]] float3 position : POSITION0, [[vk::location(1)]] float2 uv : TEXCOORD0) {
    LocalCaster c = LocalShadowVS(position, uv);
    NL_VertexOut o;
    o.position = c.position; o.uv = c.uv; o.clip = c.clip; o.diffuse = float4(1, 1, 1, 1);
    return o;
}
'''
# The static caster mirror's triangles come from a storage buffer (set 1, binding 0: words[1] = first face, words[2] =
# first vertex, faces of 4 words = 3 vertex indices + material, vertices of 5 words = position, uv), drawn
# non-indexed, 3 vertices per face; the vertex stage is D3D9's LocalShadowVS all the same.
CASTER_ARENA_VERTEX = '''[[vk::binding(0, 1)]] StructuredBuffer<uint> CasterArena;
struct NL_VertexOut {
    float4 position : SV_Position;
    [[vk::location(0)]] float2 uv : TEXCOORD0;
    [[vk::location(1)]] float4 clip : TEXCOORD7;
    [[vk::location(2)]] nointerpolation uint material : TEXCOORD6;
};
NL_VertexOut main(uint id : SV_VertexID) {
    uint face = CasterArena[1] + (id / 3) * 4;
    uint vertex = CasterArena[2] + CasterArena[face + id % 3] * 5;
    float3 position = asfloat(uint3(CasterArena[vertex], CasterArena[vertex + 1], CasterArena[vertex + 2]));
    float2 uv = asfloat(uint2(CasterArena[vertex + 3], CasterArena[vertex + 4]));
    LocalCaster c = LocalShadowVS(position, uv);
    NL_VertexOut o;
    o.position = c.position; o.uv = c.uv; o.clip = c.clip; o.material = CasterArena[face + 3];
    return o;
}
'''
# The cube pass stores only COLOR0. Apply the static arena's material coverage
# before D3D9's range, carrier exclusion and depth calculation.
CASTER_PIXEL = '''[[vk::binding(0, 1)]] StructuredBuffer<uint> CasterArena;
#define NL_CASTER_WORD(index) CasterArena[index]
#include "caster_coverage.hlsli"
float4 main([[vk::location(0)]] float2 uv : TEXCOORD0, [[vk::location(1)]] float4 clip : TEXCOORD7,
            [[vk::location(2)]] nointerpolation uint material : TEXCOORD6) : SV_Target0 {
    if (!casterCovered(material, uv.x, uv.y)) discard;
    return LocalShadowPS(uv, clip, float4(1, 1, 1, 1)).native;
}
'''
LIGHTING_MRT = ('LightingOutput', ('correction', 'baseline', 'daylight'))
# (generated name, entry, table, wrapper)
WORLD_LIGHTING_ENTRIES = (
    *((name, name, 'Lighting', mrt_wrapper(*LIGHTING_MRT)) for name in (
        'WorldLightingSoft', 'WorldLightingShared', 'WorldLightingUnshadowed', 'WorldLightingUnshadowedGI')),
    ('WorldGI', 'WorldGI', 'Gi', mrt_wrapper('GIOutput', ('correction', 'prelit'))),
    ('WorldGIDetail', 'WorldGIDetail', 'Gi', mrt_wrapper('GIOutput', ('correction', 'prelit'))),
    ('RemovalSmooth', 'RemovalSmooth', 'RemovalSmooth', UV_ONLY),
    ('TemporalLight', 'TemporalLight', 'TemporalLight', mrt_wrapper('TemporalOutput', ('light', 'depth'))),
    ('TemporalLightOnly', 'TemporalLight', 'TemporalLight', mrt_wrapper('TemporalOutput', ('light',))),
    ('WorldDistance', 'WorldDistance', 'Distance', UV_ONLY),
    ('FogTemporal', 'FogTemporal', 'FogTemporal', UV_ONLY),
    ('FogTemporalKeepAlpha', 'FogTemporalKeepAlpha', 'FogTemporal', UV_ONLY),
    *((name, name, 'LocalDirect', UV_ONLY) for name in (
        'LocalDirect', 'LocalDirect1', 'LocalDirectGlint', 'LocalDirect1Glint', 'LocalFlash')),
    *((name, name, 'LocalDirect', WIDE) for name in ('LocalDirect16', 'LocalDirect16Glint')),
    *((name, name, 'Composite', VPOS) for name in (
        'WorldComposite', 'WorldCompositeDistance', 'WorldPrelitComposite', 'WorldPrelitCompositeDistance',
        'WorldCompositeHdr', 'WorldPrelitCompositeHdr', 'WorldUnlitCompositeHdr',
        'WorldWaterCompositeHdr', 'WorldWaterPrelitCompositeHdr',
        'WorldUnlitComposite', 'WorldProbeLamps', 'WorldWaterComposite', 'WorldWaterPrelitComposite')),
)
LOCAL_LIGHTING_ENTRIES = ('LocalLighting', 'LocalLightingSoft', 'LocalLightingPcss', 'LocalLightingGlint',
                          'LocalLightingGlintPcss')


FOG_TEMPORAL_ANCHOR = 'float4 FogTemporal(float2 uv:TEXCOORD0):COLOR0 {'


def fog_temporal_keep_alpha(source):
    """D3D9's FogTemporal with the current fog's alpha kept: regional fog stores the view distance there and
    the composite needs this frame's value, not the accumulated one. Derived from the HLSL text so that
    shaders/world_effects_fog_filter.hlsl (whose hash D3D9 pins) stays untouched."""
    if source.count(FOG_TEMPORAL_ANCHOR) != 1:
        raise SystemExit('FogTemporalKeepAlpha: FogTemporal changed in shaders/world_effects_fog_filter.hlsl')
    source = source.replace(FOG_TEMPORAL_ANCHOR, 'float4 FogTemporalAccumulated(float2 uv:TEXCOORD0):COLOR0 {')
    return source + '''
float4 FogTemporalKeepAlpha(float2 uv:TEXCOORD0):COLOR0 {
    float4 accumulated=FogTemporalAccumulated(uv);
    float2 size=ScreenSize.zw;
    float4 current=tex2Dlod(FogBuffer,float4((floor(uv*size)+.5)/size,0,0));
    return float4(accumulated.rgb,current.a);
}
'''


def pass_bindings(spirv):
    """(set, binding) of every decorated variable in a SPIR-V module."""
    words = struct.unpack(f'<{len(spirv) // 4}I', spirv)
    sets, bindings, i = {}, {}, 5
    while i < len(words):
        count, opcode = words[i] >> 16, words[i] & 0xFFFF
        if opcode == 71 and words[i + 2] in (33, 34):  # OpDecorate DescriptorSet / Binding
            (bindings if words[i + 2] == 33 else sets)[words[i + 1]] = words[i + 3]
        i += max(count, 1)
    return [(sets.get(target, 0), binding) for target, binding in bindings.items()]


def compile_world_lighting_stage(tool, generated, name, source, stage, table, extra_bindings=(16, 17)):
    """Compile one wrapped HLSL entry; fail when it reads anything outside its pass table (AC-16)."""
    if len(set(table.values())) > 16:
        raise SystemExit(f'{name}: pass table needs more than 16 sampler bindings')
    allowed = {*table.values(), *extra_bindings}

    def run_stage():
        spv_path = generated / (name + '.spv')
        _run_glslang(
            [str(tool), '--stdin', '-D', '-V', '-S', stage, '-e', 'main', '--hlsl-dx9-compatible',
             '--target-env', 'vulkan1.2', '-Os', '--spirv-val', '-o', str(spv_path)],
            name,
            input=source,
        )
        spirv = spv_path.read_bytes()
        spv_path.unlink()
        for descriptor_set, binding in pass_bindings(spirv):
            if (descriptor_set, binding) == (1, 0) and name in ('wl_LocalShadowArenaVS', 'wl_LocalShadowPS'):
                continue
            if descriptor_set != 0 or binding not in allowed:
                raise SystemExit(f'{name}: reads a descriptor (set {descriptor_set}, binding {binding}) outside its '
                                 f'pass table {sorted(allowed)}; add the sampler to the table or fix the entry')
        words = struct.unpack(f'<{len(spirv) // 4}I', spirv)
        rows = ',\n'.join('    ' + ', '.join(f'0x{w:08x}' for w in words[i:i + 6]) for i in range(0, len(words), 6))
        (generated / (name + '.h')).write_text(
            f'#pragma once\n#include <cstdint>\nstatic const uint32_t {name}_spv[] = {{\n{rows}\n}};\n', encoding='utf-8')

    _submit_shader(run_stage)


def compile_world_lighting(tool, generated):
    """D3D9's lighting, GI, history, local-light, caster and composite entries, one shader per pass."""
    world = inline_hlsl_includes(shader_sources.world_source_text(
        northlight_paths.SHADERS / 'world_effects.hlsl').replace('\r\n', '\n'))
    local = inline_hlsl_includes((northlight_paths.SHADERS / 'local_light_effects.hlsl').read_text(
        encoding='utf-8').replace('\r\n', '\n'))
    tables = WORLD_LIGHTING_TABLES
    wide_rows = ['    float4 LampPos16[16] : packoffset(c84);', '    float4 LampColor16[16] : packoffset(c100);']
    outputs = []

    def build(name, source, stage, table):
        compile_world_lighting_stage(tool, generated, 'wl_' + name, source, stage, tables[table],
                                     (16, 17, CASTER_VERTEX_BINDING))
        outputs.append((name, table))

    for name, entry, table, wrapper in WORLD_LIGHTING_ENTRIES:
        extra = wide_rows if wrapper is WIDE else []
        source = rebind_source(world, tables[table], extra)
        if entry in ('WorldLightingSoft', 'WorldLightingShared'):
            source = '#define NORTHLIGHT_VK_CONTACT_SHADOWS 1\n' + source
        if entry == 'WorldPrelitCompositeDistance':
            source = '#define NORTHLIGHT_SEPARATE_ROOM_FOG 1\n' + source
        if table in ('Composite', 'Lighting'):
            # The depth pass packs opaque depth and water surface depth into one image.
            # Adapt this host's mask layout once. D3D9 supplies distance and coverage directly.
            for coord, count in (('uv', 1), ('tapUV', 2 if table == 'Composite' else 0)):
                read = f'tex2Dlod(WaterMask,float4({coord},0,0)).rg'
                if source.count(read) < count:
                    raise SystemExit('world composite: water mask read changed')
                source = source.replace(read, f'packedWaterMask({coord})')
            marker = 'float waterDistance('
            source = source.replace(marker, """float2 packedWaterMask(float2 uv) {
    float z=tex2Dlod(WaterMask,float4(uv,0,0)).g;
    return z>0?float2(viewDistance(saturate((z-Projection.w)*DepthParams.x)),1):float2(0,0);
}
""" + marker, 1)
        if table == 'Composite':
            source = '#define NORTHLIGHT_ADDITIVE_EFFECT_MASK 1\n' + source
        if entry == 'FogTemporalKeepAlpha':
            source = fog_temporal_keep_alpha(source)
        build(name, source + wrapper.replace('{entry}', entry), 'frag', table)
    # Compile presentation directly from the shared HDR source, with the same c0..c7
    # rows as the proxies. The layer supplies linear FP16 targets and filtering.
    hdr = inline_hlsl_includes((northlight_paths.SHADERS / 'hdr_effects.hlsl').read_text(encoding='utf-8'))
    hdr = rebind_source(hdr, tables['Hdr'])
    for entry in ('HdrDecodeWorld', 'HdrMeter', 'HdrReduceLinear', 'HdrAdapt', 'HdrWorldLinearOnly',
                  'HdrBloomHorizontal', 'HdrBloomVertical', 'HdrBloomWideHorizontal', 'HdrBloomWideVertical',
                  'HdrBloomWideResolve'):
        build(entry, hdr + UV_ONLY.replace('{entry}', entry), 'frag', 'Hdr')
    for entry in LOCAL_LIGHTING_ENTRIES:
        build(entry, rebind_source(local, tables['LocalLighting'], keep=LOCAL_LIGHTING_CONSTANTS)
              + UV_ONLY.replace('{entry}', entry), 'frag', 'LocalLighting')
    build('LocalShadowPS', rebind_source(local, tables['Caster'], keep={'LocalMaterial', 'LocalSphere'})
          + inline_hlsl_includes(CASTER_PIXEL), 'frag', 'Caster')
    vertex = rebind_source(local, tables['Caster'], keep={'LocalFaceMatrix'},
                           cbuffer=('CasterRegs', CASTER_VERTEX_BINDING)) + CASTER_VERTEX
    build('LocalShadowVS', vertex, 'vert', 'Caster')
    build('LocalShadowArenaVS', vertex.replace(CASTER_VERTEX, CASTER_ARENA_VERTEX), 'vert', 'Caster')

    accessors = [f'inline WorldLightingShader {name[0].lower() + name[1:]}() '
                 f'{{ return {{wl_{name}_spv, sizeof wl_{name}_spv}}; }}' for name, _ in outputs]
    enums = []
    for table, bindings in tables.items():
        enums.append(f'namespace {table[0].lower() + table[1:]} {{ enum : unsigned {{ '
                     + ', '.join(f'{n} = {b}' for n, b in bindings.items()) + ' }; }')
    (generated / 'world_lighting.h').write_text('\n'.join([
        '#pragma once', '#include <cstddef>', '#include <cstdint>',
        *(f'#include "wl_{name}.h"' for name, _ in outputs),
        'namespace nlvk {',
        '// D3D9 screen-lighting entries. Samplers: set 0, one binding table per pass (the enums below); constants: ',
        f'// binding 16 (D3D9 rows); LocalShadowVS reads its face matrix from its own vertex buffer, binding {CASTER_VERTEX_BINDING}.',
        'struct WorldLightingShader { const uint32_t* code; std::size_t bytes; };',
        f'inline constexpr unsigned kCasterVertexBinding = {CASTER_VERTEX_BINDING};',
        'namespace worldlighting {', *enums, '}',
        *accessors, '}', '',
    ]), encoding='utf-8')


def compile_probe_first_hit(tool, generated):
    """The optional GI ray query. It needs SPIR-V 1.4 or later, so keep this shader's target at Vulkan 1.2 or newer."""
    _submit_shader(
        _run_glslang,
        [str(tool), '-V', '--target-env', 'vulkan1.2', '--spirv-val', '--vn', 'probe_first_hit_comp_spv',
         '-o', str(generated / 'probe_first_hit_comp.h'), str(northlight_paths.SRC / 'vklayer/probe_first_hit.comp')],
        'probe_first_hit.comp',
    )


def compile_gpu_probe_solve(tool, generated):
    """The optional GI ray query. It needs SPIR-V 1.4 or later, so keep this shader's target at Vulkan 1.2 or newer."""
    _submit_shader(
        _run_glslang,
        [str(tool), '-V', '--target-env', 'vulkan1.2', '--spirv-val', '--vn', 'gpu_probe_solve_comp_spv',
         '-o', str(generated / 'gpu_probe_solve_comp.h'), str(northlight_paths.SRC / 'vklayer/gpu_probe_solve.comp')],
        'gpu_probe_solve.comp',
    )


def compile_aurora(tool, generated):
    """Keep the built-in Aurora transfer on the verified stock combiner ABI."""
    patch = Path(__file__).resolve().parent / 'integrations/wowdecomp/northlight-x64.patch'
    path = 'Engine/Source/Gx/CGxDeviceVulkan/Shaders/Aurora.frag'
    body = patch.read_text(encoding='utf-8').split(f'+++ b/{path}\n', 1)[1]
    hunk = body.split('\ndiff --git ', 1)[0].splitlines()
    if not hunk[0].startswith('@@') or any(not line.startswith('+') for line in hunk[1:]):
        raise SystemExit('Aurora.frag: expected a complete native shader addition')
    source = '\n'.join(line[1:] for line in hunk[1:]) + '\n'
    source, changed = re.subn(
        r'layout\(std140, set = 1, binding = 0\) uniform Regs \{.*?\} regs;',
        (northlight_paths.SRC / 'vklayer/aurora_bindings.glsl').read_text(encoding='utf-8'),
        source, flags=re.DOTALL,
    )
    if changed != 1:
        raise SystemExit('Aurora.frag: expected the native register declaration')
    adapters = (
        ('#version 450', '#version 450\n#extension GL_EXT_nonuniform_qualifier : require'),
        ('vec4 light = texture(ribbon, lightUv.xy);',
         'uint material = auroraMaterial();\n'
         '#ifdef AURORA_REPAIRED_MASK\n'
         '    if (material != 7u) discard;\n'
         '#if !defined(AURORA_ANGULAR_LINEAR) && !defined(AURORA_HDR_EXCESS)\n'
         '    gl_FragDepth = 0.995;\n'
         '#endif\n'
         '#endif\n'
         '    vec4 light = sampleRibbon(0u, lightUv.xy, ribbon);'),
        ('texture(mask, maskUv.xy)', 'sampleAuroraMask(maskUv.xy, mask, material)'),
        ('if (regs.misc.x > 0.0 && alpha < regs.misc.x) discard;',
         'float alphaRef = nativePixelRow(16u).x;\n    if (alphaRef > 0.0 && alpha < alphaRef) discard;'),
        ('regs.p[2].rgb', 'nativePixelRow(2u).rgb'),
        ('vec4 style = regs.p[12];',
         '#if defined(AURORA_ANGULAR_LINEAR) || defined(AURORA_HDR_EXCESS)\n'
         '    if (material == 0u) discard;\n'
         '#else\n'
         '    if (material == 0u) { colour = vec4(native, alpha); return; }\n'
         '#endif\n'
         '    vec4 style = transfer.style;'),
        ('colour = vec4(encodeSrgb(radiance), clamp(alpha, 0.0, 1.0));',
         '#ifdef AURORA_ANGULAR_LINEAR\n'
         '    float outAlpha = clamp(alpha, 0.0, 1.0);\n'
         '    colour = vec4(radiance * outAlpha, outAlpha);\n'
         '#else\n'
         '    colour = vec4(encodeSrgb(radiance), clamp(alpha, 0.0, 1.0));\n'
         '#endif'),
    )
    for before, after in adapters:
        if source.count(before) != 1:
            raise SystemExit(f'Aurora.frag: native shader changed around {before}')
        source = source.replace(before, after)
    source, removed = re.subn(r'    if \(regs\.p\[13\]\.y > 0\.5\) \{.*?\n    \}\n', '', source, flags=re.DOTALL)
    if removed != 1:
        raise SystemExit('Aurora.frag: expected the native HDR branch')
    # The native game already blended the styled SDR ribbon. Capture only
    # the missing linear light, with the original ONE or SRC_ALPHA factor.
    source = source.replace('    vec3 radiance = baseline + twilight;', """    vec3 radiance = baseline + twilight;
#ifdef AURORA_HDR_EXCESS
    float gain = float(transfer.slots[6].w >> 16) / 4096.0;
    vec3 emitted = hdrAuroraRadiance(native, decodeSrgb(native), style.a, gain);
    colour = vec4(hdrAuroraExcess(emitted + twilight, radiance), clamp(alpha, 0.0, 1.0));
    return;
#endif""")
    path = generated / 'AuroraStock.frag'
    path.write_text(source, encoding='utf-8')
    for name, options in (
        ('AuroraStock', []),
        ('AuroraScreen', ['-DAURORA_HDR_EXCESS=1']),
        ('AuroraScreenRepaired', ['-DAURORA_REPAIRED_MASK=1', '-DAURORA_HDR_EXCESS=1']),
        ('AuroraRepaired', ['-DAURORA_REPAIRED_MASK=1']),
        ('AuroraAngularStock', ['-DAURORA_ANGULAR_LINEAR=1']),
        ('AuroraAngularRepaired', ['-DAURORA_REPAIRED_MASK=1', '-DAURORA_ANGULAR_LINEAR=1']),
    ):
        _submit_shader(
            _run_glslang,
            [str(tool), '-V', '--target-env', 'vulkan1.2', '--spirv-val', *options,
             '-I' + str(northlight_paths.SHADERS), '-I' + str(northlight_paths.SRC / 'vklayer'),
             '--vn', f'{name}_frag_spv', '-o', str(generated / f'{name}_frag.h'), str(path)],
            name,
        )
    geom = northlight_paths.SRC / 'vklayer/aurora_angular.geom'
    _submit_shader(
        _run_glslang,
        [str(tool), '-V', '--target-env', 'vulkan1.2', '--spirv-val',
         '--vn', 'aurora_angular_geom_spv', '-o', str(generated / 'aurora_angular_geom.h'), str(geom)],
        'aurora_angular.geom',
    )


def compile_sky_clouds(tool, generated):
    """Use the D3D11 sky-cloud pass with Vulkan pixel centres and coverage masks."""
    geometry = (northlight_paths.SHADERS / 'world_effects_geometry.hlsl').read_text(encoding='utf-8')
    begin = geometry.index('float moonCloudTransmission(')
    end = geometry.index('float waterDistance(', begin)
    cloud = geometry[begin:end]
    registers = ('MoonCloudLayer', 'MoonCloudDirection', 'MoonCloudSkyLight', 'ClockMoonDisc', 'SkyCloudSunDirection')
    block = [f'float4 {name} : packoffset(c{slot});' for name, slot in zip(registers, (160, 161, 162, 163, 165))
             if f'{name} : register(c{slot});' in geometry]
    if len(block) != len(registers):
        raise SystemExit('world_effects_geometry.hlsl: sky-cloud constant layout changed')
    depth_test = 'clip(tex2D(Depth,uv).r-1);'
    if cloud.count(depth_test) != 1:
        raise SystemExit('world_effects_geometry.hlsl: sky-cloud depth gate changed')
    cloud = cloud.replace(depth_test, depth_test + '''
    if (tex2D(WaterCoverage,uv).r>0 || any(tex2D(EffectCoverage,uv)>0)) discard;''')
    adapter = '''
[[vk::binding(1, 0)]] sampler2D Depth;
[[vk::binding(2, 0)]] sampler2D SurfaceMoonCloudAtlas;
[[vk::binding(3, 0)]] sampler2D WaterCoverage;
[[vk::binding(4, 0)]] sampler2D EffectCoverage;
[[vk::binding(5, 0)]] sampler2D ClockMoonArt;
[[vk::binding(6, 0)]] sampler2D MoonNativeSky;
[[vk::binding(16, 0)]] cbuffer Regs {
    float4 Projection : packoffset(c1);
    row_major float4x4 InverseView : packoffset(c3);
    float4 SunDirection : packoffset(c16);
''' + '\n'.join(block) + '''
};
float3 viewPositionDistance(float2 uv,float z) {
    return float3((uv*float2(2,-2)+float2(-1,1))/Projection.xy,Projection.z)*z;
}
'''
    compile_hlsl_fragment(tool, generated, 'sky_clouds', adapter + cloud, 'WorldMoonCloudSky', 'float4')
    volume = (northlight_paths.SRC / 'vklayer/sky_cloud_volume.hlsl').read_text(encoding='utf-8')
    density = (northlight_paths.SRC / 'sky/native_cloud_density.hlsli').read_text(encoding='utf-8')
    include = '#include "native_cloud_density.hlsli"'
    if volume.count(include) != 1:
        raise SystemExit('sky_cloud_volume.hlsl: expected the shared cloud density')
    volume = volume.replace(include, density, 1)
    compile_hlsl_fragment(tool, generated, 'sky_cloud_volume', volume, 'LayerSkyCloudVolume', 'float4')
    compile_hlsl_fragment(tool, generated, 'sky_cloud_light', volume, 'LayerSkyCloudLight', 'float4')


def compile_tideglass_fragment(tool, generated, source, shader, stage="frag", defines=()):
    _submit_shader(
        _run_glslang,
        [str(tool), '-D', '-V', '-S', stage, '-e', 'main', '--hlsl-dx9-compatible',
         '--target-env', 'vulkan1.2', '-Os', '--spirv-val', *(d if d.startswith('-D') else f'-D{d}' for d in defines), '--vn', shader + '_spv',
         '-o', str(generated / (shader + '.h')), str(source)],
        shader,
    )


def compile_tideglass(tool, generated):
    from shaders.d3d11_shader_sources import materialize

    source = northlight_paths.REPO / 'tideglass' / 'shaders'
    magma_bakes = ('cells', 'slope', 'noise', 'foam', 'flow')
    inputs = ('caustic_bounce.hlsli', 'underwater_ps.hlsl', 'underwater_shared_ps.hlsl', 'underwater_scenery_ps.hlsl', 'slime_underwater_scenery_ps.hlsl',
              'underwater_foam_ps.hlsl', 'underwater_surface.hlsli', 'water_common.hlsli', 'water_palette.hlsli',
              'common.hlsli', 'water_registers.hlsli', 'reflection_common.hlsli', 'rain_rings.hlsli',
              'water_ps.hlsl', 'water_lamps_ps.hlsl', 'fxaa_ps.hlsl', 'water_foam.hlsli', 'crest_light.hlsli', 'liquid_geometry.hlsli', 'reflection_lookup.hlsli',
              'reflection_visibility.hlsli', 'ripple_ps.hlsl', 'contact_ps.hlsl', 'contact_spread_ps.hlsl', 'slime_fade.hlsli',
              'lava_halo_ps.hlsl', 'lava_ps.hlsl', 'lava_glow_ps.hlsl', 'lava.hlsli', 'lava_bake.hlsli', 'puddle_ps.hlsl',
              'sky_memory_ps.hlsl', 'sky_memory_extend_ps.hlsl')
    inputs += tuple(f'lava_bake_{material}_ps.hlsl' for material in magma_bakes)
    water = generated / 'tideglass'
    materialize((source / name for name in inputs), water)
    (water / 'tideglass_shore_swash.hlsli').write_bytes(
        (northlight_paths.SRC / 'water' / 'tideglass_shore_swash.hlsli').read_bytes())
    for name in inputs:
        path = water / name
        data = path.read_text(encoding='utf-8').replace('cbuffer NorthlightRegisters : register(b0)',
                                                       '[[vk::binding(16, 0)]] cbuffer NorthlightRegisters')
        data = re.sub(r'sampler2D (\w+)\s*:\s*register\(s(\d+)\);', r'[[vk::binding(\2, 0)]] sampler2D \1;', data)
        data = data.replace(' : COLOR0', ' : SV_Target0').replace(' : COLOR1', ' : SV_Target1')
        if name == 'water_common.hlsli':
            point = 'return tex2Dlod(sBoatPaths, float4((n + 0.5) / kBoatTrailPoints, (b + 0.5) / 4.0, 0.0, 0.0));'
            if data.count(point) != 1:
                raise SystemExit('Tideglass: ship wake path input changed')
            data = data.replace(point, 'return nlRegisters[112 + b * kBoatTrailPoints + n];')
            shore_foam_end = '        flow = FoamAxis(float2(-waves.toShore.y, waves.toShore.x)) * density;\n    }\n}\n#endif\n'
            if data.count(shore_foam_end) != 1:
                raise SystemExit('Tideglass: ShoreFoam anchor changed')
            data = data.replace(shore_foam_end, shore_foam_end + '''
#if defined(NORTHLIGHT_VKLAYER_SHORE_EDGE) && !defined(DEFERRED_SLIME)
#include "tideglass_shore_swash.hlsli"
#endif
''')
        if name == 'underwater_surface.hlsli':
            native_level = 'float4 level = tex2Dlod(sWaterLevel, float4(0.5, 0.5, 0, 0));'
            if data.count(native_level) != 1:
                raise SystemExit('Tideglass: underwater surface height input changed')
            data = data.replace(native_level, 'float4 level = float4(cUnderwaterNativePlane.y, 1, 0, 0);')
        if name == 'underwater_ps.hlsl':
            # The layer's own addition: D3D9 has no rain rings on the surface seen from below.
            slope = '-ShoreWaveSlope(hit.xy, hit.z, footprint) - wake.xy'
            if data.count(slope) != 1:
                raise SystemExit('Tideglass: underside slope changed')
            data = data.replace(slope, slope + ' - RainRings(hit, nlRegisters[32].z, distance, nlRegisters[32].w)')
            for text, count, replacement in (
                    ('float3 WithCaustics(float2 pixel,', 1, '''[[vk::binding(14, 0)]] sampler2D sCausticVisibility;
float3 WithCaustics(float2 pixel,'''),
                    ('    float reaches = CausticFacing(pixel);', 1, '''    float reaches = CausticFacing(pixel);
    if (nlRegisters[57].y > .5)
        reaches *= tex2Dlod(sCausticVisibility, float4((pixel + .5) * cTexelGrid.xy, 0, 0)).r;''')):
                if data.count(text) != count:
                    raise SystemExit('Tideglass: caustics seen from below changed')
                data = data.replace(text, replacement)
        if name == 'puddle_ps.hlsl':
            raw_depth = '    float rawDepth = SampleRawDepth(sDepth, pixel);'
            include_common = '#include "water_common.hlsli"'
            puddle_world = '    float distance = length(view);'
            puddle_refl = '            float3 scene = tex2Dlod(sSceneBefore, float4((at + .5) * cTexelGrid.xy, 0, 0)).rgb;'
            puddle_bent = ('    float3 under = tex2Dlod(sSceneBefore, float4((clamp(bent, cViewportPx.xy, cViewportPx.xy + cViewportPx.zw - 1.0) +\n'
                           '                                                   0.5) * cTexelGrid.xy, 0, 0)).rgb * (1.0 - kUnderPuddleDarkening);')
            for anchor, what in ((raw_depth, 'pixel input'), (include_common, 'common include'),
                                 (puddle_world, 'world position'), (puddle_refl, 'reflection sample'),
                                 (puddle_bent, 'refraction sample')):
                if data.count(anchor) != 1:
                    raise SystemExit(f'Tideglass: puddle {what} changed')
            data = '''[[vk::binding(12, 0)]] sampler2D standaloneTerrainCoverage;
[[vk::binding(13, 0)]] sampler2D standaloneActorCoverage;
[[vk::binding(14, 0)]] sampler2D standaloneLiquidCoverage;
[[vk::binding(15, 0)]] sampler2D standaloneEffectCoverage;
''' + data.replace(include_common, include_common + '''
#ifdef NORTHLIGHT_VKLAYER_SHORE_EDGE
bool ShoreContributesAtWorld(float4 covered, float3 world, float distance, float uncovered)
{
    if (nlRegisters[57].z <= 0.5 || uncovered <= 0.0 || distance >= kShoreSwashFadeEnd)
        return false;
    if (tex2Dlod(standaloneTerrainCoverage, covered).r >= 0.5)
        return false;
    ShoreSwashState swash;
    if (!ReadShoreSwash(world.xy, world.z, swash))
        return false;
    float heightAbove = world.z - swash.waterHeight;
    if (heightAbove < -0.02 || heightAbove > kShoreSwashMaxWetHeight)
        return false;
    float3 terrainNormal;
    float weight = ShoreSurfaceWeight(world, swash.distanceFade, terrainNormal);
    if (weight <= 0.0)
        return false;
    return swash.wetMemory * weight > 1.0e-4 ||
           swash.coverage * weight > 1.0e-4 ||
           swash.swashFoamLip * weight > 1.0e-4;
}

bool ShoreContributesAtPixel(float2 px)
{
    if (nlRegisters[57].z <= 0.5)
        return false;
    float4 covered = float4((px + 0.5) * cTexelGrid.xy, 0.0, 0.0);
    float4 effect = tex2Dlod(standaloneEffectCoverage, covered);
    float uncovered = 1.0 - saturate(max(max(effect.r, effect.g), max(effect.b, effect.a)));
    if (tex2Dlod(standaloneActorCoverage, covered).r < 0.5 ||
        tex2Dlod(standaloneLiquidCoverage, covered).r > 0.0 ||
        uncovered <= 0.0)
        return false;
    float raw = SampleRawDepth(sDepth, px);
    if (IsTrueSky(raw) || BeyondFarClip(raw))
        return false;
    float3 view = ViewPosition(px, ViewZ(raw));
    return ShoreContributesAtWorld(covered, WorldPosition(view), length(view), uncovered);
}
#endif
''').replace(raw_depth, '''    const float4 covered = float4((pixel + .5) * cTexelGrid.xy, 0, 0);
    const float4 effect = tex2Dlod(standaloneEffectCoverage, covered);
    // Rain streaks are in this mask too, so a see-through effect only fades the puddle behind it.
    const float uncovered = 1 - saturate(max(max(effect.r, effect.g), max(effect.b, effect.a)));
    if (tex2Dlod(standaloneActorCoverage, covered).r < .5 || tex2Dlod(standaloneLiquidCoverage, covered).r > 0 ||
        uncovered <= 0) discard;
''' + raw_depth).replace(puddle_world, puddle_world + '''
#ifdef NORTHLIGHT_VKLAYER_SHORE_EDGE
    if (ShoreContributesAtWorld(covered, world, distance, uncovered))
        discard;
#endif''').replace(puddle_refl, '''\
#ifdef NORTHLIGHT_VKLAYER_SHORE_EDGE
            if (ShoreContributesAtPixel(at)) return sky;
#endif
''' + puddle_refl).replace(puddle_bent, '''    float2 bentPx = clamp(bent, cViewportPx.xy, cViewportPx.xy + cViewportPx.zw - 1.0);
#ifdef NORTHLIGHT_VKLAYER_SHORE_EDGE
    if (ShoreContributesAtPixel(floor(bentPx)))
        bentPx = pixel;
#endif
    float3 under = tex2Dlod(sSceneBefore, float4((bentPx + 0.5) * cTexelGrid.xy, 0, 0)).rgb * (1.0 - kUnderPuddleDarkening);''')
            for ground in ('color', 'lerp(color, wet, saturate(puddle))'):
                painted = f'return float4({ground}, 1);'
                if data.count(painted) != 1:
                    raise SystemExit('Tideglass: puddle output changed')
                data = data.replace(painted, f'return float4(lerp(scene, {ground}, uncovered), 1);')
        path.write_text(data, encoding='utf-8')
    for shader in ('underwater', 'underwater_shared', 'underwater_scenery', 'slime_underwater_scenery', 'underwater_foam'):
        compile_tideglass_fragment(tool, generated, water / (shader + '_ps.hlsl'), 'tideglass_' + shader)
    compile_tideglass_fragment(tool, generated, water / 'ripple_ps.hlsl', 'tideglass_ripple_step')
    compile_tideglass_fragment(tool, generated, water / 'contact_ps.hlsl', 'tideglass_contact_marks')
    compile_tideglass_fragment(tool, generated, water / 'contact_spread_ps.hlsl', 'tideglass_contact_spread')
    compile_tideglass_fragment(tool, generated, water / 'puddle_ps.hlsl', 'tideglass_puddle',
                               defines=('-DNORTHLIGHT_VKLAYER_SHORE_EDGE=1',))
    compile_tideglass_fragment(tool, generated, water / 'sky_memory_ps.hlsl', 'tideglass_sky_memory')
    compile_tideglass_fragment(tool, generated, water / 'sky_memory_extend_ps.hlsl', 'tideglass_sky_extend')
    for stage in ('vert', 'frag'):
        name = 'tideglass_splash_' + stage
        path = water / (name + '.hlsl')
        path.write_bytes((northlight_paths.SRC / 'vklayer' / path.name).read_bytes())
        compile_tideglass_fragment(tool, generated, path, name, stage)

    magma_halo = water / 'tideglass_magma_halo.hlsl'
    magma_halo.write_text('''#define main tideglassMagmaHalo
#include "lava_halo_ps.hlsl"
#undef main
float4 main(float4 raster : SV_Position) : SV_Target0
{
    return tideglassMagmaHalo(raster.xy - 0.5).geometry;
}
''', encoding='utf-8')
    compile_tideglass_fragment(tool, generated, magma_halo, 'tideglass_magma_halo')
    fel_halo = water / 'tideglass_magma_halo_fel.hlsl'
    fel_halo.write_text('''#define main tideglassMagmaHalo
#include "lava_halo_ps.hlsl"
#undef main
struct FelHalo
{
    float4 geometry : SV_Target0;
    float4 colours : SV_Target1;
};
FelHalo main(float4 raster : SV_Position)
{
    const HaloOutput halo = tideglassMagmaHalo(raster.xy - 0.5);
    FelHalo result;
    result.geometry = halo.geometry;
    result.colours = halo.colours;
    return result;
}
''', encoding='utf-8')
    compile_tideglass_fragment(tool, generated, fel_halo, 'tideglass_magma_halo_fel')

    for material in magma_bakes:
        compile_tideglass_fragment(tool, generated, water / f'lava_bake_{material}_ps.hlsl', f'tideglass_magma_{material}')
    magma_shade = water / 'tideglass_magma_shade.hlsl'
    magma_shade.write_text('''#define main tideglassMagmaPixel
#include "lava_ps.hlsl"
#undef main
float4 main(float4 raster : SV_Position) : SV_Target0
{
    const float2 typed = tex2Dlod(sDepth, float4(raster.xy * cTexelGrid.xy, 0, 0)).rg;
    if (typed.y != 3.0) discard;
    return Shade(raster.xy - 0.5, abs(typed.x), typed.x < 0.0 ? 1.0 : 0.0).color;
}
''', encoding='utf-8')
    compile_tideglass_fragment(tool, generated, magma_shade, 'tideglass_magma_shade')

    magma_glow = water / 'tideglass_magma_glow.hlsl'
    magma_glow.write_text('''#define main tideglassMagmaGlow
#include "lava_glow_ps.hlsl"
#undef main
[[vk::binding(6, 0)]] sampler2D standaloneWaterReceiver;
[[vk::binding(15, 0)]] sampler2D standaloneEffectCoverage;
float4 main(float4 raster : SV_Position) : SV_Target0
{
    const float2 uv = raster.xy * cTexelGrid.xy;
    const float2 typed = tex2Dlod(sDepth, float4(uv, 0, 0)).rg;
    const float depth = tex2Dlod(sOpaqueDepth, float4(uv, 0, 0)).r;
    if (typed.y != 0.0 || depth <= 0.0 || BeyondFarClip(depth) ||
        tex2Dlod(standaloneWaterReceiver, float4(uv, 0, 0)).r < .5) discard;
    const float4 effect = tex2Dlod(standaloneEffectCoverage, float4(uv, 0, 0));
    const float uncovered = 1 - saturate(max(max(effect.r, effect.g), max(effect.b, effect.a)));
    if (uncovered <= 0) discard;
    return float4(lerp(tex2Dlod(sLavaScene, float4(uv, 0, 0)).rgb, tideglassMagmaGlow(raster.xy - 0.5).rgb, uncovered), 1);
}
''', encoding='utf-8')
    compile_tideglass_fragment(tool, generated, magma_glow, 'tideglass_magma_glow')

    for field in ('detail', 'slopes'):
        shader = 'tideglass_surface_' + field
        wrapper = water / (shader + '.hlsl')
        wrapper.write_text(f'''#define SURFACE_DETAIL_PASS 1
#define main shadeSurfaceDetail
#include "water_ps.hlsl"
#undef main
float4 main(float4 raster : SV_Position) : SV_Target0
{{
    return shadeSurfaceDetail(raster.xy - 0.5).{field};
}}
''', encoding='utf-8')
        compile_tideglass_fragment(tool, generated, wrapper, shader)

    composite = (water / 'water_ps.hlsl').read_text(encoding='utf-8')
    entry = 'float2 pixel = nlRaster.xy - 0.5;\n#endif\n\n    float surfaceDepth = SampleRawDepth(sDepth, pixel);'
    if entry not in composite:
        raise SystemExit('Tideglass: stock surface pixel input changed')
    # All sixteen sampler slots are in use. The green component of sDepth
    # protects the destination pixel while neighbouring rays still see its depth.
    before, after = composite.rsplit(entry, 1)
    shared_entry = entry
    entry = entry.replace('\n    float surfaceDepth',
        '\n    if (tex2Dlod(sDepth, float4((pixel + .5) * cTexelGrid.xy, 0, 0)).g > .5) discard;\n    float surfaceDepth')
    hit_state = '    float state = hit.r;'
    if before.count(hit_state) != 1:
        raise SystemExit('Tideglass: reflection diagnostics input changed')
    before = before.replace(hit_state, hit_state + '''
    if (cReflectionGrid.w > 5.5) {
        colour = state == 6.0 ? float4(1, 0, 1, 1) : state == 4.0 ? float4(0, 0.7, 0.7, 1) :
            state >= 2.5 ? float4(0, 0.7, 0, 1) : float4(1, 1, 0, 1);
        return true;
    }''')
    # Depth is read per texel but colour is filtered, so a tap beside something in front of the water would mix it in.
    refracted_tap = 'colour = tex2Dlod(sSceneBefore, float4((bent + 0.5) * cTexelGrid.xy, 0, 0)).rgb;'
    blurred_tap = 'tapColour = tex2Dlod(sSceneBefore, float4((tap + 0.5) * cTexelGrid.xy, 0, 0)).rgb;'
    blur = 'float3 BlurredBottom('
    if any(before.count(text) != 1 for text in (refracted_tap, blurred_tap, blur)):
        raise SystemExit('Tideglass: refraction taps changed')
    before = before.replace(refracted_tap, refracted_tap.replace('bent + 0.5', 'UnmixedTap(bent, surfaceDepth) + 0.5'))
    before = before.replace(blurred_tap, blurred_tap.replace('tap + 0.5', 'UnmixedTap(tap, surfaceDepth) + 0.5'))
    before = before.replace(blur, '''float2 UnmixedTap(float2 tap, float surfaceDepth)
{
    float nearest = 1.0e4;
    [unroll] for (int i = 0; i < 4; ++i)
    {
        float depth = SampleRawDepth(sOpaqueDepth, floor(tap) + float2(i % 2, i / 2));
        nearest = min(nearest, BeyondFarClip(depth) ? 1.0e4 : ViewZ(depth));
    }
    return nearest > ViewZ(surfaceDepth) + kRefractionEase ? tap : floor(tap + 0.5);
}

''' + blur)
    # The surface is painted before this frame's shadow maps exist. With row 57.y set, the light the waves
    # gather goes to a third target instead, and tideglass_caustics.hlsl adds it where the sun reaches.
    seen = 'SeenThrough(refracted*sceneExposure, world, toCamera, bentThickness, distance, stock, light)'
    surface = before + entry + after
    for text, replacement in (
            ('static float4 diffuseWater = 0;\n', '''\
#if defined(NORTHLIGHT_VKLAYER_SHORE_EDGE) && !defined(DEFERRED_SLIME)
struct WetShoreResult
{
    float weight;
    float shown;
    float foamLip;
    float3 wetBase;
};

WetShoreResult EvaluateWetShore(float2 pixel, float2 uv, float thickness, float stockShown, float3 unbentScene)
{
    WetShoreResult r;
    r.weight = 0.0;
    r.shown = stockShown;
    r.foamLip = 0.0;
    r.wetBase = unbentScene;
    if (nlRegisters[57].z <= 0.5)
        return r;
    float raw = SampleRawDepth(sOpaqueDepth, pixel);
    if (BeyondFarClip(raw) || raw >= kSkyDepth)
        return r;
    // Free Vulkan composite bindings: slot 14 = opaque actor mask, slot 15 = opaque terrain mask (0.0 on hit, 1.0 clear).
    if (tex2Dlod(sUnderwaterScene, float4(uv, 0.0, 0.0)).r < 0.5)
        return r;
    if (tex2Dlod(sUnderwaterThickness, float4(uv, 0.0, 0.0)).r >= 0.5)
        return r;
    float3 met = WorldPosition(ViewPosition(pixel, ViewZ(raw)));
    float2 mapUv = RippleUv(met.xy);
    float4 map = InsideRippleArea(mapUv) ? tex2Dlod(sSeabed, float4(mapUv, 0.0, 0.0)) : 0.0;
    if (map.g <= 0.5 || met.z - map.r > kOnGround)
        return r;
    ShoreSwashState swash;
    if (!ReadShoreSwash(met.xy, met.z, swash))
        return r;
    float3 terrainNormal;
    float weight = ShoreSurfaceWeight(met, swash.distanceFade, terrainNormal);
    if (weight <= 0.0)
        return r;
    r.weight = weight;
    r.shown = lerp(stockShown, swash.coverage, weight);
    r.foamLip = swash.swashFoamLip * weight;
    r.wetBase = ShoreWetSandColor(unbentScene, met, terrainNormal, swash.wetMemory, raw);
    return r;
}
#endif

static float4 diffuseWater = 0;
static float4 causticWater = 0;
'''),
            ('    float3 refracted = Refracted(pixel, world, normal, thickness, surfaceDepth, bentThickness);\n',
             '''    float3 refracted = Refracted(pixel, world, normal, thickness, surfaceDepth, bentThickness);
    float3 gathered = 0;
#if defined(NORTHLIGHT_VKLAYER_SHORE_EDGE) && !defined(DEFERRED_SLIME)
    float3 shoreUnbent = tex2Dlod(sSceneBefore, float4(uv, 0.0, 0.0)).rgb;
    WetShoreResult shoreEdge = EvaluateWetShore(pixel, uv, thickness, LiquidShown(pixel, thickness), shoreUnbent);
#endif
'''),
            ('        refracted = WithCaustics(refracted, world, toCamera, bentThickness, thickness, pixel);\n', '''    {
        gathered = (WithCaustics(refracted, world, toCamera, bentThickness, thickness, pixel) - refracted);
        if (nlRegisters[57].y < .5)
        {
            refracted += gathered;
            gathered = 0;
        }
    }
'''),
            (f'    float3 underwater = {seen};\n', f'''    float3 underwater = {seen};
    float3 gatheredSeen = {seen.replace('refracted*', '(refracted + gathered)*')} - underwater;
'''),
            ('    // Resolve the shore fade before the filtered loops to stay within the SM3 register limit.\n    float shown = LiquidShown(pixel, thickness);\n', '''\
#if defined(NORTHLIGHT_VKLAYER_SHORE_EDGE) && !defined(DEFERRED_SLIME)
    float shown = shoreEdge.shown;
#else
    float shown = LiquidShown(pixel, thickness);
#endif
'''),
            ('    diffuseWater = float4(lerp(refracted, underwater * through, shown), 1);\n',
             '''\
#if defined(NORTHLIGHT_VKLAYER_SHORE_EDGE) && !defined(DEFERRED_SLIME)
    float3 shoreBase = lerp(refracted, shoreEdge.wetBase, shoreEdge.weight);
    float3 shoreLipLit = lerp(FoamLight(directVisibility) * foamColour, cFogColor.rgb, GameFog(surfaceDepth));
    diffuseWater = float4(lerp(shoreBase, underwater * through, shown) * (1.0 - shoreEdge.foamLip), 1);
    float beyond = openWater>.5 && cSkyLayout.x<1.5 && cGameFog.x<.5 ? DistanceFade(distance) : 0;
    causticWater = float4(lerp(gathered * (1.0 - shoreEdge.weight), gatheredSeen * (through * (1 - beyond)), shown) * (1.0 - shoreEdge.foamLip), distance + bentThickness);
#else
    diffuseWater = float4(lerp(refracted, underwater * through, shown), 1);
    float beyond = openWater>.5 && cSkyLayout.x<1.5 && cGameFog.x<.5 ? DistanceFade(distance) : 0;
    causticWater = float4(lerp(gathered, gatheredSeen * (through * (1 - beyond)), shown), distance + bentThickness);
#endif
'''),
            ('    float4 shaded = float4(lerp(refracted, color, shown), 1.0);\n', '''\
#if defined(NORTHLIGHT_VKLAYER_SHORE_EDGE) && !defined(DEFERRED_SLIME)
    float4 shaded = float4(lerp(lerp(shoreBase, color, shown), shoreLipLit, shoreEdge.foamLip), 1.0);
#else
    float4 shaded = float4(lerp(refracted, color, shown), 1.0);
#endif
'''),
            ('float4 diffuse : SV_Target1; };', 'float4 diffuse : SV_Target1; float4 caustics : SV_Target2; };'),
            ('    result.diffuse = diffuseWater;\n', '    result.diffuse = diffuseWater;\n    result.caustics = causticWater;\n')):
        if surface.count(text) != 1:
            raise SystemExit(f'Tideglass: surface caustics changed ({text!r}, count={surface.count(text)})')
        surface = surface.replace(text, replacement)
    for shader, variant in (('tideglass_surface_composite', ''),
                            ('tideglass_surface_composite_fine', '#define FINE_HIGHLIGHTS 1\n')):
        wrapper = water / (shader + '.hlsl')
        wrapper.write_text(variant + surface, encoding='utf-8')
        compile_tideglass_fragment(tool, generated, wrapper, shader, defines=('-DNORTHLIGHT_VKLAYER_SHORE_EDGE=1',))
    for shader, variant in (('tideglass_slime_composite', ''),
                            ('tideglass_slime_composite_fine', '#define FINE_HIGHLIGHTS 1\n')):
        wrapper = water / (shader + '.hlsl')
        wrapper.write_text('#define DEFERRED_SLIME 1\n#define SLIME_SURFACE_SHELTER 1\n#define main tideglassSharedSurface\n' +
                           variant + before + shared_entry + after + '''
#undef main
float4 main(float4 raster : SV_Position) : SV_Target0
{
    const float2 pixel = raster.xy - 0.5;
    const float2 surface = tex2Dlod(sDepth, float4(raster.xy * cTexelGrid.xy, 0, 0)).rg;
    const float thickness = WaterThickness(pixel, surface.r);
    if (surface.g > .5 || thickness <= 0.0) discard;
    return ShadeLiquid(pixel, surface.r, thickness);
}
''', encoding='utf-8')
        compile_tideglass_fragment(tool, generated, wrapper, shader)

    lamp_glints = water / 'tideglass_lamp_glints.hlsl'
    lamp_glints.write_text('''#define main tideglassLampGlints
#include "water_lamps_ps.hlsl"
#undef main
float4 main(float4 raster : SV_Position) : SV_Target0
{
    if (tex2Dlod(sDepth, float4(raster.xy * cTexelGrid.xy, 0, 0)).g > .5) discard;
    return tideglassLampGlints(raster.xy - 0.5);
}
''', encoding='utf-8')
    compile_tideglass_fragment(tool, generated, lamp_glints, 'tideglass_lamp_glints')

    surface_fxaa = water / 'tideglass_surface_fxaa.hlsl'
    surface_fxaa.write_text('''#define main tideglassFxaa
#include "fxaa_ps.hlsl"
#undef main
float4 main(float4 raster : SV_Position) : SV_Target0
{
    const float2 surface = tex2Dlod(sDepth, float4(raster.xy * cTexelGrid.xy, 0, 0)).rg;
    if (surface.r >= 1.0 || surface.g > .5) discard;
    return tideglassFxaa(raster.xy - 0.5);
}
''', encoding='utf-8')
    compile_tideglass_fragment(tool, generated, surface_fxaa, 'tideglass_surface_fxaa')

    # The trace and its resolves must agree on the pixel each reduced ray starts from.
    cell = (source / 'reflection_resolve.hlsli').read_text(encoding='utf-8')
    for text, replacement in (('#define main ResolveNativePixel\n#include "water_ps.hlsl"\n#undef main\n', ''),
                              ('float4 cResolvePixel : register(c79);', 'static const float4 cResolvePixel = nlRegisters[79];'),
                              ('ReflectionOutput main(float2 pixel : VPOS)', 'float2 ReflectionSourcePixel(float2 pixel)'),
                              ('return ResolveNativePixel(samplePixel);', 'return samplePixel;')):
        if cell.count(text) != 1:
            raise SystemExit('Tideglass: reduced reflection pixel changed')
        cell = cell.replace(text, replacement)
    (water / 'tideglass_reflection_cell.hlsli').write_text(cell, encoding='utf-8')

    for path in (northlight_paths.SRC / 'vklayer' / 'tideglass_receiver_plane.hlsl',
                 northlight_paths.SRC / 'vklayer' / 'tideglass_reflection.hlsl',
                 northlight_paths.SRC / 'vklayer' / 'tideglass_cloud_rays.hlsl',
                 northlight_paths.SRC / 'vklayer' / 'tideglass_cloud_reach.hlsli',
                 northlight_paths.SRC / 'vklayer' / 'tideglass_caustics.hlsl',
                 northlight_paths.SRC / 'vklayer' / 'tideglass_caustic_bounce.hlsl',
                 northlight_paths.SRC / 'vklayer' / 'tideglass_shore_swash.hlsl',
                 northlight_paths.SRC / 'vklayer' / 'tideglass_shore_ao_coverage.hlsl',
                 northlight_paths.SRC / 'vklayer' / 'tideglass_reflection_resolve.hlsl',
                 northlight_paths.SRC / 'vklayer' / 'tideglass_static_mirror.hlsli',
                 northlight_paths.SRC / 'water' / 'water_mirror_trace.hlsli',
                 northlight_paths.SRC / 'vklayer' / 'tideglass_underwater_mirror.hlsl',
                 northlight_paths.SHADERS / 'world_effects_transfer.hlsl',
                 northlight_paths.REPO / 'src' / 'water' / 'water_screen_reflection.hlsli'):
        (water / path.name).write_bytes(path.read_bytes())
    compile_tideglass_fragment(tool, generated, water / 'tideglass_receiver_plane.hlsl', 'tideglass_receiver_plane')
    compile_tideglass_fragment(tool, generated, water / 'tideglass_underwater_mirror.hlsl', 'tideglass_underwater_mirror')
    compile_tideglass_fragment(tool, generated, water / 'tideglass_reflection.hlsl', 'tideglass_reflection')
    compile_tideglass_fragment(tool, generated, water / 'tideglass_cloud_rays.hlsl', 'tideglass_cloud_rays')
    compile_tideglass_fragment(tool, generated, water / 'tideglass_caustics.hlsl', 'tideglass_caustics')
    compile_tideglass_fragment(tool, generated, water / 'tideglass_caustic_bounce.hlsl', 'tideglass_caustic_bounce')
    compile_tideglass_fragment(tool, generated, water / 'tideglass_shore_swash.hlsl', 'tideglass_shore_swash',
                               defines=('-DNORTHLIGHT_VKLAYER_SHORE_EDGE=1',))
    compile_tideglass_fragment(tool, generated, water / 'tideglass_shore_ao_coverage.hlsl', 'tideglass_shore_ao_coverage',
                               defines=('-DNORTHLIGHT_VKLAYER_SHORE_EDGE=1',))
    caustic_visibility = water / 'tideglass_caustic_visibility.hlsl'
    caustic_visibility.write_text('#define CAUSTIC_VISIBILITY 1\n#include "tideglass_caustics.hlsl"\n', encoding='utf-8')
    compile_tideglass_fragment(tool, generated, caustic_visibility, 'tideglass_caustic_visibility')
    for shader, variant in (('tideglass_reflection_color', ''), ('tideglass_reflection_hit', '#define REFLECTION_HIT 1\n'),
                            ('tideglass_reflected_clouds', '#define REFLECTED_CLOUDS 1\n')):
        wrapper = water / (shader + '.hlsl')
        wrapper.write_text(variant + '#include "tideglass_reflection_resolve.hlsl"\n', encoding='utf-8')
        compile_tideglass_fragment(tool, generated, wrapper, shader)
    static_reflection = water / 'tideglass_static_reflection.hlsl'
    static_reflection.write_text('#define NORTHLIGHT_STATIC_MIRROR 1\n#include "tideglass_reflection.hlsl"\n', encoding='utf-8')
    compile_tideglass_fragment(tool, generated, static_reflection, 'tideglass_static_reflection')
    for shader, include in (('tideglass_slime_reflection', 'tideglass_reflection'),
                            ('tideglass_slime_static_reflection', 'tideglass_static_reflection')):
        wrapper = water / (shader + '.hlsl')
        wrapper.write_text(f'#define DEFERRED_SLIME 1\n#include "{include}.hlsl"\n', encoding='utf-8')
        compile_tideglass_fragment(tool, generated, wrapper, shader)
    actor_reflection = water / 'tideglass_actor_reflection.hlsl'
    actor_reflection.write_text('#define NORTHLIGHT_STATIC_MIRROR 1\n#define NORTHLIGHT_ACTOR_MIRROR 1\n'
                                '#include "tideglass_reflection.hlsl"\n', encoding='utf-8')
    compile_tideglass_fragment(tool, generated, actor_reflection, 'tideglass_actor_reflection')


def object_commands(out, *, vulkan_headers=None, glslang_tool=None, cxx_flags=(), generated_dir=None,
                    opt_level='-O2', shared_obj_dir=None):
    """Prepare SPIR-V, then describe each compile, its object and whether it is needed."""
    include = headers(vulkan_headers)
    out.mkdir(parents=True, exist_ok=True)
    if generated_dir is not None:
        generated = Path(generated_dir)
    else:
        generated = out / 'generated'
        compile_shaders(glslang(glslang_tool), generated)
        # Key driver data by the actual SPIR-V and the layer's pipeline recipes.
        # Ignore GLSL intermediates and the generated signature itself.
        signature = hashlib.sha256(b'northlight-vulkan-pipelines-v2\0')
        inputs = [p for p in generated.glob('*.h') if p.name != 'pipeline_cache_signature.h']
        inputs.extend(p for p in SOURCE.parent.iterdir() if p.suffix in ('.h', '.inl', '.cpp'))
        for path in sorted(inputs):
            signature.update(path.name.encode() + b'\0' + hashlib.sha256(path.read_bytes()).digest())
        (generated / 'pipeline_cache_signature.h').write_text(
            'inline constexpr char PipelineCacheSignature[] = "' + signature.hexdigest() + '";\n', encoding='ascii')
    common_flags = [
        str(northlight_paths.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++23',
        '-Wall', '-Wno-unused-function', '-Wno-dll-attribute-on-redeclaration', '-I', str(include),
        '-I', str(generated),
        '-I', str(northlight_paths.GENERATED), '-I', str(northlight_paths.SRC / 'lights'),
        '-I', str(northlight_paths.SRC / 'water'), '-I', str(northlight_paths.SRC / 'core'),
        '-I', str(northlight_paths.SRC / 'gi'), '-I', str(northlight_paths.SRC / 'world'),
        '-I', str(northlight_paths.SRC / 'proxy'), '-I', str(northlight_paths.SRC / 'settings'),
        '-I', str(northlight_paths.SRC / 'stream'), '-I', str(northlight_paths.SRC / 'replay'),
        '-I', str(northlight_paths.SRC / 'gamedata'),
        '-I', str(northlight_paths.SRC / 'sky'), '-I', str(northlight_paths.SRC / 'shadows'),
        '-I', str(northlight_paths.REPO / 'tideglass' / 'src'),
        '-I', str(northlight_paths.SRC / 'overlay'), '-I', str(northlight_paths.SRC / 'imgui'),
        '-DNORTHLIGHT_OVERLAY_VULKAN=1', '-DIMGUI_USER_CONFIG="northlight_imconfig.h"',
    ]
    obj_dir = out / 'obj'
    obj_dir.mkdir(parents=True, exist_ok=True)
    support_dir = Path(shared_obj_dir) if shared_obj_dir is not None else obj_dir
    support_dir.mkdir(parents=True, exist_ok=True)
    support_sources = [
        *(northlight_paths.SRC / folder / name for folder, name in OVERLAY_SOURCES),
        northlight_paths.SRC / 'gi' / 'world_gi.cpp',
        northlight_paths.REPO / 'tideglass' / 'src' / 'settings' / 'config.cpp',
        northlight_paths.REPO / 'tideglass' / 'src' / 'client' / 'ground.cpp',
        northlight_paths.REPO / 'tideglass' / 'src' / 'base' / 'log.cpp',
        northlight_paths.SRC / 'miniz' / 'miniz_tinfl.c',
    ]
    tasks = [
        ([*common_flags, opt_level, *cxx_flags, '-c', str(SOURCE), '-o',
          str(obj_dir / 'vk_layer_northlight.o')], obj_dir / 'vk_layer_northlight.o', True),
    ]
    for src in support_sources:
        obj = support_dir / (src.stem + '.o')
        extra = ['-x', 'c++'] if src.suffix == '.c' else []
        need_build = shared_obj_dir is None or not obj.is_file()
        tasks.append(([*common_flags, '-O2', '-c', *extra, str(src), '-o', str(obj)], obj, need_build))

    return tasks


def build(out, *, vulkan_headers=None, glslang_tool=None, cxx_flags=(), generated_dir=None,
          opt_level='-O2', shared_obj_dir=None):
    tasks = object_commands(out, vulkan_headers=vulkan_headers, glslang_tool=glslang_tool,
                            cxx_flags=cxx_flags, generated_dir=generated_dir, opt_level=opt_level,
                            shared_obj_dir=shared_obj_dir)
    zig_env = northlight_paths.zig_env()

    def compile_tu(cmd):
        result = subprocess.run(cmd, env=zig_env)
        if result.returncode:
            raise SystemExit(result.returncode)

    to_compile = [cmd for cmd, _, need in tasks if need]
    with ThreadPoolExecutor(max_workers=min(len(to_compile), os.cpu_count() or 4)) as pool:
        for fut in [pool.submit(compile_tu, cmd) for cmd in to_compile]:
            fut.result()
    link_layer(out, tasks, zig_env)


def link_layer(out, tasks, zig_env):
    dll = out / 'northlight.vulkan.dll'
    objects = [str(obj) for _, obj, _ in tasks]
    link_cmd = [str(northlight_paths.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-shared',
                *objects, '-o', str(dll), '-luser32', '-luuid']
    result = subprocess.run(link_cmd, env=zig_env)
    if result.returncode:
        raise SystemExit(result.returncode)
    manifest = {
        'file_format_version': '1.2.0',
        'layer': {
            'name': LAYER,
            'type': 'GLOBAL',
            'library_path': '.\\' + dll.name,
            'api_version': '1.4.0',
            'implementation_version': '1',
            'description': 'Northlight effects for the stock WowClient64.exe -vulkan',
        },
    }
    (out / 'northlight.vulkan.manifest.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    print(f'{dll}\n{out / "northlight.vulkan.manifest.json"}')


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--vulkan-headers', help='directory that contains vulkan/vk_layer.h')
    ap.add_argument('--glslang', help='glslang executable')
    ap.add_argument('--out', type=Path, default=northlight_paths.out() / 'vklayer', help='output directory (default <out>/vklayer)')
    args = ap.parse_args()
    build(args.out, vulkan_headers=args.vulkan_headers, glslang_tool=args.glslang)
