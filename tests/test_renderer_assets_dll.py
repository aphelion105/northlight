#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig,dll
"""Load the production DLL in isolated hosts: valid resources and native fallback on failure."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
fp.use_source_modules()
import shutil
import subprocess
import argparse
import build_renderer_assets as assets

out = fp.output_dir()
parser = argparse.ArgumentParser()
parser.add_argument('--x64', action='store_true')
parser.add_argument('--x86-on12', action='store_true', help='Use the 32-bit D3D9On12 comparison build')
parser.add_argument('--dxvk', type=Path, help='AMD64 DXVK d3d9.dll for the x64 device test')
parser.add_argument('--classic-hdr', action='store_true', help='Use classic D3D9 and the DXGI readback path for HDR')
parser.add_argument('--direct', action='store_true', help='Exercise native direct submission with CommandStream disabled')
parser.add_argument('--hdr', action='store_true', help='Verify direct scRGB output on the current Windows HDR display')
parser.add_argument('--hdr10', action='store_true', help='With --hdr, require HDR10 Rec.2020/PQ presentation')
parser.add_argument('--gpu-transfer', action='store_true', help='Require native D3D9On12 HDR presentation without CPU readback')
parser.add_argument('--dxvk-engine-workaround', action='store_true', help='Require DXVK 3 instance-name workaround')
args = parser.parse_args()
x64 = args.x64
if x64 and args.x86_on12:
    parser.error('Choose one standalone build')
if args.classic_hdr and (not args.hdr or args.dxvk or args.gpu_transfer):
    parser.error('--classic-hdr requires native --hdr with CPU transfer')
if args.direct and args.dxvk:
    parser.error('--direct requires native D3D9')
if args.dxvk and not x64:
    parser.error('--dxvk requires --x64')
if args.hdr10 and not args.hdr:
    parser.error('--hdr10 requires --hdr')
if args.gpu_transfer and (not args.hdr or args.dxvk):
    parser.error('--gpu-transfer requires native --hdr')
if args.dxvk_engine_workaround and not args.dxvk:
    parser.error('--dxvk-engine-workaround requires --dxvk')
standalone = x64 or args.x86_on12
dll = fp.out()/('x64-proxy' if x64 else 'x86-on12-proxy')/'d3d9.dll' if standalone else fp.dll()
target = 'x86_64-windows-gnu' if x64 else 'x86-windows-gnu'
exe = out/'host.exe'
subprocess.run([str(fp.zig()), 'c++', '-target', target, '-std=c++17', '-O2', '-UNDEBUG',
                str(fp.TESTS/'renderer_assets_dll.cpp'), '-luser32', '-o', str(exe)], env=fp.zig_env(), check=True)
bundle = (dll.with_name(assets.FILENAME) if standalone else assets.built_path(dll)).read_bytes()
assets.verify_pair(dll.read_bytes(), bundle)
for name, content in [('valid', bundle), ('missing', None), ('damaged', bundle[:-1]+bytes([bundle[-1]^1]))]:
    folder = out/name
    folder.mkdir(exist_ok=True)
    shutil.copy2(exe, folder/'host.exe')
    shutil.copy2(dll, folder/'d3d9.dll')
    config = '[Renderer]\n' if x64 else '[Renderer]\nBackend=native\n'
    if args.dxvk:
        shutil.copy2(args.dxvk, folder/'dxvk_d3d9.dll')
        config += 'Backend=dxvk\nBackendPath=dxvk_d3d9.dll\n'
    if args.dxvk_engine_workaround:
        config += 'DxvkEngineNameWorkaround=1\n'
    (folder/'northlight-quality.ini').write_text(f'[Quality]\nCommandStream={int(not args.direct)}\nDiagnostics=1\n')
    if args.hdr:
        config += 'ExperimentalHDR=1\nHDRPipelineVersion=2\n'
        if args.classic_hdr:
            config += 'NativeHDROn12=0\n'
        if args.hdr10:
            config += 'HDRColorSpace=1\n'
        (folder/'dxvk.conf').write_text('dxvk.allowFse = False\n')
    else:
        config += 'ExperimentalHDR=0\nHDRPipelineVersion=2\n'
    (folder/'northlight-renderer.ini').write_text(config)
    if content is not None:
        (folder/assets.FILENAME).write_bytes(content)
    else:
        (folder/assets.FILENAME).unlink(missing_ok=True)
    subprocess.run([str(folder/'host.exe')], cwd=folder, check=True, timeout=60)
    log = (folder/'northlight-renderer.log').read_text(errors='replace')
    line = next(line for line in log.splitlines() if 'RESOURCES NORTHLIGHT_ASSETS_V1:' in line)
    assert ('loaded=1' in line) == (name == 'valid'), line
    assert ('CSTREAM active gameTid=' in log) == (name == 'valid' and not args.direct), log
    if name == 'valid' and not args.direct:
        assert 'CSTREAM RESET end' in log and 'ran=1 result=0x00000000' in log, log
    if x64:
        assert 'NORTHLIGHT X64 D3D9: live 12340 memory and hooks disabled' in log
        assert ('rules=dxvk' if args.dxvk else 'rules=native') in log
        assert ('CreateDevice HRESULT=0x00000000' in log) == (name == 'valid')
        if args.dxvk:
            assert 'X64 D3D9 passthrough' not in log
    if not args.hdr and not args.dxvk and name == 'valid' and 'INTZ=1 RESZ=0 floatRT=1 SM3=1 MSAA=0' in log:
        assert log.count(('X64' if x64 else 'X86') + ' native depth INTZ=1') == 2, log
        assert 'HDR experimental requested=0 active=0' in log and 'D3D9 device wrapped.' in log, log
    if args.hdr and name == 'valid':
        assert log.count(f'HDR experimental requested=1 active=1 stream={int(not args.direct)}') >= 2, log
        if args.hdr10:
            assert 'mode=HDR10' in log, log
        if args.dxvk:
            dxvk_log = (folder/'host_d3d9.log').read_text(errors='replace')
            assert ('VK_COLOR_SPACE_HDR10_ST2084_EXT' if args.hdr10 else 'VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT') in dxvk_log, dxvk_log
        else:
            assert 'lifecycle=native-dxgi' in log
            assert log.count('HDR native DXGI Present') == 2, log
            assert log.count(('X64' if x64 else 'X86') + ' native depth INTZ=1') == 2, log
            if args.classic_hdr:
                assert log.count('transfer=D3D9 CPU readback') == 2, log
            if args.gpu_transfer:
                assert log.count(f'color={"HDR10" if args.hdr10 else "scRGB"} transfer=D3D9On12 GPU') == 2, log
    if args.dxvk_engine_workaround and name == 'valid':
        assert 'active-module-pinned engine-name=1' in log, log
        assert 'DXVK3 engine-name instance original=DXVK replacement=Northlight result=0' in log, log
    if name != 'valid':
        assert 'native rendering retained' in log
    print('PASS DLL resource startup:', name)
