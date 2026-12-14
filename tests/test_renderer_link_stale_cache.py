#!/usr/bin/env python3
# northlight-test: requires=zig
"""A Zig cache whose objects vanished (manifest hit, missing .obj) is cleared and the link retried."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
fp.use_source_modules()
import shutil
from unittest import mock
import build_renderer

out = fp.output_dir()/'stale cache'
shutil.rmtree(out, ignore_errors=True)
out.mkdir(parents=True)
first, second, dll = out/'first.cpp', out/'second.cpp', out/'result.dll'
second.write_text('extern "C" int second(){return 2;}\n')
command = [str(fp.zig()), 'c++', '-target', 'x86-windows-gnu', '-std=c++17', '-O2', '-shared',
           str(first), str(second), '-o', str(dll)]
env = fp.zig_env()
local = out/'local cache'
env['ZIG_LOCAL_CACHE_DIR'] = str(local)

def link(value):
    first.write_text(f'extern "C" int first(){{return {value};}}\n')
    with mock.patch.object(build_renderer.northlight_paths, 'out', return_value=out):
        build_renderer.link_renderer(command, env, dll)

link(1)
# Lose the cached object of the unchanged source; its manifest still reports a hit.
lost = [p.parent for p in (local/'o').glob('*/second.obj')]
assert lost, 'second.obj was not cached'
for folder in lost:
    shutil.rmtree(folder)
link(3)   # first.cpp changed, so Zig relinks and finds second.obj missing
assert dll.is_file() and dll.with_suffix('.pdb').is_file()
print('PASS stale Zig cache: missing cached object clears the cache and the link retries once')
