# northlight-test: requires=windows-exe,zig slow
"""Windows CPU upload ownership and static shadow cache lifecycle contracts."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
out.mkdir(parents=True, exist_ok=True)
cpp_specs = [
    ('test_world_mesh_plan', [fp.src('world_gi.cpp'), fp.src('world_mesh_plan.cpp')]),
    ('test_world_mesh_pages', [fp.src('world_gi.cpp'), fp.src('world_mesh_plan.cpp')]),
    ('test_world_mesh_page_gpu', []),
    ('test_static_shadow_gpu', [fp.src('world_gi.cpp')]),
    ('test_static_plan_job', [fp.src('world_gi.cpp'), fp.src('static_shadow_scene.cpp')]),
]
def run_cpp(spec):
    name, sources = spec
    exe = out / (name + '.exe')
    fp.build_fixture([fp.zig(), 'c++', '-target', 'x86-windows-gnu', '-std=c++17',
                      '-O2', '-UNDEBUG', '-Wall', '-Wextra', '-Werror', *fp.test_include_flags(),
                      fp.TESTS / (name + '.cpp'), *sources, '-o', exe])
    subprocess.run([str(exe)], check=True)
sub_cmds = [
    [sys.executable, str(fp.TESTS / 'test_upload_payload_release.py')],
    [sys.executable, str(fp.TESTS / 'test_mesh_buffer_store.py')],
    [sys.executable, str(fp.TESTS / 'test_replay_upload.py'), '--zig'],
]
with ThreadPoolExecutor(max_workers=4) as pool:
    futs = [pool.submit(run_cpp, spec) for spec in cpp_specs]
    futs += [pool.submit(subprocess.run, cmd, check=True) for cmd in sub_cmds]
    for f in futs:
        f.result()
