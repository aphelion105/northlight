#!/usr/bin/env python3
# northlight-test: requires=zig,vulkan-headers
"""Exercise per-primary Vulkan LUT and neutral image uploads with a recording-only device."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer


def section(source, first, after):
    start = source.index(first)
    return source[start:source.index(after, start)]


host = fp.src('effect_host.inl').read_text(encoding='utf-8')
state = fp.src('vklayer_device_state.inl').read_text(encoding='utf-8')
grade = fp.src('regional_appearance.inl').read_text(encoding='utf-8')
lighting = fp.src('world_lighting.inl').read_text(encoding='utf-8')
out = fp.output_dir()
(out / 'grade_upload_state.inc').write_text('\n'.join([
    section(state, 'struct HostTarget {', 'struct HostImmutableTexture {'),
    'struct Device; struct HostFrame {',
    section(state, '    struct UploadCompletion {', '    struct TerrainUpload {'),
    section(state, '    struct AppearanceUpload {', '    struct Fb {'),
    section(state, '    struct NeutralImage {', '    std::vector<Fb> framebuffers;'),
    'struct {struct {VkCommandBuffer owner{};} key;} world;',
    '};',
    section(grade, 'struct StockAppearanceLook {', 'StockAppearanceLook stockAppearanceLook('),
    section(grade, 'constexpr auto AppearanceLutFormat=', 'bool createStockAppearanceUpload('),
]), encoding='utf-8')
(out / 'grade_upload_code.inc').write_text('\n'.join([
    section(host, 'void HostFrame::UploadCompletion::restart(', '// A HostFrame has one fixed world extent.'),
    section(grade, 'void uploadStockAppearance(', 'void drawStockRegionalAppearance('),
    section(lighting, 'const HostTarget* worldLightingTexel(', 'const HostTarget* worldLightingNormals('),
]), encoding='utf-8')
exe = out / ('grade-upload' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-UNDEBUG',
                  '-I', out, '-I', layer.headers(None), *fp.test_include_flags(),
                  fp.TESTS / 'vklayer_grade_upload.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=20)
