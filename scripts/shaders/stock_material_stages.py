"""Bind the source-linked displacement stages to verified stock varying layouts."""

# Unlisted input layouts retain fragment relief. Locations 10 and 11 are the
# fog factor and flat draw identity in every supported program.
INTERFACES = (
    ('0123', '01234', '012345', '0123456', '01236', '012346', '012678', '0123678', '01234678'),
    ('02', '02345', '0234567', '0123', '0123456', '012345678'),
    ('012', '012345', '01234567'),
    ('02', '023', '02345', '023456', '0234567', '02345678'),
)


def interface(locations, control):
    declarations, transfer = [], []
    for location in locations:
        kind = 'uint' if location == 11 else 'float' if location == 10 else 'vec4'
        qualifiers = 'flat ' if location == 11 else ''
        src, dst = f'nlIn{location}', f'nlOut{location}'
        declarations += [f'layout(location={location}) {qualifiers}in {kind} {src}[];',
                         f'layout(location={location}) {qualifiers}out {kind} {dst}{"[]" if control else ""};']
        if control:
            transfer.append(f'{dst}[gl_InvocationID] = {src}[gl_InvocationID];')
        elif location == 11:
            transfer.append(f'{dst} = {src}[0];')
        else:
            transfer.append(f'{dst} = {src}[0]*bary.x + {src}[1]*bary.y + {src}[2]*bary.z;')
    return '\n'.join(declarations), '\n    '.join(transfer)


def generate(native, generated, layer, shaders, glslang, submit):
    """Emit the small set of client interfaces. All displacement math stays in the kit."""
    read = lambda name: (native / name).read_text(encoding='utf-8')
    settings = read('MaterialRelief.glsl').split('} nl;', 1)[0].replace('layout(push_constant) uniform', 'struct')
    control = read('MaterialDisplacementControl.glsl')
    evaluation = read('MaterialDisplacementEval.glsl')
    sampling = (layer / 'stock_displacement_input.glsl').read_text(encoding='utf-8')
    output, variants = ['#pragma once'], []
    for category, shapes in enumerate(INTERFACES):
        for shape in shapes:
            locations = [*map(int, shape), 10, 11]
            mask = sum(1 << i for i in locations)
            key = f'stock_patch_{category}_{mask}'
            prefix = ('#version 450\n#extension GL_GOOGLE_include_directive : require\n'
                      '#extension GL_EXT_nonuniform_qualifier : require\n'
                      + ('#define NORTHLIGHT_WALL 1\n' if category == 1 else '')
                      + ('#define NORTHLIGHT_MODEL_DISPLACEMENT 1\n' if category == 3 else '')
                      + settings + '};\nlayout(std140,set=4,binding=0) uniform StockMaterialFrame {\n'
                      '    vec4 weather; MaterialRelief materials[4];\n} frame;\n'
                      f'#define nl frame.materials[{category}]\n')
            for is_control, stage in [(True, 'tesc'), (False, 'tese')]:
                declarations, transfer = interface(locations, is_control)
                if is_control:
                    source = (prefix + 'layout(vertices=3) out;\n' + declarations + '\n' +
                              control.replace('NL_COPY_OUTPUTS', transfer))
                else:
                    # Each packed UV pair comes from a proved input. The shader never
                    # chooses an undeclared attribute when a permutation has fewer layers.
                    lookup = '\n'.join(f'    if (location=={i}u) return nlOut{i};'
                                       for i in locations if 2 <= i <= 6)
                    args, body = sampling.split('// NL_STOCK_HEIGHT')
                    colour = 'nlOut1.w' if 1 in locations else '1.0'
                    body = body.replace('NL_MIX_WEIGHT', colour)
                    source = (prefix + 'layout(triangles,fractional_odd_spacing,cw) in;\n' + declarations + '\n'
                              + args.replace('NL_STOCK_UVS', lookup) + '\n'
                              + evaluation.replace('NL_INTERPOLATE_OUTPUTS', transfer).replace('NL_SAMPLE_HEIGHT', body))
                symbol = f'{key}_{stage}'
                path = generated / f'{key}.{stage}'
                path.write_text(source, encoding='utf-8')
                submit([str(glslang), '-V', '--target-env', 'vulkan1.2', '--spirv-val', '-I' + str(shaders), '-I' + str(layer),
                        '--vn', symbol, '-o', str(generated / f'{symbol}.h'), str(path)], symbol)
                output.append(f'#include "{symbol}.h"')
            variants.append(f'    {{{category},{mask},{key}_tesc,sizeof({key}_tesc),{key}_tese,sizeof({key}_tese)}},')
    (generated / 'stock_patch_programs.h').write_text('\n'.join([
        *output, 'static constexpr StockPatchPrograms stockPatches[]={', *variants, '};', '']), encoding='utf-8')
