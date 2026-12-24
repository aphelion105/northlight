#!/usr/bin/env python3
# northlight-test:
"""Compact archives preserve every byte and reject broken references/unsafe paths."""
import hashlib
import json
from pathlib import Path
import struct
import sys
import tempfile
from unittest import mock
import zipfile
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
fp.use_source_modules()
from capture_files import pack, unpack, read_bytes, MAGIC, BLOBS, CaptureInput


def rejects(fn):
    try:
        fn()
    except (ValueError, OSError, zipfile.BadZipFile):
        return
    raise AssertionError('Invalid capture accepted')


with tempfile.TemporaryDirectory(dir=fp.output_dir()) as folder:
    root = Path(folder)
    source = root / 'old'
    source.mkdir()
    image = struct.pack('<5I', 0x31524746, 32, 32, 21, 4) + bytes(range(256)) * 16
    expected = {f'capture-1-{i}.fgr': image for i in range(24)}
    expected.update({'capture-1-vs.bin': b'bytecode', 'capture-1-ps.bin': b'bytecode',
                     'capture-1-state.f32': b'\0' * 32, 'capture-1-inputs.jsonl': b'{"event":"end"}\n'})
    for name, data in expected.items():
        (source / name).write_bytes(data)
    before = {p.name: p.read_bytes() for p in source.iterdir()}
    report = pack(source, root / 'compact.zip')
    assert report['duplicate_binary_files'] == 24
    with zipfile.ZipFile(root / 'compact.zip') as archive:
        blobs = [n for n in archive.namelist() if n.startswith(BLOBS + '/')]
        assert len(blobs) == 3
        assert sum(archive.getinfo(n).file_size for n in blobs) == len(image) + 8 + 32
        archive.extractall(root / 'compact')  # Only this test's own generated safe archive.
    for name, data in expected.items():
        assert read_bytes(root / 'compact' / name) == data
    unpack(root / 'compact.zip', root / 'restored')
    unpack(root / 'compact', root / 'restored-folder')
    unpack(source, root / 'restored-raw')
    pack(root / 'compact.zip', root / 'repacked.zip')
    unpack(root / 'repacked.zip', root / 'restored-repacked')
    # Intercept the method used by unpack. Older pathlib caches os.rename at import time.
    real_rename, held = Path.rename, []

    def rename_while_held(old, new):
        if held:
            return real_rename(old, new)
        held.append(old)
        with open(next(p for p in Path(old).rglob('*') if p.is_file())):   # as a file watcher would
            return real_rename(old, new)
    with mock.patch.object(Path, 'rename', rename_while_held):
        unpack(source, root / 'restored-held')
    assert held
    for target in ('restored', 'restored-folder', 'restored-raw', 'restored-repacked', 'restored-held'):
        assert {p.relative_to(root / target).as_posix(): p.read_bytes() for p in (root / target).rglob('*') if p.is_file()} == expected
    assert {p.name: p.read_bytes() for p in source.iterdir()} == before
    rejects(lambda: pack(source, source / 'inside.zip'))
    rejects(lambda: unpack(source, root / 'restored'))
    for index, name in enumerate(('../escape', '/absolute', 'C:/escape', 'a/../b')):
        bad = root / f'bad-{index}.zip'
        with zipfile.ZipFile(bad, 'w') as archive:
            archive.writestr(name, b'bad')
        rejects(lambda: unpack(bad, root / f'bad-out-{index}'))
    for index, payload in enumerate((MAGIC + b'../escape 1\n', MAGIC + b'a' * 64 + b' 999999999999\n',
                                     MAGIC + b'a' * 64 + b' 1\n')):
        bad = root / f'ref-{index}.zip'
        with zipfile.ZipFile(bad, 'w') as archive:
            archive.writestr('image.fgr', payload)
            if index == 2:
                archive.writestr(BLOBS + '/' + 'a' * 64, b'x')
        rejects(lambda: unpack(bad, root / f'ref-out-{index}'))
        assert not (root / f'ref-out-{index}').exists()
    duplicate = root / 'duplicate.zip'
    with zipfile.ZipFile(duplicate, 'w') as archive:
        archive.writestr('file.bin', b'one')
        archive.writestr('FILE.bin', b'two')
    rejects(lambda: CaptureInput(duplicate))
    # Native trace references share one list, even inside a zipped session.
    trace = root / 'trace'
    (trace / BLOBS).mkdir(parents=True)
    digest = hashlib.sha256(image).hexdigest()
    (trace / BLOBS / digest).write_bytes(image)
    index = trace / 'capture-7-native-trace.refs'
    filenames = ['capture-7-native-trace-1-vs.bin', 'capture-7-native-trace-2-vs-constants.f32']
    rows = [f'{name} {digest} {len(image)}\n'.encode() for name in filenames]
    contents = b'NLCTRACE1\n' + b''.join(rows) + b'END 2\n'
    index.write_bytes(contents)
    assert all(read_bytes(trace / name) == image for name in filenames)
    with zipfile.ZipFile(root / 'trace.zip', 'w') as archive:
        for path in (index, trace / BLOBS / digest):
            archive.write(path, 'session/' + path.relative_to(trace).as_posix())
    pack(trace, root / 'trace-repacked.zip')
    for i, src in enumerate((trace, root / 'trace.zip', root / 'trace-repacked.zip')):
        restored = root / f'trace-out-{i}'
        unpack(src, restored)
        if i == 1:
            restored /= 'session'
        assert {p.name: p.read_bytes() for p in restored.iterdir()} == dict.fromkeys(filenames, image)
    (trace / filenames[0]).write_bytes(image)
    rejects(lambda: CaptureInput(trace))
    (trace / filenames[0]).unlink()
    for invalid in (contents[:-1], contents.replace(b'END 2', b'END 1'), contents.replace(rows[1], rows[0]),
                    contents.replace(b'capture-7-', b'../'), contents.replace(b'capture-7-', b'capture-9-'),
                    contents.replace(digest.encode(), b'bad')):
        index.write_bytes(invalid)
        rejects(lambda: CaptureInput(trace))
    index.write_bytes(contents)
    (trace / BLOBS / digest).write_bytes(image[::-1])
    rejects(lambda: unpack(trace, root / 'corrupt-trace'))
    (fp.output_dir() / 'capture-files.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
print('CAPTURE_FILES_PASS legacy compact zip folder roundtrip corruption traversal immutable_input')
