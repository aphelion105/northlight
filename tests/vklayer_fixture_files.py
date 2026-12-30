"""Build the Vulkan scene and give each layer fixture its own directory."""
import os
from shutil import copy2


def scene_command(fp, headers, exe):
    return [str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++23', '-O1', '-g0', '-Wall', '-Werror',
            '-I', str(headers), str(fp.TESTS / 'vklayer_gpu.cpp'), '-o', str(exe), '-lversion']


def stage_layer(source, target):
    target.mkdir(parents=True, exist_ok=True)
    dll = source / 'northlight.vulkan.dll'
    staged = target / dll.name
    if not staged.exists() or not staged.samefile(dll):
        # A previous direct run may have linked a different build. Never
        # overwrite through that link, even when the new volume cannot link.
        staged.unlink(missing_ok=True)
        try:
            os.link(dll, staged)
        except OSError:
            copy2(dll, staged)
    copy2(source / 'northlight.vulkan.manifest.json', target)
