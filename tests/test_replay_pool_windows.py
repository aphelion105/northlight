# northlight-test: requires=windows-exe,zig
"""Exercise the D3D9 replay pool with both Windows pointer sizes."""
from pathlib import Path
import subprocess
import sys

oracle = Path(__file__).with_name('test_model_replay_pool.py')
for flags in ([], ['--x64']):
    subprocess.run([sys.executable, str(oracle), '--zig', *flags], check=True)
