#!/usr/bin/env python3
"""Export the client's ship and zeppelin models for water reflections; does not modify native assets.

Transports are game objects, so no map file places them and the scene builder never sees them. Each one gets
<output>/<display id>.fgs (FGS2 in object space); <output>/manifest.json lists what was written or skipped."""
import argparse, hashlib, json, re, sys
from pathlib import Path
sys.path[:0] = [str(Path(__file__).resolve().parents[1]), str(Path(__file__).resolve().parent)]  # repo root, renderer/
from world_scene_builder import Assets, Builder, string
from build_mount_emitters import dbc
import client_archives

IDENTITY = ((1, 0, 0), (0, 1, 0), (0, 0, 1))
SHIP = re.compile(r'\\transports\\|(gunship|pirate_?ship|_ship)[^\\]*\.wmo$', re.I)


def ship_displays(assets):
    """{display id: WMO path} of the moving transports among the game object displays."""
    rows, names = dbc(assets, 'gameobjectdisplayinfo', 19)
    paths = {row[0]: string(names, row[1]).replace('/', '\\') for row in rows}
    return {display: path for display, path in sorted(paths.items())
            if path.lower().endswith('.wmo') and SHIP.search(path)}


def export(builder, path, destination):
    """The hull with its default doodad set, in object space."""
    builder.reset()
    vertices, triangles, materials, root, refs = builder.wmo(path)
    builder.add_mesh((vertices, triangles, materials), IDENTITY, (0, 0, 0), 'wmo')
    builder.wmo_doodads(root, refs, 0, IDENTITY, (0, 0, 0))
    if not builder.triangles:
        raise ValueError('no triangles')
    builder.write_scene(destination)
    return {'vertices': len(builder.vertices), 'triangles': len(builder.triangles)}


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--output', type=Path, help='default: <client>/world-cache/transports')
    client_archives.add_arguments(p)
    args = p.parse_args()
    assets = Assets.from_args(args)
    output = args.output or assets.client / 'world-cache/transports'
    output.mkdir(parents=True, exist_ok=True)
    displays, failures = {}, {}
    try:
        ships, exported = ship_displays(assets), {}
        for display, path in ships.items():
            destination = output / f'{display}.fgs'
            try:
                if path.lower() in exported:
                    size, data = exported[path.lower()]
                    destination.write_bytes(data)
                else:
                    builder = Builder(assets)
                    size = export(builder, path, destination)
                    data = destination.read_bytes()
                    exported[path.lower()] = size, data
                displays[display] = {'path': path, 'sha256': hashlib.sha256(data).hexdigest(), 'bytes': len(data), **size}
                print(json.dumps({'transport': display, **size}), flush=True)
            except (ValueError, FileNotFoundError, IndexError) as exc:
                failures[display] = {'path': path, 'error': str(exc)}
        (output / 'manifest.json').write_text(json.dumps({
            'format': 'northlight-world-transports/1', 'displays': displays, 'failures': failures,
            'unsupported_assets': sorted(assets.unsupported), 'archive_fingerprint': assets.fingerprint()}, indent=2) + '\n')
    finally:
        assets.close()
    if ships and not displays:
        sys.exit('No ship model could be exported: ' + json.dumps(failures))


if __name__ == '__main__':
    main()
