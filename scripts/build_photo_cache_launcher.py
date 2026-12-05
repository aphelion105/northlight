"""Build the optional Windows Photo Mode launcher for both client architectures."""
import argparse
from pathlib import Path
import subprocess
import sys
from zipfile import ZIP_DEFLATED, ZipFile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import northlight_paths as fp


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--package", type=Path, help="write the optional Windows Photo Mode ZIP")
    args = parser.parse_args()
    outputs = {}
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
        outputs[f"{arch}/{executable.name}"] = executable
        print(executable)

    if args.package:
        profile = ROOT / "renderer/windows-package/profiles/ratchet-quality-environment"
        args.package.parent.mkdir(parents=True, exist_ok=True)
        with ZipFile(args.package, "w", ZIP_DEFLATED) as archive:
            for name in ("README.md", "northlight-quality.ini"):
                archive.write(profile / name, name)
            for name, executable in outputs.items():
                archive.write(executable, name)
        print(args.package)


if __name__ == "__main__":
    main()
