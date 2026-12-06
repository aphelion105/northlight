"""Client shader hashes a test depends on, kept in tests/<test>.hashes.json.

Each entry names its asset by a stable identity: BLS file, variant index and the
variant's flag triple. Clients differ in compiled bytecode (so in hash) but not in
that identity. `resolve` checks the stored hash against the client; on a mismatch it
returns the matching client's hash and records the resolved manifest in the test output. Zero or several matches fail with the candidates listed.
Call after northlight_paths.use_source_modules().
"""
import json
from pathlib import Path


def resolve(test_file, assets):
    import northlight_paths as fp
    from extract_signatures import variants, fnv1a64
    path = Path(test_file).with_suffix('.hashes.json')
    doc = json.loads(path.read_text(encoding='utf-8'))
    rows, changed = {}, False
    for name, entry in doc['hashes'].items():
        asset, index, flags = entry['asset'], entry['variant_index'], entry['variant_flags']
        if asset not in rows:
            rows[asset] = [(i, list(f), fnv1a64(c)) for i, f, c in variants(assets.read(asset))]
        old = int(entry['hash'], 16)
        found = [h for i, f, h in rows[asset] if i == index and f == flags]
        if len(found) != 1:
            same = [f'#{i} flags={f} hash={h:#018x}' for i, f, h in rows[asset] if i == index or f == flags]
            raise SystemExit(f'{path.name}: {name}: {len(found)} variants of {asset} match index {index} flags {flags} '
                             f'(stored hash {entry["hash"]}); candidates: ' + '; '.join(same[:20]))
        if found[0] == old:
            continue
        entry['hash'] = f'{found[0]:#018x}'
        changed = True
        print(f'{path.name}: {name} ({asset} variant {index}) hash {old:#018x} -> {entry["hash"]}', flush=True)
    if changed:
        output = fp.output_dir() / path.name
        output.parent.mkdir(parents=True, exist_ok=True)
        with output.open('w', encoding='utf-8', newline='\n') as f:
            f.write(json.dumps(doc, indent=2) + '\n')
    return {name: int(entry['hash'], 16) for name, entry in doc['hashes'].items()}
