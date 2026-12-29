#!/usr/bin/env python3
# northlight-test: requires=zig
"""Execute the production HDR boundary methods with a CPU-only colour ownership mock."""

from source_units import source_text
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

source = source_text(fp.src('renderer.cpp'))
start = source.index('    bool orthographicUiGeometry(){')
inputs_end = source.index('    void armUiDrawDiagnostic()', start)
resume = source.index('    HRESULT hdrResumeWorld()', inputs_end)
end = source.index('    bool hdrScreenshot(', resume)
methods = source[start:inputs_end] + source[resume:end]
boundary_start = source.index('    void rememberUiTextVs(){')
boundary_end = source.index('    HRESULT hdrLogicalCopy(', boundary_start)
methods = source[boundary_start:boundary_end] + methods
copy_start = source.index('    HRESULT hdrCopyResult(')
copy_result = source[copy_start:source.index('    void hdrBoundaryLog(', copy_start)]
identity_start = source.index('    bool uiTextVs(')
methods += source[identity_start:source.index('\n', identity_start)] + '\n'
sky_start = source.index('    bool hdrSkyAdmission(){')
sky_end = source.index('    template<class Draw> void hdrReplaySky', sky_start)
methods += source[source.index('    bool hdrSkyEnabled()const{'):source.index('    bool hdrSkyDraw(){')]
methods += source[sky_start:sky_end]
spell = fp.src('spell_layer.h').read_text()
start = spell.index('inline bool isRenderTargetTexture(')
end = spell.index('\nenum class DrawType:', start)
texture_test = 'namespace NorthlightSpellLayer {\n' + spell[start:end] + '\n}\n'
shader_reads = source[source.index('    bool needsShaderReads()const{'):source.index('    const NorthlightShaderReads::ReadSet* spellReads(')]
assert '||hdr.nativeOutput||' in shader_reads
assert '||(hdr.supportsSubmission()&&hdr.dxvk)||' in shader_reads
assert source.count('if(needsShaderReads())shaderReads[static_cast<void*>(*out)]=NorthlightShaderReads::scan(') == 2
draw_hook = source[source.index('    template<class Capture,class Draw> HRESULT drawHook('):]
assert draw_hook.index('const HRESULT resumed=hdrResumeWorld();if(FAILED(resumed))return resumed;') < draw_hook.index('prepareDrawImpl(')
runs = []
with tempfile.TemporaryDirectory(prefix='northlight-hdr-boundary-') as tmp:
    root = Path(tmp)
    (root / 'hdr_boundary_texture.h').write_text(texture_test)
    (root / 'hdr_boundary_copy.h').write_text(copy_result)
    for label, flags, production in [
        ('optimized', ['-O2'], methods),
        ('sanitizers', ['-O1', '-g', '-fsanitize=address,undefined', '-fno-omit-frame-pointer'], methods),
        ('before-fix', ['-O2', '-DNORTHLIGHT_HDR_BOUNDARY_COUNTERFACTUAL'], methods.replace('&&hdrUiInputs()', '')),
        ('before-sky-fix', ['-O2'], methods.replace('return hdrSkyValid||hdrSkyDraw();', 'return hdrSkyValid;')),
        ('before-name-fix', ['-O2'], methods.replace('if(linear)rememberUiTextVs();', '')),
        ('before-sdr-name-fix', ['-O2'], methods.replace('if(nameMask.armed())extensionWork("UI text identity",[&]{rememberUiTextVs();});', '')),
        ('before-resume-fix', ['-O2'], methods.replace('if(!hdr.active||!hdrUiPhase||applied||!hdrBackTarget())return S_OK;', 'return S_OK;')),
    ]:
        (root / 'hdr_boundary_methods.h').write_text(production)
        if os.name == 'nt' and label == 'sanitizers':
            continue  # Sanitizers remain exercised by the Linux/WSL invocation.
        exe = root / (label + ('.exe' if os.name == 'nt' else ''))
        compiler = [str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu'] if os.name == 'nt' else ['clang++']
        command = [*compiler, '-std=c++17', '-Wall', '-Wextra', '-Werror', '-UNDEBUG', *flags,
                   '-I', str(root), *fp.test_include_flags(), str(fp.TESTS / 'test_hdr_boundary.cpp'), '-o', str(exe)]
        subprocess.run(command, env=fp.zig_env() if os.name == 'nt' else None, check=True)
        run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
        if label == 'before-sky-fix':
            assert run.returncode != 0 and 'f.hdrSkyAdmission()' in run.stderr, run.stdout + run.stderr
            print(label, 'expected first-sky admission assertion failed')
            runs.append(dict(label=label, expected_failure=True))
            continue
        if label in ('before-name-fix', 'before-sdr-name-fix'):
            assert run.returncode != 0 and 'f.uiTextVs(' in run.stderr, run.stdout + run.stderr
            print(label, 'expected floating-name shader assertion failed')
            runs.append(dict(label=label, expected_failure=True))
            continue
        if label == 'before-resume-fix':
            assert run.returncode != 0 and '!f.hdrUiPhase' in run.stderr, run.stdout + run.stderr
            print(label, 'expected early-text/world scene ownership assertion failed')
            runs.append(dict(label=label, expected_failure=True))
            continue
        assert run.returncode == 0, run.stdout + run.stderr
        print(label, run.stdout.strip())
        runs.append(dict(label=label, output=run.stdout.strip()))
(fp.output_dir() / 'hdr-boundary-validation.json').write_text(json.dumps(dict(
    scope='Production HDR draw/admission methods and texture usage predicate; mock device, no GPU or game.',
    limitation='An intentional logical legacy read after genuine atlas UI still sees the pre-UI legacy scene; this check prevents scene passes from triggering that migration.',
    runs=runs), indent=2) + '\n')
