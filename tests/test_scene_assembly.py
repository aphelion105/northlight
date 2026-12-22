#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig,world-cache
"""Frozen shipped assembly oracle and bounded far-terrain chunk provenance, CPU only."""
import argparse
import json
import subprocess
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--output', type=Path)
parser.add_argument('--baseline-ref', default='cc69996')
args = parser.parse_args()
out = args.output or fp.output_dir()/'scene-assembly'
out.mkdir(parents=True, exist_ok=True)
# The frozen assembler predates lamp ownership tags and FGS2 version 3. Adapt the data
# contract: decode tags and keep owned materials distinct between placements.
# Its geometry transforms, cropping, ordering and allocation algorithms stay frozen.
lamp_adapter = '''
static bool fixtureLampMaterial(WorldMaterial& m){
    if(m.alphaCutoff>=0)return m.alphaCutoff<=1;
    const double tag=-double(m.alphaCutoff);
    if(tag<1||tag>12587071||std::floor(tag)!=tag)return false;
    const uint32_t id=uint32_t(tag);
    if(id<0x801040u){m.lampLocalId=id;m.alphaCutoff=0;return true;}
    if(id>=0xc00000u&&id<0xc01040u){m.lampLocalId=id-0x400000u;m.alphaCutoff=.5f;return true;}
    return false;
}
'''
for name in ['world_gi.h', 'world_gi.cpp']:
    data = subprocess.check_output(['git', 'cat-file', 'blob', args.baseline_ref+':src/gi/'+name], cwd=fp.REPO).decode()
    data = data.replace('NorthlightGI', 'FrozenGI').replace('"world_gi.h"', '"frozen_world_gi.h"')
    if name.endswith('.h'):
        marker='struct WorldMaterial {'
        assert data.count(marker)==1
        data=data.replace(marker,marker+'\n    uint32_t lampLocalId=0; Vec3 roomDiffuse{};')
    else:
        # Version 3 appends one bounded linear room color per material.
        for old, new in (
            ('||version!=2||', '||(version!=2&&version!=3)||'),
            ('uint64_t(nm)*28>', 'uint64_t(nm)*(version==3?40:28)>'),
            ('    if(r.remaining){error="Unexpected trailing FGS2 data";',
             """    if(version==3)for(auto& material:s.materials){
        auto& rgb=material.roomDiffuse;
        if(!r.vec(rgb)||!finite(rgb)||rgb.x<0||rgb.y<0||rgb.z<0||rgb.x>1||rgb.y>1||rgb.z>1){
            error="Invalid FGS2 room diffuse";return false;
        }
    }
    if(r.remaining){error="Unexpected trailing FGS2 data";"""),
        ):
            assert data.count(old) == 1, old
            data = data.replace(old, new)
        # Define the decoder before loadScene, without changing its error gate.
        insertion=data.index('static bool readScene(')
        data=data[:insertion]+lamp_adapter+data[insertion:]
        old='||m.alphaCutoff<0||m.alphaCutoff>1)'
        assert data.count(old)==1
        data=data.replace(old,'||!fixtureLampMaterial(m))')
        marker='if(!appendInstance(model,instance,low,high,result,materialRemap[instance.terrain?1:instance.wmo?2:0],'
        assert data.count(marker)==1
        reset='for(size_t m=0;m<model.materials.size();++m)if(model.materials[m].lampLocalId)materialRemap[instance.terrain?1:instance.wmo?2:0][m]=UINT32_MAX;\n                '
        data=data.replace(marker,reset+marker)
    (out/('frozen_'+name)).write_bytes(data.encode())
results = []
for label, flags in [('O2', ['-O2']), ('debug', ['-O0', '-g'])]:
    exe = out/(label+'.exe')
    subprocess.run([str(fp.zig()), 'c++', '-target', fp.zig_target(), '-std=c++17', '-UNDEBUG', *flags,
                    '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-I', str(out),
                    *fp.test_include_flags(), str(fp.TESTS/'test_scene_assembly.cpp'),
                    str(fp.src('world_mesh_plan.cpp')), '-o', str(exe)], env=fp.zig_env(), check=True)
    result = subprocess.run([str(exe), *([str(fp.world_cache())] if label == 'O2' else [])],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    text = result.stdout
    (out/(label+'.log')).write_bytes(text.encode())
    if result.returncode:
        print(text[-1200:], file=sys.stderr)
        result.check_returncode()
    assert text.count('NORTHREND step=') == (3 if label == 'O2' else 0)
    print(label+'\n'+text, end='')
    results.append({'configuration': label, 'pass': True, 'real_sources': label == 'O2'})
(out/'validation.json').write_bytes((json.dumps({'baseline_ref': args.baseline_ref, 'game_launched': False,
    'gpu_used': False, 'runs': results, 'all_pass': True}, indent=2)+'\n').encode())
