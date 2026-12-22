"""Build and measure the multi-map Northlight stress route from local 3.3.5 assets."""
from collections import defaultdict
from dataclasses import dataclass
from hashlib import sha256
import json
import math
import random
import re
from statistics import median
import struct
import sys

import northrend_fixture_server as fixture
from northrend_compat import renderer_fields

SCENE = 'stress-route'
COUNT = 128
PHASES = ('arrival', 'ready', 'left', 'right', 'depart')
DARK = 23 * 60


@dataclass(frozen=True)
class Stop:
    name: str
    scene: str
    minute: int
    weather: str
    intensity: float
    targets: tuple[str, ...]
    crowded: bool = True

    @property
    def actor_count(self):
        return COUNT if self.crowded else 0


STOPS = (
    Stop('ratchet-sun', fixture.RATCHET_PAN, 12 * 60, 'clear', 0,
         ('GI', 'shadows', 'actors', 'AO', 'materials', 'sun', 'bloom')),
    Stop('ratchet-rain', fixture.HARBOUR, 16 * 60, 'rain', 1,
         ('GI', 'shadows', 'fog', 'rain', 'rain lens', 'water', 'reflections', 'spell fog')),
    Stop('ratchet-dive', fixture.SUBMERGED, 16 * 60, 'rain', .85,
         ('GI', 'shadows', 'underwater', 'water absorption', 'fog')),
    Stop('felwood-haze', fixture.FELWOOD, 5 * 60 + 30, 'clear', 0,
         ('GI', 'shadows', 'fog', 'regional fog', 'water', 'materials')),
    Stop('elwynn-dawn', fixture.CANOPY, 6 * 60 + 30, 'clear', 0,
         ('GI', 'shadows', 'fog', 'fog shafts', 'canopy', 'fog clouds', 'grass')),
    Stop('stormwind-night', fixture.STORMWIND, DARK, 'rain', .75,
         ('GI', 'shadows', 'fog', 'lamps', 'point shadows', 'moon', 'rain lens', 'name mask')),
    Stop('stormwind-throne', fixture.THRONE, 12 * 60, 'clear', 0,
         ('GI', 'shadows', 'lamps', 'point shadows', 'AO'), crowded=False),
    Stop('searing-gorge-dust', fixture.MAGMA, 14 * 60, 'sand', 1,
         ('GI', 'shadows', 'fog', 'sand lens', 'magma', 'materials')),
    Stop('valgarde-storm', fixture.VALGARDE, 18 * 60, 'rain', 1,
         ('GI', 'shadows', 'fog', 'water', 'reflections', 'rain lens')),
    Stop('icecrown-snow', fixture.AURORA, DARK, 'snow', 1,
         ('GI', 'shadows', 'fog', 'snow lens', 'frost', 'moon', 'aurora')),
    Stop('ratchet-return', fixture.RATCHET_PAN, 12 * 60, 'clear', 0,
         ('GI', 'shadows', 'actors', 'AO', 'materials', 'sun', 'bloom')),
)


def route(laps):
    return STOPS + STOPS[1:] * (laps - 1)


def tile(position):
    x, y = position[:2]
    return int(32 - y / (1600 / 3)), int(32 - x / (1600 / 3))


def needs_world_port(previous, current):
    # The short movement packet keeps nearby ADTs warm. Use the loading path
    # for long hops so the client can unload its old terrain and textures.
    return (fixture.map_for(previous.scene)[0] != fixture.map_for(current.scene)[0] or
            math.dist(fixture.spawn_for(previous.scene)[:2], fixture.spawn_for(current.scene)[:2]) > 600)


def cache_tiles():
    maps = defaultdict(set)
    for stop in STOPS:
        x, y = tile(fixture.spawn_for(stop.scene))
        maps[fixture.map_for(stop.scene)[2]].update(
            f'{i}_{j}' for i in range(x - 3, x + 4) for j in range(y - 3, y + 4))
    return dict(maps)


def catalog(client, locale):
    # Read the same stock archive chain staged for this client, including the selected locale.
    import client_archives
    from mpq import Archive

    archives = []
    try:
        for path in client_archives.chain(client, locale=locale):
            try:
                archives.append(Archive(path))
            except OSError:
                if not client_archives.is_custom_patch(path):
                    raise

        def read(name):
            for archive in reversed(archives):
                if archive.has(name):
                    return archive.read(name)
            raise FileNotFoundError(name)

        def table(name, expected):
            data = read(f'dbfilesclient\\{name}.dbc')
            magic, count, columns, width, strings = struct.unpack_from('<4s4I', data)
            end = 20 + count * width
            if magic != b'WDBC' or columns != expected or width != columns * 4 or len(data) != end + strings:
                raise ValueError(f'Unsupported 3.3.5a table {name}')
            return list(struct.iter_unpack(f'<{columns}I', data[20:end])), data[end:]

        def string(strings, offset):
            return strings[offset:strings.index(0, offset)].decode('ascii', 'replace').lower().replace('/', '\\')

        model_rows, model_names = table('creaturemodeldata', 28)
        display_rows, _ = table('creaturedisplayinfo', 16)
        display_by_model = defaultdict(list)
        for row in display_rows:
            display_by_model[row[1]].append(row)
        pool = {}
        for row in model_rows:
            name = string(model_names, row[2])
            if not name.startswith(('creature\\', 'character\\')) or not name.endswith(('.m2', '.mdx')):
                continue
            name = name[:-4] + '.m2'
            if name in pool or not display_by_model[row[0]]:
                continue
            pick = min(display_by_model[row[0]], key=lambda d: (not bool(d[3]), d[0]))
            try:
                model = read(name)
            except FileNotFoundError:
                continue
            if len(model) < 256 or model[:4] != b'MD20':
                continue
            count, offset = struct.unpack_from('<II', model, 248)
            if count < 2 or offset + 2 * count > len(model) or struct.unpack_from('<h', model, offset + 2)[0] < 0:
                continue
            radius = struct.unpack_from('<f', model, 208)[0]
            mscale = struct.unpack('<f', struct.pack('<I', pick[4]))[0]
            if not .25 <= radius <= 9 or not .1 <= mscale <= 4:
                continue
            pool[name] = {'model': name, 'display': pick[0], 'baked_outfit': pick[3],
                          'scale': min(1., 3.0 / (radius * mscale))}
        # Cloth variants lead the order, then a repeatable random subset of the remaining meshes.
        rng = random.Random(12340)
        actors = sorted(pool.values(), key=lambda actor: actor['model'])
        rng.shuffle(actors)
        actors.sort(key=lambda actor: not actor['baked_outfit'])

        items, _ = table('item', 8)
        item_displays, names = table('itemdisplayinfo', 25)
        models = {row[0]: string(names, row[1]) for row in item_displays if row[1]}
        gear = {}
        for row in items:
            if row[1] == 2 and row[6] in (13, 17, 21) and (model := models.get(row[5])):
                path = 'item\\objectcomponents\\weapon\\' + model.rsplit('.', 1)[0] + '.m2'
                if path not in gear and any(archive.has(path) for archive in reversed(archives)):
                    gear[path] = row[0], row[5]
        weapons = sorted(gear.items())
        rng.shuffle(weapons)
        if len(actors) < COUNT or len(weapons) < COUNT:
            raise ValueError(f'The stress route needs {COUNT} distinct equippable M2 bodies and weapons')
        spell_rows, _ = table('spell', 234)
        visuals, _ = table('spellvisual', 32)
        kit_rows, _ = table('spellvisualkit', 38)
        spells = {row[0]: row for row in spell_rows}
        visual_by_id = {row[0]: row for row in visuals}
        available = {row[0] for row in kit_rows if any(row[3:15])}
        kits = []
        # Fireball, Frostbolt, Lightning Bolt, Smite and Blizzard.
        for spell_id in (133, 116, 403, 585, 10):
            if spell_id not in spells:
                continue
            for visual_id in spells[spell_id][131:133]:
                visual = visual_by_id.get(visual_id)
                if visual:
                    kit = next((visual[column] for column in (3, 25, 4, 2) if visual[column] in available), None)
                    if kit and kit not in kits:
                        kits.append(kit)
        if len(kits) < 3:
            raise ValueError('The stress route found fewer than three native spell-effect kits')
        for actor, (weapon, (item, display)) in zip(actors, weapons):
            actor.update(item=item, item_display=display, weapon=weapon)
        return {'actors': actors[:COUNT], 'spell_kits': kits}
    finally:
        for archive in archives:
            archive.close()


def load_catalog(path):
    value = json.loads(path.read_text(encoding='utf-8'))
    actors = value['actors']
    if (len(actors) != COUNT or any(len({actor[key] for actor in actors}) != COUNT
                                  for key in ('model', 'display', 'weapon', 'item', 'item_display'))):
        raise ValueError('The stress roster contains a reused model or weapon')
    return value


def crowd(stop, visit, assets):
    if not stop.crowded:
        return {}
    x, y, z, heading = fixture.spawn_for(stop.scene)
    surface = fixture.scene_roster(stop.scene) if stop.scene in (fixture.RATCHET_PAN, fixture.VALGARDE) else None
    levels = [pos[2] for _, pos, _, _ in surface.values()] if surface else None
    roster = {}
    for index, actor in enumerate(assets['actors']):
        ring, slot = divmod(index, 32)
        angle = math.tau * (slot + .5 * (ring % 2)) / 32
        radius = (4.5, 8.5, 12.5, 16.5)[ring]
        if levels:
            sector = slot // 2
            next_sector = (sector + 1) % 16
            inner = (levels[sector] + levels[next_sector]) * .5 if slot % 2 else levels[sector]
            outer = (levels[16 + sector] + levels[16 + next_sector]) * .5 if slot % 2 else levels[16 + sector]
            level = z + (inner - z) * radius / 9 if radius < 9 else inner + (outer-inner)*(radius-9)/8
        else:
            level = z
        entry = 930000 + visit * COUNT + index
        guid = (0xf130 << 48) | (entry << 24) | (index + 1)
        position = (x + radius * math.cos(angle), y + radius * math.sin(angle), level,
                    (angle + math.pi + .1 * (index % 3 - 1)) % math.tau)
        roster[entry] = (guid, position, actor)
    return roster


def creature_block(entry, guid, position, actor):
    display = actor['display']
    data = {0: guid & 0xffffffff, 1: guid >> 32, 2: 9, 3: entry,
            4: fixture.as_field_float(actor['scale']), 0x17: 1 << 8, 0x18: 1000, 0x20: 1000,
            0x36: 80, 0x37: 35, 0x38: actor['item'], 0x41: fixture.as_field_float(.389),
            0x42: fixture.as_field_float(1.5), 0x43: display, 0x44: display,
            0x50: fixture.as_field_float(1.), 0x7a: 1}
    movement = struct.pack('<IHI4fI9f', 0, 0, 0, *position, 0, 2.5, 7, 4.5, 4.7, 2.5, 7, 4.5, 3.14, 3.14)
    return b'\x03' + fixture.packed_guid(guid) + struct.pack('<BH', 3, 0x20) + movement + fixture.field_values(data)


def creature_name(entry, display):
    name = f'Stress guard {entry}'.encode('ascii') + bytes(6)
    return struct.pack('<I', entry) + name + struct.pack('<10I2fB7I', 0, 7, 0, 0, 0, 0,
                                                         display, 0, 0, 0, 1., 1., 0, *([0] * 7))


def packets(roster):
    rows = list(roster.items())
    batches = (rows[start:start + fixture.CROWD_BATCH_SIZE]
               for start in range(0, len(rows), fixture.CROWD_BATCH_SIZE))
    return [struct.pack('<I', len(batch)) + b''.join(creature_block(entry, *values) for entry, values in batch)
            for batch in batches]


class Session:
    def __init__(self, send, say, assets, laps):
        self.send, self.say, self.assets = send, say, assets
        self.route = route(laps)
        self.visit = 0
        self.phase = 0
        self.pending = None
        self.actors = {}
        self.named = set()

    @property
    def stop(self):
        return self.route[self.visit]

    def record(self, phase):
        tick = fixture.benchmark_clock_ns()
        win_tick = fixture.ctypes.windll.kernel32.GetTickCount() & 0xffffffff if sys.platform == 'win32' else 0
        print(f'STRESS visit={self.visit} phase={phase} tick_ns={tick} win_tick={win_tick}', flush=True)

    def weather(self):
        stop = self.stop
        self.send(0x2F4, struct.pack('<IfB', fixture.PHOTO_WEATHER[stop.weather], stop.intensity, 1))

    def arrive(self):
        stop = self.stop
        self.pending = None
        self.phase = 1
        self.record('arrival')
        self.send(0x042, fixture.login_clock(stop.minute))
        self.weather()
        self.actors = crowd(stop, self.visit, self.assets)
        self.named.clear()
        batches = packets(self.actors)
        for payload in batches:
            self.send(0x0A9, payload)
        digest = sha256(b''.join(batches)).hexdigest()
        print(f'STRESS_CROWD visit={self.visit} count={len(self.actors)} sha256={digest}', flush=True)
        self.say(f'NorthlightStressReady:{self.visit}')

    def query(self, entry):
        if entry in self.actors:
            self.send(0x061, creature_name(entry, self.actors[entry][2]['display']))
            self.named.add(entry)

    def message(self, message):
        if self.pending or self.phase not in range(1, len(PHASES)) or message != f'stress:{self.visit}:{PHASES[self.phase]}':
            return
        phase = PHASES[self.phase]
        self.record(phase)
        self.phase += 1
        if phase == 'ready' and self.visit == 0:
            print(f'BENCH_ARM actors={len(self.actors)}', flush=True)
            print(f'BENCH phase=start tick_ns={fixture.benchmark_clock_ns()}', flush=True)
        if phase in ('left', 'right'):
            for index, (guid, _, _) in enumerate(tuple(self.actors.values())[::11]):
                kits = self.assets['spell_kits']
                self.send(0x1F3, fixture.spell_visual_packet(guid, kits[index % len(kits)]))
                self.send(0x103, struct.pack('<IQ', (35, 36, 51)[index % 3], guid))
        if phase == 'depart':
            print(f'STRESS_NAMES visit={self.visit} count={len(self.named)}', flush=True)
            if self.visit + 1 == len(self.route):
                print('BENCH_PAYLOAD complete', flush=True)
                return
            previous = self.stop
            for guid, _, _ in self.actors.values():
                self.send(0x0AA, struct.pack('<QB', guid, 0))
            self.actors = {}
            self.visit += 1
            self.pending = 'world' if needs_world_port(previous, self.stop) else 'local'
            map_id = fixture.map_for(self.stop.scene)[0]
            position = fixture.spawn_for(self.stop.scene)
            self.record('transfer')
            if self.pending == 'world':
                self.send(0x03F, struct.pack('<I', map_id))
                self.send(0x03E, struct.pack('<I4f', map_id, *position))
            else:
                move_time = (fixture.benchmark_clock_ns() // 1_000_000) & 0xffffffff
                self.send(0x0C7, fixture.teleport_packet(position, move_time, self.visit + 1, flying=True))


def phase_markers(events, laps, assets, *, partial=False):
    visits = route(laps)
    ordered = [(visit, phase) for visit in range(len(visits))
               for phase in (('transfer',) if visit else ()) + PHASES]
    marker = re.compile(r'STRESS visit=(\d+) phase=(\w+) tick_ns=(\d+) win_tick=(\d+)')
    rows = [match.groups() for line in events if (match := marker.fullmatch(line))]
    identities = [(int(visit), phase) for visit, phase, _, _ in rows]
    clocks = [int(tick) for _, _, tick, _ in rows]
    completion = events.count('BENCH_PAYLOAD complete')
    expected = ordered[:len(rows)] if partial else ordered
    if identities != expected or clocks != sorted(set(clocks)) or (not partial and completion != 1):
        raise ValueError(f'Incomplete or reordered stress route at marker {len(rows)} of {len(ordered)}')
    if partial:
        visits = visits[:sum(phase == 'depart' for _, phase in identities)]
    result = []
    for visit, stop in enumerate(visits):
        expected = sha256(b''.join(packets(crowd(stop, visit, assets)))).hexdigest()
        if events.count(f'STRESS_CROWD visit={visit} count={stop.actor_count} sha256={expected}') != 1:
            raise ValueError(f'Checkpoint {stop.name} did not receive the expected {stop.actor_count}-actor roster')
        phases = {phase: (int(ns), int(win)) for row, phase, ns, win in rows if int(row) == visit}
        if (phases['left'][0] - phases['ready'][0] < 1_000_000_000 or
                phases['right'][0] - phases['left'][0] < 3_900_000_000 or
                phases['depart'][0] - phases['right'][0] < 3_900_000_000):
            raise ValueError(f'Checkpoint {stop.name} did not complete its two camera sweeps')
        named = [int(line.rsplit('=', 1)[1]) for line in events if line.startswith(f'STRESS_NAMES visit={visit} count=')]
        if len(named) != 1 or not 0 <= named[0] <= stop.actor_count:
            raise ValueError(f'Checkpoint {stop.name} is missing the client NPC query count')
        result.append((stop, phases, expected, named[0]))
    return result


def milliseconds(ticks):
    return ticks / 1_000_000


def frame_stats(samples):
    if not samples:
        return {'frames': 0}
    samples = sorted(samples)
    def low_fps(divisor):
        count = (len(samples) + divisor - 1) // divisor
        return 1000 * count / sum(samples[-count:])

    return {'frames': len(samples), 'avg_fps': 1000 * len(samples) / sum(samples),
            'p50_ms': median(samples), 'p95_ms': samples[math.ceil(.95 * len(samples)) - 1],
            'p99_ms': samples[math.ceil(.99 * len(samples)) - 1], 'worst_ms': samples[-1],
            'p99_9_ms': samples[-1 - len(samples) // 1000],
            'p99_99_ms': samples[-1 - len(samples) // 10000],
            'low_1_pct_fps': low_fps(100), 'low_0_1_pct_fps': low_fps(1000),
            'low_0_01_pct_fps': low_fps(10000),
            'over_33_ms': sum(value > 1000/30 for value in samples),
            'over_50_ms': sum(value > 50 for value in samples),
            'over_100_ms': sum(value > 100 for value in samples)}


def fields(line):
    if line.startswith('STRESS_RENDER '):
        return renderer_fields(line)
    return dict(word.split('=', 1) for word in line.split() if '=' in word)


def present_rows(lines, start, end, foreground, *, partial=False):
    """Return timed Presents and explicit gaps, including partial windows at map/reset boundaries."""
    frames = {}
    for line in lines:
        if not line.startswith('FRAME interval '):
            continue
        row = fields(line)
        if 'lastQpc' not in row:
            continue
        hz, last, ticks = int(row['qpcHz']), int(row['lastQpc']), [int(x) for x in row['deltas'].split(',')]
        if len(ticks) != int(row['samples']) or any(value <= 0 for value in ticks):
            raise ValueError('Malformed stress route Present window')
        for index, value in enumerate(reversed(ticks)):
            at = last * 1_000_000_000 // hz
            before = (last - value) * 1_000_000_000 // hz
            if start < at <= end:
                if row['focus'] == str(int(foreground)):
                    key = (int(row['device']), int(row['lastPresent']) - index)
                    if key in frames:
                        raise ValueError('Overlapping stress route Present windows')
                    frames[key] = (at, before)
                elif not partial:
                    raise ValueError('Window focus changed during the measured stress route')
            last -= value
    return sorted((at, before, device, present) for (device, present), (at, before) in frames.items())


def at_scene(row, map_name, spawn):
    """Reject other maps, remote views on this map and non-finite camera reads."""
    if row.get('map') != map_name:
        return False
    eye = tuple(map(float, row['eye'].split(',')))
    return len(eye) == 3 and math.dist(eye, spawn[:3]) <= 50


def crowd_effects(lines, intervals):
    """Use only world passes inside the measured Dalaran Present window."""
    # Depending on the host the world pass labels the upcoming Present or
    # the last completed one. Both neighbours must be in the measured window.
    elapsed = {}
    total = 0.
    for frame, duration in intervals:
        elapsed[frame] = total
        total += duration
    samples = {}
    map_name, spawn = fixture.map_for('crowd')[2], fixture.spawn_for('crowd')
    for line in lines:
        if not line.startswith('STRESS_RENDER '):
            continue
        row = fields(line)
        frame = int(row['frame'])
        if frame in elapsed and frame+1 in elapsed and at_scene(row, map_name, spawn):
            samples[frame] = row
    last = max(samples, default=None)
    tail = total - elapsed[last] if last is not None else None
    effects, missing = {}, []
    for label, key in (('GI', 'gi'), ('shadows', 'shadows'), ('actors', 'actors')):
        active = sum(int(row[key]) > 0 for row in samples.values())
        effects[label] = {'active_samples': active, 'samples': len(samples),
                          'active_pct': round(100 * active / len(samples), 2) if samples else None}
        if tail is None or tail > 1500 or int(samples[last][key]) <= 0:
            missing.append(label)
    return {'gameplay_effects': effects, 'last_scene_witness_before_end_ms': tail,
            'missing_at_end': missing}


def active_intervals(samples, key):
    """Count only sampled absence after a positive render witness at this checkpoint."""
    positive = next((index for index, (_, row) in enumerate(samples) if int(row[key]) > 0), None)
    if positive is None:
        return {'state': 'unobserved'}
    losses = []
    loss = None
    for ns, row in samples[positive:]:
        if not int(row[key]):
            loss = ns if loss is None else loss
        elif loss is not None:
            losses.append(round(milliseconds(ns - loss), 3))
            loss = None
    if loss is not None:
        losses.append(round(milliseconds(samples[-1][0] - loss), 3))
    return {'state': 'observed', 'first_ns': samples[positive][0], 'losses': len(losses),
            'longest_sampled_loss_ms': max(losses, default=0), 'absent_at_end': loss is not None}


def unlit_shadow(row):
    return (row.get('shadowGeometry') == '1' and row.get('shadowOwner') == '1'
            and row.get('shadowLight') == '0')


def sustained_absence(samples, key):
    """Measure consecutive negative witnesses, ignoring gaps to a positive sample."""
    first = None
    longest = 0
    for ns, row in samples:
        if int(row[key]) > 0 or (key == 'shadows' and unlit_shadow(row)):
            first = None
        else:
            if first is None:
                first = ns
            longest = max(longest, ns - first)
    return milliseconds(longest)


def water_diagnostics(lines):
    """Keep host failures separate from the renderer's water mask witness."""
    unavailable = set()
    preparation_failures = 0
    last_summary = None
    for line in lines:
        match = re.search(r'\bshader (\w+) unavailable\b', line)
        if match:
            unavailable.add(match[1])
        if 'owned world preparation failed ' in line:
            preparation_failures += 1
        summary = re.search(r'passes: (\d+) depth snapshots, (\d+) water composites, '
                            r'(\d+) slime composites, (\d+) underwater views', line)
        if summary:
            last_summary = dict(zip(('depth_snapshots', 'water_composites', 'slime_composites',
                                     'underwater_views'), map(int, summary.groups())))
    result = {'unavailable_shaders': sorted(unavailable), 'world_preparation_failures': preparation_failures}
    if last_summary is not None:
        result['last_summary'] = last_summary
    return result


def report(lines, markers, *, foreground, max_frame=None, require_recovery=False, partial=False,
           common_witnesses=False, check_water=False):
    begin = markers[0][1]['ready'][0]
    end = markers[-1][1]['depart'][0]
    raw = present_rows(lines, begin, end, foreground, partial=partial)
    if not raw:
        raise ValueError('The renderer did not record stress route Presents')
    environment = []
    witnesses = defaultdict(int)
    detected_weather = {}
    for line in lines:
        if line.startswith('WEATHER kind='):
            row = fields(line)
            detected_weather = {'detected_weather': row['kind'], 'detected_intensity': row['intensity']}
        elif line.startswith('STRESS_RENDER '):
            environment.append(fields(line) | detected_weather)
        elif line.startswith('STRESS_WATER ') and environment:
            # The SDR final pass follows the world composite. A skipped frame
            # must never inherit the previous frame's surface status.
            row = fields(line)
            if row['frame'] == environment[-1].get('frame'):
                environment[-1]['tideglass'] = {key: int(row[key]) for key in
                                                ('current', 'shaded', 'finalDraw', 'halfCaps')}
                if 'drawStatus' in row:
                    environment[-1]['tideglass'].update({key: int(row[key]) for key in
                                                         ('drawStatus', 'underwater', 'reflection')})
        elif line.startswith('STRESS_LENS ') and environment:
            row = fields(line)
            if row['frame'] == environment[-1].get('frame'):
                environment[-1]['lens'] = {key: int(row[key]) for key in
                                           ('rainLens', 'snowLens', 'frost', 'sandLens')}
        elif line.startswith(('TIDEGLASS', 'WORLDFOG', 'RAIN FOREGROUND', 'TREE_CANOPY', 'CELESTIAL',
                              'MATERIAL_M2_FUSION', 'AO_ACTOR', 'SPELLFOG', 'EFFECT_COVERAGE',
                              'WORLD shadow phase', 'WORLD fog clouds', 'MODEL_NORMALS')):
            witnesses[line.split()[0]] += 1
    output = []
    failures, recovery_issues = [], []
    gameplay = []
    prior = None
    for visit, (stop, marks, roster_hash, named) in enumerate(markers):
        start, win = marks['arrival']
        finish = marks['depart'][0]
        map_name = fixture.map_for(stop.scene)[2]
        frames = [row for row in raw if start < row[0] <= finish]
        # Keep both endpoints inside one checkpoint, including the direction change.
        playing = [milliseconds(at-before) for at, before, _, _ in frames if before >= marks['ready'][0]]
        gameplay.extend(playing)
        samples = []
        spawn = fixture.spawn_for(stop.scene)
        for row in environment:
            if not at_scene(row, map_name, spawn):
                continue
            delta_ms = (int(row['tick']) - win) & 0xffffffff
            ns = start + delta_ms * 1_000_000
            if start <= ns < finish:
                samples.append((ns, row))
        samples.sort(key=lambda value: value[0])
        effect_keys = (('GI', 'gi'), ('shadows', 'shadows'), ('fog', 'fog'), ('actors', 'actors'),
                       ('point shadows', 'point'), ('materials', 'materials'), ('regional fog', 'regional'),
                       ('fog clouds', 'clouds'), ('water mask', 'water'), ('AO', 'ao'))
        if common_witnesses:
            # Vulkan and D3D11 report successful world passes separately from
            # Present. Never infer extra effects from the requested preset.
            effect_keys = (('GI', 'gi'), ('shadows', 'shadows'), ('actors', 'actors'))
        for label, key in (('Forever fog', 'foreverFog'), ('fog atlas', 'fogAtlas')):
            if samples and all(key in row for _, row in samples):
                effect_keys += ((label, key),)
        effects = {label: active_intervals(samples, key) for label, key in effect_keys}
        for effect in effects.values():
            if 'first_ns' in effect:
                first = effect.pop('first_ns')
                effect['first_after_arrival_ms'] = milliseconds(first - start)
                effect['first_after_world_ms'] = milliseconds(first - samples[0][0])
        tail_ms = milliseconds(finish-samples[-1][0]) if samples else None
        ready_at = marks['ready'][0]
        playing_samples = [(ns, row) for ns, row in samples if ns >= ready_at]
        shadows_unlit = tail_ms is not None and tail_ms <= 1500 and unlit_shadow(samples[-1][1])
        if shadows_unlit:
            effects['shadows']['unlit_at_departure'] = True
        for label, key in (('GI', 'gi'), ('shadows', 'shadows')):
            effect = effects[label]
            absence = sustained_absence(playing_samples, key) if playing_samples else None
            effect['longest_gameplay_absence_ms'] = absence
            if label in stop.targets and absence is not None and absence > 1000:
                recovery_issues.append(f'Visit {visit} {stop.name}: {label} absent for {absence:g} ms during gameplay')
            if label == 'shadows' and shadows_unlit:
                continue
            if label in stop.targets and (effect['state'] != 'observed' or effect['absent_at_end'] or tail_ms > 1500):
                recovery_issues.append(f'Visit {visit} {stop.name}: {label} lacked a late positive render witness')
        phases = {}
        for phase, next_phase in zip(('ready', 'left', 'right'), ('left', 'right', 'depart')):
            low, high = marks[phase][0], marks[next_phase][0]
            series = [(at, before) for at, before, _, _ in frames if low < at <= high]
            phases[phase] = frame_stats([milliseconds(at - before) for at, before in series])
            phases[phase]['uncovered_ms'] = max(0., milliseconds(
                high-low-sum(at-max(before, low) for at, before in series)))
            headings = [float(row['yaw']) for ns, row in samples if 'yaw' in row and low + 250_000_000 < ns < high]
            if len(headings) >= 3:
                phases[phase]['sampled_yaw_degrees'] = round(math.degrees(sum(
                    math.remainder(b-a, math.tau) for a,b in zip(headings, headings[1:]))), 1)
            if not series:
                failures.append(f'{stop.name}: no Present intervals in {phase}')
            elif max_frame is not None and phases[phase]['worst_ms'] > max_frame:
                failures.append(f'{stop.name}: {phase} exceeded {max_frame:g} ms')
        ready = [row for _, row in playing_samples]
        gameplay_effects = {}
        if ready:
            for label, key in effect_keys:
                active = [ns for ns, row in playing_samples if int(row[key]) > 0]
                gameplay_effects[label] = {
                    'active_samples': len(active), 'samples': len(ready),
                    'active_pct': round(100 * len(active) / len(ready), 2),
                    'first_after_ready_ms': milliseconds(active[0] - ready_at) if active else None,
                }
        replay = {}
        for field, name in (('replayDrops', 'dropped_packets'), ('replayDenied', 'denied_growths')):
            counts = [int(row[field]) for row in ready if field in row]
            if len(counts) >= 2 and len(counts) == len(ready) and all(a <= b for a, b in zip(counts, counts[1:])):
                replay[name] = counts[-1] - counts[0]
        # A composite can still be active after losing individual casters.
        # A denied growth alone can be recovered by reusing existing buffers.
        if replay.get('dropped_packets', 0):
            recovery_issues.append(f"Visit {visit} {stop.name}: dropped {replay['dropped_packets']} shadow replay packets during gameplay")
        water = [row['tideglass'] for row in ready if 'tideglass' in row]
        coverage = {'world_samples': len(ready), 'water_samples': len(water)}
        if water:
            coverage.update({key: sum(row.get(key, 0) for row in water) for key in set().union(*water)})
        if check_water and stop.scene in (fixture.HARBOUR, fixture.SUBMERGED):
            # The mask and the final post-process can both succeed while
            # pressure has suspended the water host for the whole visit.
            draw = 'underwater' if stop.scene == fixture.SUBMERGED else 'shaded'
            if not any(row.get('drawStatus') and row.get(draw) for row in water):
                label = 'underwater draw' if draw == 'underwater' else 'shaded water draw'
                recovery_issues.append(f'Visit {visit} {stop.name}: no confirmed {label} during gameplay')
        lens = [row['lens'] for row in ready if 'lens' in row]
        lens_counts = {'world_samples': len(ready), 'lens_samples': len(lens)}
        if lens:
            lens_counts.update({key: sum(row[key] for row in lens) for key in lens[0]})
        output.append({'visit': visit, 'checkpoint': stop.name, 'map': map_name, 'world_minute': stop.minute,
                       'gameplay_effects': gameplay_effects,
                       'gameplay_replay': replay,
                       'gameplay_tideglass': coverage,
                       'gameplay_weather_lens': lens_counts,
                       'weather': stop.weather, 'intensity': stop.intensity, 'intended_effects': stop.targets,
                       'roster_sha256': roster_hash, 'actors': stop.actor_count, 'client_npc_queries': named,
                       'scene_samples': len(samples), 'last_scene_witness_before_departure_ms': tail_ms,
                       'transfer_ms': milliseconds(start - prior) if prior is not None else None,
                       'sampled_effects': effects, 'phases': phases, 'gameplay': frame_stats(playing),
                       'environment': [{'after_arrival_ms': milliseconds(ns-start), **row} for ns, row in samples]})
        prior = marks['depart'][0]
    if require_recovery:
        failures.extend(recovery_issues)
    return ({'checkpoints': output, 'recovery_issues': recovery_issues, 'timing': frame_stats([milliseconds(at-before) for at,before,_,_ in raw]),
             'gameplay': frame_stats(gameplay), 'profile_witness_counts': dict(witnesses), 'failures': failures}, raw)



def memory_reader(pid):
    """Sample private commit on the external runner, outside the render thread."""
    import ctypes
    from ctypes import wintypes

    class Counters(ctypes.Structure):
        _fields_ = [('size', wintypes.DWORD), ('faults', wintypes.DWORD)] + [
            (name, ctypes.c_size_t) for name in ('peak_working_set', 'working_set', 'peak_paged_pool',
                                                'paged_pool', 'peak_nonpaged_pool', 'nonpaged_pool',
                                                'commit', 'peak_commit', 'private_commit')]

    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    open_process = kernel.OpenProcess
    open_process.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
    open_process.restype = wintypes.HANDLE
    close = kernel.CloseHandle
    close.argtypes = (wintypes.HANDLE,)
    query = kernel.K32GetProcessMemoryInfo
    query.argtypes = (wintypes.HANDLE, ctypes.POINTER(Counters), wintypes.DWORD)
    query.restype = wintypes.BOOL
    handle = open_process(0x1000, False, pid)  # PROCESS_QUERY_LIMITED_INFORMATION
    if not handle:
        raise ctypes.WinError(ctypes.get_last_error())

    def read():
        value = Counters(size=ctypes.sizeof(Counters))
        if query(handle, ctypes.byref(value), value.size):
            return fixture.benchmark_clock_ns(), value.private_commit, value.peak_commit, value.working_set
        return None

    return read, lambda: close(handle)
