# northlight-test: requires=windows-exe,zig
"""Use the Windows Zig branch of the shared surface admission checks."""
from pathlib import Path
import subprocess
import sys

subprocess.run([sys.executable, str(Path(__file__).with_name('test_surface_memory_admission.py'))], check=True)
