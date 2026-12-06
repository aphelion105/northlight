"""Build the internal Windows Photo Mode launcher for both client architectures."""
import argparse
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import northlight_paths as fp


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.parse_args()
    source = ROOT / "scripts" / "photo_cache_launcher.cpp"
    for arch, target in (("x86", "x86-windows-gnu"), ("x64", "x86_64-windows-gnu")):
        folder = fp.output_dir() / "photo-cache-launcher" / arch
        folder.mkdir(parents=True, exist_ok=True)
        executable = folder / "northlight-photo-launch.exe"
        subprocess.run(
            [fp.zig(), "c++", "-std=c++17", "-Os", "-s", "-target", target,
             "-municode", source, "-o", executable],
            cwd=ROOT, env=fp.zig_env(), check=True,
        )
        print(executable)


if __name__ == "__main__":
    main()
