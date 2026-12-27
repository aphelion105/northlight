# northlight-test: requires=windows-gpu,zig,client,stormlib
"""Production native normal MRT, replay rollback, material/light composition."""
import argparse
import hashlib
import json
import os
import re
from pathlib import Path
import shutil
import struct
import subprocess
import sys

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT))
import northlight_paths as fp
from fixture_inputs import default_d3d9, human_receiver, model_programs
fp.use_source_modules()
from world_scene_builder import Assets
from extract_signatures import fnv1a64, variants
from extract_m2_shader_families import collect
import windows_gpu_guard

parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--fixture',type=Path,help='Prepared stock human-0.mesh receiver fixture')
parser.add_argument('--backend',type=Path,action='append')
parser.add_argument('--output',type=Path)
parser.add_argument('--x64',action='store_true',help='Build the AMD64 device host')
parser.add_argument('--hybrid',action='store_true',help='Also exercise direct MRT writes mixed with depth-tested fallback')
parser.add_argument('--timing-draws',type=int,action='append',default=[],help='Additionally measure complete 4K capture/submission paths (resident geometry)')
parser.add_argument('--timing-copies',type=int,default=1,help='Repeat stock geometry within each timing draw (1..32)')
parser.add_argument('--timing-local',action='store_true',help='Measure the actual three-local-light factory with MRT')
parser.add_argument('--reference-packet-layout',help='Use this revision’s Pending layout. If its storage representation differs, use its matching normal renderer and report the wider comparison scope.')
parser.add_argument('--reference-native',help='Use native MRT admission from this git revision for a paired comparison')
parser.add_argument('--capture-source',action='store_true',help='Read immutable buffered geometry in normals and hand it to the shadow consumer')
parser.add_argument('--source-lookup-reference',action='store_true',help='Repeat the consumer lookup instead of accepting the same-draw handoff (stand only)')
timing_state=parser.add_mutually_exclusive_group()
timing_state.add_argument('--timing-blend',action='store_true',help='Include a source-alpha blended depth writer before the commit')
timing_state.add_argument('--timing-srgb',action='store_true',help='Keep native sRGB writes enabled throughout the receiver draws')
timing_state.add_argument('--timing-fixed-pixel',action='store_true',help='Finish each frame with an unsupported fixed-function scene-depth writer')
timing_state.add_argument('--timing-capture-hazard',action='store_true',help='Finish the immutable queue early after the native MRT audit')
crowd=parser.add_mutually_exclusive_group()
crowd.add_argument('--material-ownership',action='store_true',help='Verify retained pixel constants, sampler state and a mid-run observer on the two crowd shaders')
crowd.add_argument('--crowd-mrt',action='store_true',help='Compare four scalar and instanced actor poses using the measured crowd shader pairs')
parser.add_argument('--cutout-depth',action='store_true',help='Also verify DF24 cutout depth on x86 DXVK with --hybrid')
args=parser.parse_args()
if args.backend is None:
    args.backend = [default_d3d9()]
    args.x64 = args.x64 or fp.test_arch() == "x64"
if args.output is None:
    args.output = fp.output_dir() / 'run'
crowd_fixture=args.crowd_mrt or args.material_ownership
if args.cutout_depth and (args.x64 or not args.hybrid or args.capture_source or args.timing_draws or crowd_fixture):
    parser.error('--cutout-depth needs an x86 --hybrid correctness run without capture or crowd overrides')
if crowd_fixture and (args.reference_native or args.reference_packet_layout or args.timing_draws):
    parser.error('Crowd fixtures require the current renderer and a correctness run')
if args.hybrid and (args.reference_native or args.reference_packet_layout):
    parser.error('--hybrid requires the current normal renderer')
if args.x64 and args.reference_native:
    parser.error('--reference-native uses the x86 native normal renderer')
out=args.output.resolve();out.mkdir(parents=True,exist_ok=False)
fixture=out/'fixture';fixture.mkdir()
if args.fixture is None:
    human_receiver(fixture)
else:
    shutil.copyfile(args.fixture/'human-0.mesh',fixture/'human-0.mesh')
assets=Assets(archives='stock')
try:
    model_programs(assets, fixture)
    (fixture/'ModelAlphaPS.bin').write_bytes(next(variants(assets.read('shaders\\pixel\\ps_3_0\\combiners_mod.bls')))[2])
    if args.hybrid:
        (fixture/'terrain-vs3.bin').write_bytes(next(variants(assets.read(r'shaders\vertex\vs_3_0\terrain.bls')))[2])
    if crowd_fixture:
        for name,expected in [('combiners_opaque',0x777239a63edea3a1),('combiners_opaque_mod2xna_alpha',0xd8a9f0acf8d263d3)]:
            code=next(code for _,_,code in variants(assets.read(f'shaders\\pixel\\ps_3_0\\{name}.bls')) if fnv1a64(code)==expected)
            (fixture/f'{expected:016x}.bin').write_bytes(code)
finally:assets.close()
records=collect(fp.client_root())[0]
local=records[0xe8d455338d8ae2ff][1]
if crowd_fixture:
    crowd_keys=(0xd26558bb3994fc81 if args.material_ownership else 0x9fc660afba57ebef,0xbc62083b7435826c)
    for key in crowd_keys:
        (fixture/f'{key:016x}.bin').write_bytes(records[key][1])
(fixture/'model-vs3-local.bin').write_bytes(local)
env={**fp.zig_env(),'DXVK_LOG_PATH':str(out),'DISABLE_VULKAN_OBS_CAPTURE':'1'}
if args.capture_source:env['NORTHLIGHT_TEST_NORMAL_SOURCE']='1'
if args.source_lookup_reference:
    assert args.capture_source,'Reference requires --capture-source'
    env['NORTHLIGHT_TEST_NORMAL_SOURCE_LOOKUP']='1'

def run(tag,command):
    log=out/(tag+'.log')
    with log.open('w') as f:r=subprocess.run(list(map(str,command)),cwd=ROOT,env=env,stdout=f,stderr=subprocess.STDOUT)
    text=log.read_text(errors='replace')
    if r.returncode:print(text[-3000:],flush=True)
    r.check_returncode();return text

exe=out/'native-models.exe'
includes=['-DNORTHLIGHT_TEST_NORMAL_HYBRID'] if args.hybrid else []
if args.cutout_depth:
    sys.path.insert(0,str(ROOT/'scripts/shaders'))
    from shader_compiler import Compiler
    reader=fixture/'cutout-depth.hlsl'
    reader.write_text('sampler2D s:register(s0);float4 Main(float2 uv:TEXCOORD0):COLOR0{return tex2D(s,uv).r;}\n')
    Compiler().compile(reader,'Main','ps_3_0',fixture/'cutout-depth.bin')
    env['DXVK_CONFIG']='d3d9.customVendorId = 1002; d3d9.supportDFFormats = True'
    includes.append('-DNORTHLIGHT_TEST_CUTOUT_DEPTH')
if args.material_ownership:includes.append('-DNORTHLIGHT_TEST_MATERIAL_OWNERSHIP')
if args.crowd_mrt:includes.append('-DNORTHLIGHT_TEST_CROWD_MRT')
packet_reference_scope=None
if args.reference_native:
    overlay=out/'native-reference';overlay.mkdir();(overlay/'model_normal_renderer.h').write_bytes(fp.src('model_normal_renderer.h').read_bytes())
    (overlay/'model_normal_native.h').write_bytes(subprocess.check_output(['git','show',args.reference_native+':src/proxy/model_normal_native.h']))
    includes=['-I'+str(overlay)]
if args.reference_packet_layout:
    assert not args.reference_native,'Select one reference kind'
    current=fp.src('model_normal_renderer.h').read_text()
    previous=subprocess.check_output(['git','show',args.reference_packet_layout+':src/proxy/model_normal_renderer.h'],text=True)
    start='    struct Pending {';end='    Pending* nativeCandidate='
    frozen=previous[previous.index(start):previous.index(end)]
    active=current[current.index(start):current.index(end)]
    storage_members = ('std::vector<SampledStage> sampled;', 'std::unique_ptr<NonFloatConstants> nonFloat;')
    if all((member in frozen) == (member in active) for member in storage_members):
        current=current.replace(active,frozen,1)
        packet_reference_scope='Pending layout only'
    else:
        current=previous
        packet_reference_scope='model_normal_renderer.h including capture and replay'
    overlay=out/'layout-reference';overlay.mkdir();(overlay/'model_normal_renderer.h').write_text(current,encoding='utf-8')
    if current == previous and '#include "model_normal_replay.inl"' in previous:
        (overlay/'model_normal_replay.inl').write_bytes(subprocess.check_output(
            ['git','show',args.reference_packet_layout+':src/proxy/model_normal_replay.inl']))
    includes=['-I'+str(overlay)]
sample_grid=not (args.reference_packet_layout or args.reference_native)
if sample_grid: includes.append('-DNORTHLIGHT_TEST_NORMAL_SAMPLE_GRID')
run('compile',[fp.zig(),'c++','-target','x86_64-windows-gnu' if args.x64 else 'x86-windows-gnu','-std=c++17','-O2','-UNDEBUG','-Wno-microsoft-exception-spec','-Wno-return-type',*includes,*fp.test_include_flags(),ROOT/'tests/model_normal_native_gpu.cpp',fp.src('world_gi.cpp'),'-luser32','-luuid','-o',exe])
data=bytearray(exe.read_bytes());at=struct.unpack_from('<I',data,0x3c)[0]+22;struct.pack_into('<H',data,at,struct.unpack_from('<H',data,at)[0]|0x20);exe.write_bytes(data)
backends=[]
if crowd_fixture:
    marker='MATERIAL_OWNERSHIP_GPU_PASS' if args.material_ownership else 'CROWD_MRT_PAIR_PASS'
    for i,path in enumerate(args.backend):
        windows_gpu_guard.processes()
        text=run('gpu-'+str(i),[exe,path.resolve(),str(fixture)+'/'])
        for key in crowd_keys:
            assert f'{marker} vs={key:016x}.bin' in text
            if args.crowd_mrt and not args.x64:
                assert f'CROWD_QUEUE vs={key:016x}.bin physical=1 poses=3 lights=3 verified=4' in text
        print(text,flush=True)
    sys.exit(0)
for i,path in enumerate(args.backend):
    windows_gpu_guard.processes();path=path.resolve();text=run('gpu-'+str(i),[exe,path,str(fixture)+'/'])
    assert 'MODEL_NORMAL_NATIVE_GPU_PASS' in text
    if sample_grid:
        assert 'MODEL_NORMAL_SAMPLE_GRID_PASS extent=256x256' in text
        odd_grid=run('sample-grid-odd-'+str(i),[exe,path,str(fixture)+'/',0,1,'sample-grid-odd'])
        assert 'MODEL_NORMAL_SAMPLE_GRID_PASS extent=257x259' in odd_grid
        print(*(line for log in (text,odd_grid) for line in log.splitlines() if line.startswith('MODEL_NORMAL_SAMPLE_GRID_PASS')),sep='\n',flush=True)
    if args.hybrid:
        assert 'MODEL_NORMAL_HYBRID_PASS' in text
        if not args.capture_source:
            assert 'MODEL_NORMAL_CUTOUT_PASS sdr=1 comparisons=2 color=exact normals=exact' in text
            if args.cutout_depth:
                assert 'MODEL_NORMAL_CUTOUT_DEPTH_PASS comparisons=2 df24=exact' in text
            assert 'MODEL_NORMAL_PAIR_PASS color=exact normals=exact' in text
            assert 'MODEL_NORMAL_RETAINED_PASS color=exact normals=exact' in text
            if not args.x64:
                assert 'MODEL_BATCH_PASS continued=1 color=exact material=exact normals=exact' in text
                assert 'MODEL_DIRECT_PASS continued=1 color=exact material=exact normals=exact' in text
        assert 'MODEL_NORMAL_MATERIAL_HYBRID_PASS' in text
        assert 'TERRAIN_HYBRID_PASS cases=4 near=5 far=80 color=exact normals=exact' in text
    if not args.reference_packet_layout:
        matches=re.search(r'MODEL_NORMAL_DRAW_STATE targets=(\d+) pixelShaders=(\d+)',text)
        assert matches and all(int(v)>0 for v in matches.groups()), 'Normal capture did not exercise known draw state'
    if args.capture_source and not args.reference_packet_layout:
        assert 'NORMAL_RESIDENT_SOURCE_PASS' in text
    retry=[line for line in text.splitlines() if line.startswith('MODEL_NORMAL_HAZARD_RETRY_PASS ')]
    assert retry
    if not args.reference_native:assert all(' pause=3 ' in line for line in retry)
    backends.append({'path':str(path),'sha256':hashlib.sha256(path.read_bytes()).hexdigest(),'log':'gpu-'+str(i)+'.log'})
    print(path.name,next(line for line in text.splitlines() if line.startswith('MODEL_NORMAL_NATIVE_GPU_PASS')),flush=True)
    for draws in args.timing_draws:
        assert 0<draws<=512
        assert 1<=args.timing_copies<=32
        mode=('capture-hazard' if args.timing_capture_hazard else 'fixed-pixel' if args.timing_fixed_pixel else 'srgb' if args.timing_srgb else 'blend' if args.timing_blend else 'plain')+('-local' if args.timing_local else '')
        text=run('timing-'+str(i)+'-'+str(draws),[exe,path,str(fixture)+'/',draws,args.timing_copies,mode])
        print('\n'.join(line for line in text.splitlines() if line.startswith('MODEL_NORMAL_NATIVE_TIMING')),flush=True)
inputs={str(p.relative_to(ROOT)):hashlib.sha256(p.read_bytes()).hexdigest() for p in fp.SRC.rglob('*') if p.is_file()}
report={'pass':True,'sources':inputs,'fixtures':{p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in fixture.iterdir()},'backends':backends,'scope':'Exact native color/model normals, native-depth occluder ownership, whole-queue rollback, shader/RT state restoration. No game FPS claim.'}
report['tests']={str(p.relative_to(ROOT)):hashlib.sha256(p.read_bytes()).hexdigest() for p in [Path(__file__),ROOT/'tests/model_normal_native_gpu.cpp',ROOT/'tests/model_normals_gpu.cpp']}
report['timing']={'draws':args.timing_draws,'copies':args.timing_copies,'resolution':[3840,2160],'includes':'native submission, immutable queue capture, resident replay or MRT commit; timestamp interval may include command starvation','excludes':'remaining game/extension pipeline'}
report['timing']['local']=args.timing_local
report['hybrid_material_mrt']=args.hybrid
report['cutout_depth']=args.cutout_depth
report['timing']['blended_depth']=args.timing_blend
report['timing']['srgb']=args.timing_srgb
report['reference_packet_layout']=args.reference_packet_layout
report['packet_reference_scope']=packet_reference_scope
report['reference_native']=args.reference_native
report['source_handoff']=env.get('NORTHLIGHT_TEST_NORMAL_SOURCE')=='1'
report['source_lookup_reference']=env.get('NORTHLIGHT_TEST_NORMAL_SOURCE_LOOKUP')=='1'
report['timing']['fixed_pixel']=args.timing_fixed_pixel
report['timing']['capture_hazard']=args.timing_capture_hazard
(out/'validation.json').write_text(json.dumps(report,indent=2)+'\n')
