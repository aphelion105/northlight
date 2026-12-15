"""Static gameobjects the server spawns (shop signs, notice boards, banners) as world-cache casters.

The map files hold terrain, WMOs and their doodads; a hanging shop sign is a gameobject the server places, so the
cache builder never saw it and its shadow existed only while the client drew it (docs/plans/
sign-static-shadows-20261214.md). This reads an AzerothCore checkout's base world SQL dump
(data/sql/base/db_world) and returns the spawns to place, per (map, tile x, tile y):

- generic gameobjects (type 5) on the four continents;
- not tied to a game event (holiday decorations would cast all year) and not pooled (one of a pool spawns);
- with a display model in GameObjectDisplayInfo.dbc.

Rows are read by column name from each file's CREATE TABLE. The updates folder is not applied: the base dump is the
server's world as of its last squash. Placement: the spawn position is the game-world translation, the stored
quaternion (rotation0..3 = x, y, z, w; all zero = a yaw of `orientation`) the rotation, the template size the scale.

The selected rows ship as server-spawns.tsv beside this file (data from AzerothCore, GPL-2.0: licenses/
azerothcore-spawns.txt), so a cache build needs no server checkout. Regenerate it with
`python renderer/server_spawns.py --server-core <AzerothCore checkout>`; a source is either that file or a checkout.
"""
import argparse
import hashlib
import math
from pathlib import Path

import instance_maps

SERVER_UID = 1 << 63   # instance uid flag: map placements use 32-bit MDDF uids and (WMO root << 32) | doodad index
GENERIC = 5
MAPS = {0: 'azeroth', 1: 'kalimdor', 530: 'expansion01', 571: 'northrend'}
TABLES = ('gameobject', 'gameobject_template', 'game_event_gameobject', 'pool_gameobject')
SHIPPED = Path(__file__).with_name('server-spawns.tsv')
COLUMNS = ('guid', 'map', 'displayId', 'x', 'y', 'z', 'r0', 'r1', 'r2', 'r3', 'orientation', 'size')


def tile_of(world_x, world_y):
    return instance_maps.tile_of(world_x, world_y)


def _values(text):
    """The values of one SQL row '(a,'b',NULL)': int, float, str or None."""
    values, i, n = [], text.index('(') + 1, len(text)
    while i < n:
        c = text[i]
        if c in ' ,':
            i += 1
        elif c == ')':
            break
        elif c == "'":
            out, i = [], i + 1
            while text[i] != "'":
                if text[i] == '\\':
                    i += 1
                out.append(text[i]);i += 1
            values.append(''.join(out));i += 1
        else:
            j = i
            while j < n and text[j] not in ',)':
                j += 1
            token = text[i:j].strip();i = j
            if token == 'NULL':
                values.append(None)
            else:
                try:
                    values.append(int(token))
                except ValueError:
                    values.append(float(token))
    return values


def table(lines, name):
    """The rows of `name` in a mysqldump: dicts by column, columns from its CREATE TABLE."""
    columns, rows, state = [], [], None
    for line in lines:
        stripped = line.strip()
        if stripped.startswith(f'CREATE TABLE `{name}`'):
            state = 'columns'
        elif state == 'columns':
            if stripped.startswith('`'):
                columns.append(stripped[1:stripped.index('`', 1)])
            elif stripped.startswith(')'):
                state = None
        elif stripped.startswith(f'INSERT INTO `{name}`'):
            state = 'rows'
            if '(' in stripped[len(f'INSERT INTO `{name}`'):]:   # values on the INSERT line itself
                raise ValueError(f'{name}: single-line INSERT not supported')
        elif state == 'rows':
            if not stripped.startswith('('):
                state = None
                continue
            values = _values(stripped)
            if len(values) != len(columns):
                raise ValueError(f'{name}: {len(values)} values for {len(columns)} columns')
            rows.append(dict(zip(columns, values)))
            if stripped.endswith(';'):
                state = None
    if not columns:
        raise ValueError(f'no CREATE TABLE `{name}`')
    return rows


def _matrix(q, yaw, scale):
    x, y, z, w = q
    length = math.sqrt(x * x + y * y + z * z + w * w)
    if length < 1e-6:
        x, y, z, w = 0., 0., math.sin(yaw / 2), math.cos(yaw / 2)
    else:
        x, y, z, w = (v / length for v in q)
    rows = ((1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)),
            (2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)),
            (2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)))
    return tuple(tuple(v * scale for v in row) for row in rows)


def spawns(tables):
    """The spawns to place, as COLUMNS dicts in dump order. tables: the TABLES rows by name."""
    templates = {t['entry']: t for t in tables['gameobject_template']}
    excluded = {r['guid'] for r in tables['game_event_gameobject']} | {r['guid'] for r in tables['pool_gameobject']}
    out = []
    for spawn in tables['gameobject']:
        template = templates.get(spawn['id'])
        if spawn['map'] not in MAPS or template is None or template['type'] != GENERIC or spawn['guid'] in excluded:
            continue
        out.append(dict(zip(COLUMNS, (spawn['guid'], spawn['map'], template['displayId'],
                                      *(float(spawn[f'position_{a}']) for a in 'xyz'),
                                      *(float(spawn[f'rotation{i}']) for i in range(4)),
                                      float(spawn['orientation']), float(template['size'])))))
    return out


def place(rows, models):
    """{(map, tile x, tile y): [(uid, model path, matrix, translation)]}; models: {displayId: client model path}.
    A spawn without a display model is skipped."""
    result = {}
    for r in rows:
        path = models.get(r['displayId'])
        if not path:
            continue
        translation = (r['x'], r['y'], r['z'])
        matrix = _matrix((r['r0'], r['r1'], r['r2'], r['r3']), r['orientation'], r['size'])
        key = (MAPS[r['map']], *tile_of(r['x'], r['y']))
        result.setdefault(key, []).append((SERVER_UID | r['guid'], path, matrix, translation))
    return result


def select(tables, models):
    return place(spawns(tables), models)


def text(rows):
    """The server-spawns.tsv form of rows: floats as repr, so a round trip is exact."""
    lines = ['# Static gameobject spawns from AzerothCore (GPL-2.0, licenses/azerothcore-spawns.txt).',
             '# Regenerate: python renderer/server_spawns.py --server-core <AzerothCore checkout>', '\t'.join(COLUMNS)]
    lines += ['\t'.join(repr(r[c]) for c in COLUMNS) for r in rows]
    return '\n'.join(lines) + '\n'


def dump(core):
    return Path(core) / 'data' / 'sql' / 'base' / 'db_world'


def read(path):
    lines = [l for l in Path(path).read_text(encoding='utf-8').splitlines() if l and not l.startswith('#')]
    if tuple(lines[0].split('\t')) != COLUMNS:
        raise ValueError(f'{path}: columns {lines[0]!r}, expected {COLUMNS}')
    return [{c: (int(v) if c in ('guid', 'map', 'displayId') else float(v)) for c, v in zip(COLUMNS, l.split('\t'))}
            for l in lines[1:]]


def rows(source):
    """The spawns of a source: a server-spawns.tsv file or an AzerothCore checkout."""
    if Path(source).is_file():
        return read(source)
    tables = {}
    for name in TABLES:
        with (dump(source) / f'{name}.sql').open(encoding='utf-8', errors='replace') as lines:
            tables[name] = table(lines, name)
    return spawns(tables)


def fingerprint(source):
    """sha256 of the spawns (not of where they came from): the cache's scene digest changes with them."""
    return hashlib.sha256(text(rows(source)).encode()).hexdigest()


def export(core, path=SHIPPED):
    Path(path).write_text(text(rows(core)), encoding='utf-8', newline='\n')


def display_models(assets):
    from build_mount_emitters import dbc
    from world_scene_builder import string
    rows, names = dbc(assets, 'gameobjectdisplayinfo', 19)
    models = {}
    for row in rows:
        path = string(names, row[1])
        if path.lower().endswith(('.mdx', '.mdl')):
            path = path[:-4] + '.m2'
        if path.lower().endswith('.m2'):
            models[row[0]] = path
    return models


def load(source, assets):
    return place(rows(source), display_models(assets))


def main(argv=None):
    ap = argparse.ArgumentParser(description='write server-spawns.tsv from an AzerothCore checkout')
    ap.add_argument('--server-core', type=Path, required=True, metavar='DIR')
    ap.add_argument('--output', type=Path, default=SHIPPED)
    args = ap.parse_args(argv)
    export(args.server_core, args.output)
    print(f'{len(read(args.output))} spawns -> {args.output}')


if __name__ == '__main__':
    main()
