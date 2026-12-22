#!/usr/bin/env python3
# northlight-test: requires=zig
"""The Vulkan tracker and its linked table list every D3D9 settings key the layer follows, each layer extra and each keyless
family, with a known family and status (tests/vklayer_parity_inventory.cpp)."""
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

exe = fp.output_dir() / ('vklayer-parity-inventory' + ('.exe' if sys.platform == 'win32' else ''))
includes = []
for name in ('settings', 'core', 'proxy', 'sky', 'world', 'lights', 'gi', 'generated', 'stream', 'replay', 'gamedata',
             'shadows', 'water', 'overlay'):
    includes += ['-I', str(fp.SRC / name)]
includes += ['-I', str(fp.REPO / 'tideglass' / 'src')]
subprocess.run([str(fp.zig()), 'c++', '-std=c++17', '-O1', '-Wall', '-Wextra', '-Werror', *includes,
                str(fp.TESTS / 'vklayer_parity_inventory.cpp'), '-o', str(exe)],
               env=fp.zig_env(), check=True)
tracker = fp.REPO / 'docs' / 'x64-vulkan-parity.md'
result = subprocess.run([str(exe), str(tracker)], capture_output=True, text=True)
print(result.stdout, end='')
print(result.stderr, end='', file=sys.stderr)
if result.returncode:
    sys.exit(result.returncode)


# A linked row must participate in the schema comparison just as an inline row did.
with TemporaryDirectory(dir=fp.output_dir()) as folder:
    control = Path(folder) / tracker.name
    control.write_bytes(tracker.read_bytes())
    table = tracker.with_name('vulkan.parity.keys.md')
    contents = table.read_text(encoding='utf-8')
    row = re.search(r'^\| `([^`]+)` \|', contents, re.M)
    if not row:
        sys.exit('FAIL: no settings row available for the inventory control')
    changed = contents[:row.start(1)] + 'UnexpectedInventoryKey' + contents[row.end(1):]
    control.with_name(table.name).write_text(changed, encoding='utf-8')
    bad = subprocess.run([str(exe), str(control)], capture_output=True, text=True)
    if (bad.returncode != 1 or f'key table is missing `{row[1]}`' not in bad.stdout or
            'key table has unexpected `UnexpectedInventoryKey`' not in bad.stdout):
        sys.exit('FAIL: the key inventory did not detect the changed row in the linked table')

# Every key the layer marks "running" must be read somewhere in the layer: the key name (case-insensitive, so `aoStrength` counts for
# `AOStrength`) appears in a src/vklayer source other than the allow-list itself. A key that nothing reads would show a live toggle
# on the panel that does nothing, and the tracker would certify it as running.
fields_header = fp.SRC / 'vklayer' / 'layer_settings_fields.h'
block = re.search(r'running\(\) \{.*?keys = \{(.*?)\};', fields_header.read_text(encoding='utf-8'), re.S)
if not block:
    print('FAIL: cannot find running() in layer_settings_fields.h')
    sys.exit(1)
running = re.findall(r'"(\w+)"', block.group(1))
sources = [p for p in (fp.SRC / 'vklayer').rglob('*') if p.suffix in ('.h', '.cpp', '.inl') and p != fields_header]
text = '\n'.join(p.read_text(encoding='utf-8', errors='replace') for p in sources)
unread = [k for k in running
          if not re.search(r'\b%s\b' % re.escape(k), text, re.I)]
for key in unread:
    print('FAIL: running key `%s` is not read anywhere in src/vklayer (mark it not built: remove it from running())' % key)
if unread:
    sys.exit(1)
print('vklayer running keys: %d, all read by the layer' % len(running))
