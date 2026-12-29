#!/usr/bin/env python3
# northlight-test: requires=cxx
"""Exercise the far static-sun rejection memo and terrain caster retry policy."""
import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root
import northlight_paths as fp
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
with tempfile.TemporaryDirectory(prefix='static-sun-rejection-', dir=fp.output_dir()) as temp:
    binary = Path(temp).resolve() / 'test'
    subprocess.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-O1', '-pthread', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    *fp.test_include_flags(), str(HERE / 'test_static_sun_rejection.cpp'), '-o', str(binary)], check=True)
    result = subprocess.run([str(binary)], cwd=temp, text=True, capture_output=True)
    print(result.stdout + result.stderr, end='')
    result.check_returncode()
