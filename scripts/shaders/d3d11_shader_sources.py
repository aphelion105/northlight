"""Materialize SM5 HLSL using the original D3D9 float register file, including its aliases."""
import argparse
from pathlib import Path
import re

DECL = (r'(?:(row_major|column_major)\s+)?(float4(?:x4)?)\s+(\w+)\s*'
        r'(?:\[\s*(\d+)\s*\])?\s*:\s*register\s*\(\s*c(\d+)\s*\)')
GLOBAL = re.compile(DECL + r'\s*;')
ARGUMENT = re.compile(r',\s*uniform\s+' + DECL)


def alias(match):
    layout, kind, name, size, base = match.groups()
    base = int(base)
    if kind == 'float4x4':
        rows = ','.join(f'nlRegisters[{base + i}]' for i in range(4))
        value = f'float4x4({rows})'
        if layout != 'row_major':
            value = f'transpose({value})'
    elif size:
        value = '{' + ','.join(f'nlRegisters[{base + i}]' for i in range(int(size))) + '}'
    else:
        value = f'nlRegisters[{base}]'
    return f'static const {kind} {name}' + (f'[{size}]' if size else '') + f' = {value};'


def adapt(source):
    source = GLOBAL.sub(alias, source)
    # SM3 VPOS has integer pixel centres. D3D11 requires a four-component
    # SV_Position, with the centre at half-integer coordinates.
    def raster(match):
        prefix, name, suffix = match.groups()
        native = f'{prefix}float4 nlRaster : SV_Position{suffix} float2 {name} = nlRaster.xy - 0.5;\n'
        if re.search(r'\bmain\s*\(', prefix):
            # Tideglass also includes the water entry as an ordinary function. Its caller
            # already supplies integer pixel coordinates in that configuration.
            return '#ifdef main\n' + match[0] + '\n#else\n' + native + '#endif\n'
        return native
    source = re.sub(r'^([^\n;{}]*?\([^;{}]*?)float2\s+(\w+)\s*:\s*VPOS\b([^;{}]*?\{)', raster, source, flags=re.M)
    # A few SM3 entry points declare registers in their parameter list.
    # Keep these aliases in function scope, including names shared by different entries.
    def arguments(line):
        locals_ = [alias(m).removeprefix('static ') for m in ARGUMENT.finditer(line)]
        if not locals_:
            return line
        if '{' not in line:
            raise ValueError(f'Unsupported uniform entry declaration: {line}')
        return ARGUMENT.sub('', line).replace('{', '{ ' + ' '.join(locals_), 1)
    return '\n'.join(arguments(line) for line in source.split('\n'))


def materialize(inputs, output):
    output.mkdir(parents=True, exist_ok=True)
    inputs = list(inputs)
    slots = {}
    for path in inputs:
        if path.name == 'water_registers.hlsli':
            slots = dict(re.findall(r'^#define WATER_SLOT_(\w+) (\d+)$', path.read_text(), re.M))
    prefix = ('#ifndef NORTHLIGHT_D3D11_REGISTERS\n#define NORTHLIGHT_D3D11_REGISTERS\n'
              'cbuffer NorthlightRegisters : register(b0) { float4 nlRegisters[256]; };\n#endif\n')
    for path in inputs:
        source = path.read_text(encoding='utf-8-sig')
        if path.name == 'world_effects_shadow_sampling.hlsl':
            source = source.replace('float fogShadowProjected(float3 q) {','float fogCurrentShadowProjected(float3 q) {')
            source = source.replace('#else\nfloat fogShadowProjected(float3 q);',
                                    '#include "d3d11_fog_shadow_history.hlsli"\n#else\nfloat fogShadowProjected(float3 q);')
        elif path.name == 'world_effects_fog_entries.hlsl':
            source = source.replace('return fogShadowCoverage(q)>=1&&q.z>PassInfo.x*4;',
                                    'return fogShadowCoverage(q)>=1&&q.z>PassInfo.x*4&&fogPreviousContained(q);')
        elif path.name == 'auto_normal_generate.hlsl':
            source = source.replace(
                'float luminance(float2 uv){return inferredHeight(tex2Dlod(Diffuse,float4(uv,0,0)).rgb,HeightProfile);}',
                'Texture2D<float4> MaterialStatistics : register(t1);\n'
                'float luminance(float2 uv) {\n'
                '    float2 stats=MaterialStatistics.Load(int3(0,0,0)).xy;\n'
                '    float4 profile=float4(stats.x,HeightProfile.y*saturate((.45-stats.y)*4),HeightProfile.zw);\n'
                '    return inferredHeight(tex2Dlod(Diffuse,float4(uv,0,0)).rgb,profile);\n'
                '}')
        source = re.sub(r'WATER_([CS])_REGISTER\(WATER_SLOT_(\w+)\)',
                        lambda m: f'register({m[1].lower()}{slots[m[2]]})', source)
        data = (prefix + adapt(source)).encode()
        dest = output / path.name
        if not dest.is_file() or dest.read_bytes() != data:
            dest.write_bytes(data)
        if path.name == 'world_effects_shadow_sampling.hlsl':
            # The surface pass supplies one texture per call, including history.
            # Bind both the contact search and the widened row to that texture.
            cascade = source[source.index('void addNearShadowTap('):source.index('float shadowMap(')]
            cascade = cascade.replace('void addNearShadowTap(', 'void addSurfaceShadowTap(Texture2D<float> caster,')
            cascade = cascade.replace('addNearShadowTap(', 'addSurfaceShadowTap(caster,')
            cascade = cascade.replace('shadowMapFiltered(float3 lp,', 'surfaceFilter(Texture2D<float> caster,float3 lp,')
            for selector in ('useNear', 'true'):
                cascade = cascade.replace(f'shadowDepth(tapUV,{selector})', 'caster.SampleLevel(ShadowPoint,tapUV,0)')
            if 'shadowDepth(' in cascade:
                raise ValueError('Surface filter still references the main directional maps')
            (output / 'd3d11_cascade_filter.hlsli').write_text(cascade, encoding='utf-8')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    materialize(sorted(args.source.glob('*.hlsl*')), args.output)
