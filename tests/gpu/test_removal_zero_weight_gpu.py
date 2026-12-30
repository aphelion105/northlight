# northlight-test: requires=windows-gpu,zig,client,d3d9
"""Exact current/frozen lighting history after eliding zero-weight texture reads."""
import os
import subprocess
import sys
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parents[2]), str(Path(__file__).resolve().parents[1])]
import northlight_paths as fp

out = fp.output_dir() / 'removal-zero-weight'
out.mkdir(parents=True, exist_ok=True)
reference = out / 'before.bin'
reference.write_bytes(subprocess.check_output([
    'git', 'show', 'f7458a536148ad7e86207796b2c14a680affe0d4:shaders/compiled/TemporalLightMerged.bin'], cwd=fp.REPO))
subprocess.run([sys.executable, str(fp.TESTS / 'gpu/test_removal_temporal_merge_gpu.py'),
                '--reference-fused', str(reference), '--candidate', str(fp.COMPILED / 'TemporalLightMergedZeroWeight.bin'), '--output', str(out / 'gpu')], check=True)
subprocess.run([sys.executable, str(fp.TESTS / 'gpu/test_removal_temporal_merge_gpu.py'),
                '--reference-fused', str(fp.COMPILED / 'TemporalLightMerged.bin'),
                '--candidate', str(fp.COMPILED / 'TemporalLightMergedNative.bin'),
                '--backend', str(Path(os.environ['SystemRoot']) / 'SysWOW64' / 'd3d9.dll'),
                '--output', str(out / 'native')], env={**os.environ, 'NORTHLIGHT_TEST_X64': '0'}, check=True)
