#!/usr/bin/env python3
# northlight-test: requires=zig
"""Source-linked D3D9 command replay with the portable stream device."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.TESTS))
import test_command_stream as stream

# The engine releases every registered shader before it unloads d3d9.dll.
# The unit outline is compiled at runtime and bypasses the normal loader.
patch = (fp.SCRIPTS / 'integrations/wowdecomp/northlight-x64.patch').read_text(encoding='utf-8')
outline = patch.split('+++ b/Engine/Source/UnitOutline/UnitOutline.cpp', 1)[1].split('diff --git ', 1)[0]
assert 'm_shaderList[GxSh_Pixel].Insert(shader, "UnitOutlineEdge")' in outline
assert 'api == GxApi_D3d9 || api == GxApi_D3d9Ex' in outline

output = fp.output_dir()
output.mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(prefix='linked-stream-', dir=output) as tmp:
    root = Path(tmp)
    (root / 'd3d9_stub.h').write_text('#ifndef FALSE\n#define FALSE 0\n#endif\n' + stream.stub())
    (root / 'cs_generated.inc').write_text(stream.generated_cpp())
    stream.write_native_shadow_stub(root)
    exe = root / 'linked-stream.exe'
    target = ['-target', 'x86_64-windows-gnu'] if os.name == 'nt' else []
    subprocess.run([str(fp.zig()), 'c++', *target, '-std=c++17', '-O2', '-UNDEBUG', '-DNL_STUB',
                    '-DNORTHLIGHT_NATIVE_GX=1', '-pthread', '-I', tmp, *fp.test_include_flags(),
                    str(fp.TESTS / 'test_linked_stream.cpp'), '-o', str(exe)], env=fp.zig_env(), check=True)
    subprocess.run([str(exe)], check=True, timeout=60)
