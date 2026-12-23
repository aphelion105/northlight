#!/usr/bin/env python3
# northlight-test: requires=windows-exe,windows-gpu,zig,dll
"""Load the production DLL in isolated hosts: valid resources and native fallback on failure."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
fp.use_source_modules()
import os
import shutil
import subprocess
import argparse
import build_renderer_assets as assets

out = fp.output_dir()
parser = argparse.ArgumentParser()
parser.add_argument('--factory-only', action='store_true',
                    help='Verify backend selection and asset loading without creating a display device')
parser.add_argument('--x64', action='store_true')
parser.add_argument('--legacy-target', action='store_true', help='Exercise the x86 DXVK legacy render target before and after Reset')
parser.add_argument('--x86-on12', action='store_true', help='Use the 32-bit D3D9On12 comparison build')
backends = parser.add_mutually_exclusive_group()
backends.add_argument('--dxvk', type=Path, help='DXVK d3d9.dll matching the host architecture')
backends.add_argument('--dxvk2', type=Path, help='DXVK 2 d3d9.dll matching the host architecture')
parser.add_argument('--classic-hdr', action='store_true', help='Use classic D3D9 and the DXGI readback path for HDR')
parser.add_argument('--direct', action='store_true', help='Disable CommandStream for native D3D9 or the legacy target test')
parser.add_argument('--hdr', action='store_true', help='Verify direct scRGB output on the current Windows HDR display')
parser.add_argument('--hdr10', action='store_true', help='With --hdr, require HDR10 Rec.2020/PQ presentation')
parser.add_argument('--gpu-transfer', action='store_true', help='Require native D3D9On12 HDR presentation without CPU readback')
parser.add_argument('--dxvk-engine-workaround', action='store_true', help='Require the packaged DXVK instance-name workaround')
args = parser.parse_args()
dxvk_path = args.dxvk or args.dxvk2
backend_name = 'dxvk2' if args.dxvk2 else 'dxvk'
backend_dll = backend_name + '_d3d9.dll'
x64 = args.x64
if args.legacy_target and (x64 or not args.dxvk or args.factory_only or args.hdr):
    parser.error('--legacy-target requires an x86 SDR device and --dxvk')
if x64 and args.x86_on12:
    parser.error('Choose one standalone build')
if args.classic_hdr and (not args.hdr or dxvk_path or args.gpu_transfer):
    parser.error('--classic-hdr requires native --hdr with CPU transfer')
if args.direct and dxvk_path and not args.legacy_target:
    parser.error('--direct requires native D3D9')
if dxvk_path and args.x86_on12:
    parser.error('--x86-on12 requires native D3D9')
if args.hdr10 and not args.hdr:
    parser.error('--hdr10 requires --hdr')
if args.gpu_transfer and (not args.hdr or dxvk_path):
    parser.error('--gpu-transfer requires native --hdr')
if args.dxvk_engine_workaround and not dxvk_path:
    parser.error('--dxvk-engine-workaround requires --dxvk or --dxvk2')
if args.factory_only and (args.hdr or args.direct or args.dxvk_engine_workaround):
    parser.error('--factory-only cannot check device or presentation options')
standalone = x64 or args.x86_on12
dll = fp.out()/('x64-proxy' if x64 else 'x86-on12-proxy')/'d3d9.dll' if standalone else fp.dll()
target = 'x86_64-windows-gnu' if x64 else 'x86-windows-gnu'
exe = out/'host.exe'
subprocess.run([str(fp.zig()), 'c++', '-target', target, '-std=c++17', '-O2', '-UNDEBUG',
                str(fp.TESTS/'renderer_assets_dll.cpp'), '-luser32', '-o', str(exe)], env=fp.zig_env(), check=True)
bundle_path = dll.with_name(assets.FILENAME) if standalone else assets.built_path(dll)
if dll.name.lower() == 'd3d9.dll' and not bundle_path.is_file():
    bundle_path = dll.with_name(assets.FILENAME)
bundle = bundle_path.read_bytes()
assets.verify_pair(dll.read_bytes(), bundle)
cases = [('valid', bundle, out/'valid'), ('missing', None, out/'missing'),
         ('damaged', bundle[:-1]+bytes([bundle[-1]^1]), out/'damaged')]
if x64:
    # Keep the installer marker even though actual startup messages now use UTF-8.
    assert b'PROXY module=%ls root=%ls' in dll.read_bytes()
    cases.append(('valid', bundle, out/'valid-\u0416\u6d77'))
for name, content, folder in cases:
    folder.mkdir(exist_ok=True)
    shutil.copy2(exe, folder/'host.exe')
    shutil.copy2(dll, folder/'d3d9.dll')
    config = '[Renderer]\n'
    if dxvk_path:
        shutil.copy2(dxvk_path, folder/backend_dll)
        config += f'Backend={backend_name}\nBackendPath={backend_dll}\n'
    elif not x64:
        config += 'Backend=native\n'
    if args.dxvk_engine_workaround:
        config += 'DxvkEngineNameWorkaround=1\n'
    (folder/'northlight-quality.ini').write_text(f'[Quality]\nCommandStream={int(not args.direct)}\nDiagnostics=1\nMemMap={int(args.legacy_target)}\n')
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
    command = [str(folder/'host.exe')]
    if args.factory_only:
        command.append('--factory-only')
    elif name == 'valid' and args.legacy_target:
        command.append('--legacy-target')
    subprocess.run(command, cwd=folder, check=True, timeout=60)
    log = (folder/'northlight-renderer.log').read_text(encoding='utf-8', errors='replace')
    if name == 'valid' and args.legacy_target:
        assert 'A4R4G4B4 -> A8R8G8B8' in log and 'dead create CreateTexture' not in log
        assert 'MEMMAP summary ' in log
        assert 'Cannot create texture' not in (folder/'host_d3d9.log').read_text(errors='replace')
    if x64:
        host, proxy = folder.resolve()/'host.exe', folder.resolve()/'d3d9.dll'
        assert f'HOST exe={host} module={proxy}'.casefold() in log.casefold()
        assert f'PROXY module={proxy} root={folder.resolve()}'.casefold() in log.casefold()
    line = next(line for line in log.splitlines() if 'RESOURCES NORTHLIGHT_ASSETS_V1:' in line)
    assert ('loaded=1' in line) == (name == 'valid'), line
    backend = next(line for line in log.splitlines() if line.startswith('BACKEND selected='))
    if dxvk_path:
        expected_path = folder.resolve() / backend_dll
        assert ' runtime=non-DXVK ' not in backend and f' rules={backend_name} ' in backend, backend
    else:
        expected_path = Path(os.environ['SystemRoot']) / 'System32' / 'd3d9.dll'
        assert ' runtime=non-DXVK rules=native ' in backend, backend
    assert backend.casefold().startswith(f'BACKEND selected={expected_path} runtime='.casefold()), backend
    assert ' fallback=0' in backend, backend
    if name != 'valid':
        assert 'native rendering retained' in log, log
    if args.factory_only:
        print('PASS DLL factory and resource loading:', name)
        continue
    assert ('CSTREAM active gameTid=' in log) == (name == 'valid' and not args.direct), log
    if name == 'valid' and not args.direct:
        assert 'CSTREAM RESET end' in log and 'ran=1 result=0x00000000' in log, log
    if x64:
        assert 'NORTHLIGHT X64 D3D9: live 12340 memory and hooks disabled' in log
        assert ('CreateDevice HRESULT=0x00000000' in log) == (name == 'valid')
        if dxvk_path:
            assert 'X64 D3D9 passthrough' not in log
    if not args.hdr and not dxvk_path and name == 'valid' and 'INTZ=1 RESZ=0 floatRT=1 SM3=1 MSAA=0' in log:
        assert log.count(('X64' if x64 else 'X86') + ' native depth INTZ=1') == 2, log
        assert 'HDR experimental requested=0 active=0' in log and 'D3D9 device wrapped.' in log, log
    if args.hdr and name == 'valid':
        assert log.count(f'HDR experimental requested=1 active=1 stream={int(not args.direct)}') >= 2, log
        if args.hdr10:
            assert 'mode=HDR10' in log, log
        if dxvk_path:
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
        major = 2 if args.dxvk2 else 3
        assert f'DXVK{major} engine-name instance original=DXVK replacement=Northlight result=0' in log, log
        if args.dxvk2:
            assert 'engine-name=1 present-wait=0' in log, log
    print('PASS DLL resource startup:', name)
