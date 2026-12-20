#!/usr/bin/env python3
"""Capture lines in the Vulkan layer's hooks are formatted only while capturing: an unguarded
record(cb,fmt(...)) builds a string on every hooked call."""
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
SOURCE = 'src/vklayer/vk_layer_northlight.cpp'
CALL = re.compile(r'\brecord\w*\(\s*\w+\s*,\s*fmt\(')
GUARD_LOOKBACK = 8


def unguarded(text):
    lines = text.splitlines()
    return [n + 1 for n, line in enumerate(lines)
            if CALL.search(line) and not any('capturing' in l for l in lines[max(0, n - GUARD_LOOKBACK):n + 1])]


def main():
    if len(sys.argv) > 1 and sys.argv[1] == '--head':
        text = subprocess.run(['git', 'cat-file', 'blob', f'HEAD:{SOURCE}'], cwd=ROOT, check=True,
                              capture_output=True).stdout.decode('utf-8', 'replace')
    else:
        text = (ROOT / SOURCE).read_text(encoding='utf-8', errors='replace')
    bad = unguarded(text)
    if bad:
        print(f'{SOURCE}: capture line formatted outside a capturing check at line(s) '
              + ', '.join(map(str, bad)))
        return 1
    print('vklayer capture formatting ok')
    return 0


sys.exit(main())
