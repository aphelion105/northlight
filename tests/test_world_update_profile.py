# northlight-test: requires=windows-exe,zig
"""Run the retained DX9 world-update history without a GPU or game."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

out = fp.output_dir()
out.mkdir(parents=True, exist_ok=True)
exe = out / "world-history.exe"
subprocess.run([str(fp.zig()), "c++", "-target", "x86-windows-gnu", "-std=c++17",
                "-O2", "-UNDEBUG", "-Wall", "-Wextra", "-Werror", *fp.test_include_flags(),
                str(Path(__file__).with_suffix(".cpp")), "-o", str(exe)], env=fp.zig_env(), check=True)
subprocess.run([str(exe)], check=True)
