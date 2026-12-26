"""Supply the same optional EXEs to all three x64 image tests."""
import os
from pathlib import Path


def client_inputs(arguments):
    """Preserve direct command lines. The test runner can supply a path list."""
    if arguments or "NORTHLIGHT_X64_CLIENTS" not in os.environ:
        return arguments
    clients = []
    for item in os.environ["NORTHLIGHT_X64_CLIENTS"].split(os.pathsep):
        if not item.strip():
            raise ValueError("Empty path in NORTHLIGHT_X64_CLIENTS")
        source = (Path(__file__).resolve().parents[1] / item).resolve()
        if not source.exists():
            raise FileNotFoundError(f"Missing x64 client path: {source}")
        if source.is_dir():
            paths = [source / "WowClient64.exe"] if (source / "WowClient64.exe").is_file() else sorted(
                source.glob("*/WowClient64.exe"))
            if not paths:
                raise FileNotFoundError(f"No WowClient64.exe in {source} or its immediate subdirectories")
        else:
            paths = [source]
        for path in paths:
            if not path.is_file() or path.suffix.lower() != ".exe":
                raise ValueError(f"Expected an x64 client executable at {path}")
            if path not in clients:
                clients.append(path)
    print(f"Checking {len(clients)} x64 client images as data", flush=True)
    return clients
