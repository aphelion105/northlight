"""Build native material derivatives from the installed client's own shader archive."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
import northlight_paths as fp
fp.use_source_modules()
sys.path.insert(0,str(fp.REPO/'scripts'))
from d3d11_shader_catalog import instruction_hash, instructions
from extract_signatures import fnv1a64, variants
from world_scene_builder import Assets
from d3d11_cache_compiler import compile_shader, prepare_headers


TERRAIN_SHADOW_FAMILIES = {'terrain2', 'terrain2_pcf', 'terrain3', 'terrain3_pcf'}


def layer_layout(name, permutation, kind):
    if kind == 1:
        count = 1 + permutation % 8 // 2
        bank = permutation // (24 if name.startswith('terrain3') else 8) % 2
        return count, (1 + bank if count > 1 else 0)
    if kind == 6:
        return 2, 3
    if kind == 7 and re.fullmatch(r'combiners_(?:opaque|mod|mod2x|decal|fade)_(?:opaque|mod|mod2x|mod2xna)', name):
        return 2, 0
    return 1, 0


def material_shader(source, count, blend, canopy=False):
    registers = {reg: int(index) - 2 for reg, index in re.findall(r'float4 (\w+) = IN.gx_i(\d+);', source)}
    routes = [0] * 5
    active = 0
    mask_uv = False
    mask_coord = ''
    for slot in range(count + (blend in (1, 2))):
        lookup = rf'tex{slot}\.Sample\(smp{slot}, \((\w+)\.([xyzw]{{4}})\)\.xy\)'
        matches = list(re.finditer(lookup, source))
        if len(matches) != 1 or source.count(f'tex{slot}.Sample') != 1:
            continue
        match, = matches
        register, channels = match.groups()
        coord = registers.get(register, -1)
        if not 0 <= coord < 8 or channels[:2] not in ('xy', 'wz'):
            continue
        routes[slot] = 2 * coord + (channels[:2] == 'wz')
        if slot == count:
            # The blend-map coordinates are used only by the domain shader.
            mask_uv = True
            mask_coord = f'tex{slot}.Sample(smp{slot},{register}.{channels[:2]}).rgb'
            continue
        if f'Texture2D tex{slot} : register(t{slot});' not in source:
            continue
        call = f'nlDiffuse(tex{slot}, smp{slot}, nlHeight{slot}, {register}.{channels[:2]}, IN.pos, {slot}, nlNormal{slot})'
        source = source[:match.start()] + call + source[match.end():]
        active |= 1 << slot
    if not active:
        return None
    # Missing mask data keeps this permutation on its ordinary material pass.
    if blend in (1, 2) and not mask_uv:
        blend = 4
    if source.count('  return OUT;') != 1 or source.count('PSOut main(PSIn IN) {') != 1:
        return None
    source = add_receiver_output(source)
    source = source.replace('PSOut main(PSIn IN) {', '#include "d3d11_material_variant.hlsl"\nPSOut main(PSIn IN) {\n'
                            '  float4 nlNormal0=0,nlNormal1=0,nlNormal2=0,nlNormal3=0;')
    weight = 'float4(1,0,0,0)' if count == 1 else '0'
    if blend in (1, 2):
        weight = f'nlReceiverWeights({mask_coord}, {count}, {blend})'
    elif blend == 3:
        weight = 'float4(saturate(IN.gx_i1.w),1-saturate(IN.gx_i1.w),0,0)'
    canopy_apply = '  OUT.oC0 = nlCanopy(OUT.oC0, IN.pos);\n' if canopy else ''
    final = f'  OUT.nlReceiver = nlMaterialReceiver(IN.pos,{weight},nlNormal0,nlNormal1,nlNormal2,nlNormal3);\n'
    source = source.replace('  return OUT;', canopy_apply + final + '  return OUT;')
    return bytes([count, blend, active, *routes]), source


def native_receiver_shader(source):
    if source.count('  return OUT;') != 1 or source.count('struct PSIn {') != 1:
        return None
    close = source.index('};', source.index('struct PSIn {'))
    source = source[:close] + '  float4 nlNormal : NLRECEIVERNORMAL0;\n' + source[close:]
    source = add_receiver_output(source)
    return source.replace('  return OUT;', '  OUT.nlReceiver = float4(IN.nlNormal.xyz, 1-IN.pos.z);\n  return OUT;')


def add_receiver_output(source):
    close = source.index('};', source.index('struct PSOut {'))
    return source[:close] + '  float4 nlReceiver : SV_Target1;\n' + source[close:]


def actor_coverage_sources(source):
    """Keep the original pixel kills, then compare them to the proposed depth pass."""
    entry = 'PSOut main(PSIn IN) {'
    if (source.count(entry) != 1 or source.count('  return OUT;') != 1 or
            'float4 gx_i0 : COLOR0;' not in source or 'SV_Depth' in source or 'SV_Coverage' in source):
        return None
    # Once the output merger has no colour targets, the pixel program's
    # only observable result for this translator is sample survival. Let
    # FXC strip dead arithmetic. Extra kills and texture reads must survive.
    prefix, body = source.split(entry)
    head = prefix + 'void main(PSIn IN) {'
    return (head + body.replace('  return OUT;', '  return;'),
            head + '\n  [branch] if (gx_alpha.x > 0.5) clip(IN.gx_i0.w - gx_alpha.y);\n}\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--client',required=True,type=Path)
    parser.add_argument('--translator',required=True,type=Path)
    parser.add_argument('--fxc',default='fxc')
    parser.add_argument('--output',required=True,type=Path)
    parser.add_argument('--actor-coverage',type=Path,
                        help='Also regenerate the verified vertex-alpha shadow shader IDs')
    args = parser.parse_args()
    header = (fp.SRC/'gamedata/auto_bump_identities.h').read_text().split('kAutoBumpPixel[]',1)[1]
    allowed = {int(h,16): int(k) for h,k in re.findall(r'UINT64_C\(0x([0-9a-f]+)\),(\d+)',header)}
    assets = Assets(client=args.client, archives='stock')
    programs = {}
    vertices = {}
    try:
        for path in sorted(assets.providers):
            if re.fullmatch(r'shaders\\vertex\\vs_3_0\\(?:terrain|mapobj\w*|diffuse_\w+)\.bls', path):
                for _,_,code in variants(assets.read(path)):
                    family = 'terrain' if path.endswith('\\terrain.bls') else 'model' if '\\diffuse_' in path else 'wmo'
                    vertices[fnv1a64(code)] = (code,family)
            if not re.fullmatch(r'shaders\\pixel\\ps_[23]_0\\[^\\]+\.bls', path):
                continue
            name = path.rsplit('\\', 1)[-1][:-4]
            for permutation,_,code in variants(assets.read(path)):
                key = fnv1a64(code)
                if key in allowed:
                    kind = allowed[key]
                    neutral = name in TERRAIN_SHADOW_FAMILIES or (key in programs and programs[key][-1])
                    programs[key] = (code,kind,*layer_layout(name, permutation, kind),neutral)
    finally:
        assets.close()
    args.output.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.output.parent) as tmp:
        prepare_headers(tmp)
        parallax = (fp.SHADERS/'auto_parallax.hlsl').read_text()
        (Path(tmp)/'d3d11_parallax.hlsl').write_text(
            parallax.replace('sampler2D heightMap', 'Texture2D heightMap,SamplerState heightSampler')
                    .replace('parallaxUVFrame(heightMap,', 'parallaxUVFrame(heightMap,heightSampler,'))
        def compile_one(item):
            key,(code,kind,count,blend,neutral) = item
            base = Path(tmp)/f'{key:016x}'
            binary,hlsl,dxbc = (base.with_suffix(ext) for ext in ('.bin','.hlsl','.cso'))
            binary.write_bytes(code)
            if subprocess.run([args.translator,binary,hlsl],capture_output=True).returncode:
                return None
            text = hlsl.read_text()
            if 'SV_Target1' in text or 'SV_Depth' in text:
                return None
            variant = material_shader(text,count,blend,kind==7)
            if not variant:
                return None
            layout, modified = variant
            def fxc():
                compile_shader(args.fxc, args.translator, 'ps', hlsl, dxbc)
            fxc()
            native = instruction_hash(dxbc.read_bytes())
            alpha_only = False
            if args.actor_coverage and kind == 7:
                sources = actor_coverage_sources(text)
                if sources:
                    def depth_instructions(program):
                        hlsl.write_text(program)
                        fxc()
                        return instructions(dxbc.read_bytes())
                    # Compare all instruction bytes before admitting the full
                    # original shader ID. Never match by material family alone.
                    alpha_only = depth_instructions(sources[0]) == depth_instructions(sources[1])
            receiver = b''
            receiver_source = native_receiver_shader(text)
            if receiver_source:
                hlsl.write_text(receiver_source)
                fxc()
                receiver = dxbc.read_bytes()
            hlsl.write_text(modified)
            fxc()
            material = dxbc.read_bytes()
            early = b''
            if kind == 7 and 'SV_Coverage' not in modified:
                # The host can select this only for read-only depth/stencil.
                # Preserve all of the original alpha kills and MRT outputs.
                entry = 'PSOut main(PSIn IN) {'
                hlsl.write_text(modified.replace(entry, '[earlydepthstencil]\n' + entry))
                fxc()
                early = dxbc.read_bytes()
            neutral_material = b''
            neutral_stock = b''
            if neutral:
                patched = subprocess.run([args.translator,binary,hlsl,'--neutral-terrain'],capture_output=True)
                if patched.returncode not in (0, 3):
                    raise ValueError(f'Terrain-shadow shader translation failed for {key:016x}')
                if patched.returncode == 0:
                    neutral_variant = material_shader(hlsl.read_text(),count,blend)
                    if not neutral_variant or neutral_variant[0] != layout:
                        raise ValueError(f'Terrain shadow changed material layout for {key:016x}')
                    fxc()
                    neutral_stock = dxbc.read_bytes()
                    hlsl.write_text(neutral_variant[1])
                    fxc()
                    neutral_material = dxbc.read_bytes()
            return native,kind,layout,material,neutral_material,neutral_stock,receiver,early,alpha_only

        def compile_vertex(item):
            key,(code,family) = item
            base = Path(tmp)/f'vertex-{key:016x}'
            binary,hlsl,dxbc = (base.with_suffix(ext) for ext in ('.bin','.hlsl','.cso'))
            binary.write_bytes(code)
            def translated(*options):
                result = subprocess.run([args.translator,binary,hlsl,*options], capture_output=True)
                if options and result.returncode == 3:
                    return None
                result.check_returncode()
                compile_shader(args.fxc, args.translator, 'vs', hlsl, dxbc)
                return dxbc.read_bytes()
            receiver = translated('--normal-terrain' if family == 'terrain' else '--normal-model')
            hdr = translated('--hdr-' + family)
            emitter = translated('--hdr-emissive') if family == 'model' and not hdr else None
            if not receiver and not hdr and not emitter:
                return None
            combined = translated('--hdr-' + family, '--normal') if hdr and receiver else None
            # Every derivative is keyed by the original native DXBC instructions.
            # A matching input signature alone cannot prove a colour equation.
            return instruction_hash(translated()),(receiver,hdr,combined,emitter)
        records = {}
        coverage = {}
        with ThreadPoolExecutor(max_workers=4) as pool:
            for result in pool.map(compile_one,programs.items()):
                if result:
                    key,kind,layout,data,neutral,stock,receiver,early,alpha_only = result
                    coverage[key] = coverage.get(key, True) and alpha_only
                    original = records.setdefault(key,(kind,layout,data,neutral,stock,receiver,early))
                    if not original[3] and neutral:
                        records[key]=(kind,layout,data,neutral,stock,receiver,early)
            receiver_vertices, hdr_vertices, combined_vertices, emissive_vertices = tables = ({}, {}, {}, {})
            for result in pool.map(compile_vertex,vertices.items()):
                if not result:
                    continue
                key, outputs = result
                for table, data in zip(tables, outputs):
                    if data:
                        table[key] = data
        if not records:
            raise ValueError('No supported native materials in the supplied client archives')
        out = Path(tmp)/'materials.bin'
        with out.open('wb') as stream:
            stream.write(b'NLMAT18\0'+struct.pack('<I',len(records)))
            for key,(kind,layout,data,neutral,stock,receiver,early) in sorted(records.items()):
                stream.write(struct.pack('<QII',key,kind,len(data))+layout)
                stream.write(data)
                stream.write(struct.pack('<II',len(neutral),len(stock))+neutral+stock)
                stream.write(struct.pack('<I',len(receiver))+receiver)
                stream.write(struct.pack('<I',len(early))+early)
            for table in tables:
                stream.write(struct.pack('<I',len(table)))
                for key,bytecode in sorted(table.items()):
                    stream.write(struct.pack('<QI',key,len(bytecode))+bytecode)
        if args.actor_coverage:
            ids = [key for key, eligible in sorted(coverage.items()) if eligible]
            if not ids:
                raise ValueError('No verified vertex-alpha shadow shaders')
            lines = ['// Generated by build_d3d11_materials.py --actor-coverage.']
            lines.extend(f'case 0x{key:016x}ull: return true;' for key in ids)
            args.actor_coverage.write_text('\n'.join(lines) + '\n', encoding='ascii', newline='\n')
            print(f'{len(ids)} verified vertex-alpha shadow shaders')
        out.replace(args.output)
    neutral_count = sum(bool(record[3]) for record in records.values())
    print(f'{len(records)} unique native D3D11 material shaders from {len(programs)} recognized game programs, '
          f'{neutral_count} terrain-shadow, {len(receiver_vertices)} receiver-normal, '
          f'{len(hdr_vertices)} lit HDR, {len(combined_vertices)} HDR with receiver normals '
          f'and {len(emissive_vertices)} self-lit HDR vertex derivatives')


if __name__ == '__main__':
    main()
