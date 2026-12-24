#!/usr/bin/env python3
"""Compile the shared D3D9 renderer/ImGui objects once per test run for D3D9 GPU fixtures."""
import os
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

COMMON_SOURCES = (
    'world_gi.cpp',
    'world_mesh_plan.cpp',
    'static_shadow_scene.cpp',
    'settings_overlay.cpp',
    'settings_panel.cpp',
    'imgui.cpp',
    'imgui_draw.cpp',
    'imgui_tables.cpp',
    'imgui_widgets.cpp',
    'imgui_impl_dx9.cpp',
)


def common_inputs(target=None):
    """Return the prebuilt static archive from shared-build when target matches, else the source list."""
    want_target = target or fp.zig_target()
    if shared := os.environ.get('NORTHLIGHT_TEST_SHARED_BUILD'):
        shared_dir = Path(shared)
        archive = shared_dir / 'libd3d9_gpu_common.a'
        target_file = shared_dir / 'target.txt'
        if archive.is_file() and target_file.is_file() and target_file.read_text(encoding='ascii').strip() == want_target:
            return [archive]
    return [fp.src(s) for s in COMMON_SOURCES]


if __name__ == '__main__':
    out = fp.output_dir()
    out.mkdir(parents=True, exist_ok=True)
    target = fp.zig_target()
    archive = out / 'libd3d9_gpu_common.a'
    fp.build_fixture(
        [
            fp.zig(), 'c++', '-target', target, '-std=c++17', '-O2', '-UNDEBUG',
            '-Wno-microsoft-exception-spec', '-DIMGUI_USER_CONFIG="northlight_imconfig.h"',
            *fp.test_include_flags(),
            *(fp.src(s) for s in COMMON_SOURCES),
            '-o', archive,
        ],
        log=out / 'compile.log',
        timeout=600,
    )
    (out / 'target.txt').write_text(target + '\n', encoding='ascii')
