#!/usr/bin/env python3
# northlight-test: requires=windows-gpu,zig,client shared-build=pipeline_device_build.py
"""Actual Device: F10/F11 CPU draw overhead, native pixels and worker pause/resume."""
from pathlib import Path
import argparse,hashlib,importlib.util,json,os,statistics,subprocess,sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from pipeline_device_build import build_device, device_rows
parser=argparse.ArgumentParser(__doc__);parser.add_argument('--allow-running-game',action='store_true',default=os.environ.get('NORTHLIGHT_TEST_ALLOW_RUNNING_GAME')=='1',help='Explicitly allow this independent stand to coexist with WoW')
args=parser.parse_args()

out=fp.output_dir()/'all-off';out.mkdir(parents=True,exist_ok=False)
spec=importlib.util.spec_from_file_location('all_off_guard',fp.TESTS/'validate_native_scene_trace.py');guard=importlib.util.module_from_spec(spec);spec.loader.exec_module(guard)
backend=Path(os.environ.get('NORTHLIGHT_TEST_D3D9',str(fp.client_root()/'renderer-backends/dxvk/dxvk_d3d9.dll')))
env={k:v for k,v in os.environ.items() if not k.startswith(('NORTHLIGHT_','DXVK_','TRACE_','RETRACE_','APITRACE_'))}
for key,name in [('TEMP','temp'),('TMP','temp'),('ZIG_LOCAL_CACHE_DIR','zig-local'),('ZIG_GLOBAL_CACHE_DIR','zig-global')]:
    (out/name).mkdir(exist_ok=True);env[key]=str(out/name)
(out/'dxvk.conf').write_text('dxvk.allowFse = False\nd3d9.presentInterval = 0\n',encoding='utf-8')
env.update(DISABLE_VULKAN_OBS_CAPTURE='1',DXVK_CONFIG='d3d9.customVendorId = 1002',DXVK_CONFIG_FILE=str(out/'dxvk.conf'),DXVK_LOG_PATH=str(out))
baseline=os.environ.get('NORTHLIGHT_PIPELINE_BASELINE');roots=[('current',fp.REPO)]+([('baseline',Path(baseline))] if baseline else [])
report={'pass':False,'game_launched':False,'actual_device':True,'allow_running_game':args.allow_running_game,'native_draw_stub_for_cpu_only':True,'actual_gpu_for_images':True,'commands':[],'timings':{}}
sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
inputs={str(p):sha(p) for p in [fp.TESTS/'pipeline_all_off_gpu.cpp',fp.src('renderer.cpp'),fp.src('world_renderer.h'),fp.src('quality_settings.h'),backend]}
report['inputs']=inputs;report['frame_timings']={}
def run(label,command,cwd):
    guard.processes(allow_game=args.allow_running_game);r=subprocess.run(list(map(str,command)),cwd=cwd,env=env,capture_output=True,text=True,timeout=300)
    (out/(label+'.log')).write_text(r.stdout+r.stderr,encoding='utf-8');report['commands'].append({'label':label,'exit_code':r.returncode});print(label,r.returncode,(r.stdout+r.stderr)[-2200:],flush=True);r.check_returncode();return r.stdout
try:
    for label,root in roots:
        options={}
        if label=='baseline':
            # Visibility only; baseline runtime code remains byte-for-byte unchanged.
            overlay=out/'baseline-access';overlay.mkdir()
            for name,marker in [('renderer.cpp','class Device final : public GuardedMirrorDevice {'),('world_renderer.h','class WorldRenderer {')]:
                (overlay/name).write_text((root/fp.src(name).relative_to(fp.REPO)).read_text(encoding='utf-8').replace(marker,marker+'\n    friend struct PipelineOffTest;',1),encoding='utf-8')
            includes=[str(root/Path(f).relative_to(fp.REPO)) if f!='-I' else f for f in fp.test_include_flags()]
            options=dict(root=root,source=fp.TESTS/'pipeline_all_off_gpu.cpp',
                         flags=['-DNORTHLIGHT_PIPELINE_BASELINE=1','-I',str(overlay),*includes])
        exe=out/(label+'.exe')
        guard.processes(allow_game=args.allow_running_game)
        try:
            build_device(exe,env,out/('compile-'+label+'.log'),**options)
        except subprocess.CalledProcessError as error:
            report['commands'].append({'label':'compile-'+label,'exit_code':error.returncode})
            raise
        report['commands'].append({'label':'compile-'+label,'exit_code':0})
    for repetition in range(2):
        for label,root in (roots if repetition%2==0 else roots[::-1]):
            settings=out/f'{label}-settings-{repetition}';settings.mkdir()
            (settings/'northlight-renderer.ini').write_text('[Renderer]\nSettingsOverlay=0\nExperimentalHDR=0\n',encoding='utf-8')
            output=run(f'{label}-{repetition}',[out/(label+'.exe'),backend,settings],settings)
            for row in device_rows(output,legacy=label=='baseline'):
                key={'ALL_OFF_CPU':'timings','ALL_OFF_FRAME_CPU':'frame_timings'}.get(row['kind'])
                if key:
                    report[key].setdefault(label,{}).setdefault(row['mode'],[]).append(float(row['ms']))
    report['median_ms']={label:{mode:statistics.median(values) for mode,values in modes.items()} for label,modes in report['timings'].items()}
    report['frame_median_ms']={label:{mode:statistics.median(values) for mode,values in modes.items()} for label,modes in report['frame_timings'].items()}
    report['pass']=True
finally:
    guard.processes(allow_game=args.allow_running_game);report['inputs_unchanged']=all(sha(Path(p))==v for p,v in inputs.items());report['pass']&=report['inputs_unchanged'];(out/'validation.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
print(json.dumps(report.get('median_ms',{})));assert report['pass']
