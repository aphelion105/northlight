"""Loopback-only WoW 12340 fixture for rendering scenes from local client data.

Packet layouts and SRP parameters follow the 3.3.5 branch of TrinityCore.
The fixed test credentials are local to this fixture. No world DB is needed.
"""
import argparse
from collections import deque
import ctypes
from hashlib import sha1, sha256
import hmac
import math
from pathlib import Path
import re
import secrets
import select
import socket
import struct
import sys
import threading
import time


# Benchmark markers must share the renderer's raw QPC epoch.
if sys.platform == 'win32' and sys.version_info < (3, 10):
    # Python 3.9 subtracts a process-specific offset from perf_counter_ns().
    _kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)
    _qpc_frequency = ctypes.c_int64()
    if not _kernel32.QueryPerformanceFrequency(ctypes.byref(_qpc_frequency)):
        raise ctypes.WinError(ctypes.get_last_error())

    def benchmark_clock_ns():
        counter = ctypes.c_int64()
        if not _kernel32.QueryPerformanceCounter(ctypes.byref(counter)):
            raise ctypes.WinError(ctypes.get_last_error())
        return counter.value * 1_000_000_000 // _qpc_frequency.value
else:
    benchmark_clock_ns = time.perf_counter_ns


ACCOUNT = b'NORTHLIGHT'
PASSWORD = b'NORTHLIGHT'
PLAYER = b'Northlight\0'
REALM = b'Northlight Render Fixture\0'
SPAWN = (5846.67, 604.13, 657.0, 0.778)
# Dry terrain at the edge of ADT Northrend_30_19, facing its visible river cells.
SHORELINE_SPAWN = (6902.08, 585.42, 425.99, math.pi)
# Near the player position inferred from the retained inn capture's view.
INTERIOR_SPAWN = (3648.70, -719.65, 215.50, .945)
# Camera region of the retained heavy terrain QA run.
TERRAIN_SPAWN = (6132.55, -2047.18, 416.50, 3.741)
# Ratchet (AreaTable 392), on the road above the harbor in Kalimdor_39_33.
RATCHET_SPAWN = (-948.0, -3749.0, 6.2, 1.5 * math.pi)
RATCHET_PAN = 'ratchet-pan'
SUBMERGED = 'ratchet-underwater'
SUBMERGED_SPAWN = (-994.0, -4050.0, -32.0, math.pi)
SEWERS = 'dalaran-sewers-underwater'
# Inside the Underbelly's authored WMO pool, whose surface is at 561.23 yards.
SEWERS_SPAWN = (5781.23, 603.11, 552.0, 0.0)
SEWERS_TILE = '30_21'
HARBOUR = 'ratchet-harbour'
# Fixed above the bay, facing the Ratchet waterfront.
HARBOUR_SPAWN = (-971.0, -3834.0, 12.0, 1.4)
MAGMA = 'searing-gorge-magma'
# Over the broad 129.3-yard lava bed in Searing Gorge.
MAGMA_SPAWN = (-7806.25, -1281.25, 143.0, 0.0)
AURORA = 'icecrown-aurora'
# In the Icecrown Citadel sky volume with open sky above the valley.
AURORA_SPAWN = (6265.0, 2345.0, 760.0, 0.3)
AURORA_TILE = '27_20'
CANOPY = 'elwynn-canopy'
# Facing a stand of Elwynn trees with the reviewed native canopy texture.
CANOPY_SPAWN = (-9444.0, 75.0, 69.0, 3.05)
CANOPY_TILE = '31_49'
FELWOOD = 'felwood-river-transition'
# Twilight Vale holds both ordinary water and the fading Felwood river style.
FELWOOD_SPAWN = (5120.0, -202.0, 251.0, 0.02)
FELWOOD_TILE = '32_22'
STORMWIND = 'stormwind-moon-floor'
# Lower Trade District street. The surrounding stock WMO roofs supply the higher fog-field samples.
STORMWIND_SPAWN = (-8867.96, 673.57, 97.9, 1.15)
STORMWIND_TILE = '30_48'
UNDERCITY = 'undercity-slime'
# Over the outer canal, looking along it. Its slime lies at -64.5 yards, inside the city's WMO.
UNDERCITY_SPAWN = (1436.0, 238.0, -60.0, .5 * math.pi)
UNDERCITY_TILE = '31_29'
THRONE = 'stormwind-throne'
# Stormwind Keep, facing the throne from the end of the carpet.
THRONE_SPAWN = (-8455.0, 349.5, 124.0, 5.32)
THRONE_TILE = '31_47'
GOLDSHIRE_INN = 'goldshire-inn'
# Lion's Pride Inn interior in Goldshire (Elwynn Forest).
GOLDSHIRE_INN_SPAWN = (-9470.717, 34.201702, 56.96626, 5.1194916)
GOLDSHIRE_INN_TILE = '31_49'
RATCHET_CROWD_SIZE = 32
RATCHET_PHASES = ('idle', 'left', 'right', 'done')
# Valgarde (AreaTable 3981), beside the inn facing the cliffs across Daggercap Bay.
VALGARDE_SPAWN = (567.0, -4946.0, 18.40, math.tau - .94)
VALGARDE = 'valgarde'
VALGARDE_CROWD_SIZE = 32
VALGARDE_TILE = '41_30'
GRIZZLY_TRANSMISSION = 'grizzly-point-transmission'
# Facing the trapper lamppost at (3120.33, -2046.83, 87.79).
GRIZZLY_TRANSMISSION_SPAWN = (3114.33, -2049.0, 87.0, .35)
GRIZZLY_TRANSMISSION_TILE = '35_26'
MAP = 571
ZONE = 65  # Dragonblight. The client derives the local area from its own ADT.
BUILD = 12340
WORLD_MINUTE = 12 * 60
PRIME = 0x894B645E89E1535BBDAD5B8B290650530801B18EBFBF5E8FAB3C82872A3E9BB7
GENERATOR = 7
SERVER_KEY = bytes.fromhex('cc98ae04e897eaca12ddc09342915357')
CLIENT_KEY = bytes.fromhex('c2b3723cc6aed9b5343c53ee2f4367ce')
QUEST = 'quest'
QUEST_STATUS = {2: 8, 3: 5}  # Available and incomplete quests use distinct native marker models.
SCENES = ('solo', 'crowd', 'm2-stress', 'rain', 'shoreline', 'interior', 'terrain', RATCHET_PAN, VALGARDE, QUEST,
          SUBMERGED, SEWERS, HARBOUR, MAGMA, AURORA, CANOPY, FELWOOD, STORMWIND, UNDERCITY, THRONE, GOLDSHIRE_INN,
          GRIZZLY_TRANSMISSION)
RAIN_STATE = 5  # Heavy rain in the 3.3.5 SMSG_WEATHER state table.
SNOW_STATE = 8
SAND_STATE = 42
WEATHER_STATES = {'rain': RAIN_STATE, 'snow': SNOW_STATE, 'sand': SAND_STATE}
CROWD_SIZES = range(50, 129)
SMALL_BENCHMARK_CROWD = 8
DEFAULT_CROWD_SIZE = 128
M2_STRESS_SIZE = 512
CROWD_BATCH_SIZE = 32
FLIGHT_FLAGS = 0x03000400  # Can fly, flying and gravity disabled.
MOVE_ON_TRANSPORT = 0x200
MOVE_FALLING = 0x1000
MOVE_PITCHED = 0x02200000  # Swimming or flying.
MOVE_SPLINE_ELEVATION = 0x04000000
MOVE_EXTRA_PITCHED = 0x20
MOVE_EXTRA_INTERPOLATED = 0x400
# Client packets holding a packed GUID and a movement status: start, stop, jump, turn, pitch, walk mode,
# land, swim, facing, heartbeat, fly and ascend or descend.
MOVEMENT_OPCODES = frozenset((*range(0x0B5, 0x0C4), 0x0C9, 0x0CA, 0x0CB, 0x0DA, 0x0DB, 0x0EE, 0x346, 0x359, 0x35A, 0x3A7))
MOVE_LOG_INTERVAL_NS = 250_000_000
MOVE_LOG_PER_SECOND = 8

# Race, sex, native display, class, clothed CreatureDisplayInfo, main hand,
# off hand, permanent enchant. The native MPQs supply each armored model,
# weapon mesh and light. The stock display remains the race's native form.
OUTFITS = (
    (1, 0, 49, 1, 31286, 49623, 0, 3789),
    (4, 1, 56, 8, 29770, 45234, 0, 3854),
    (7, 0, 1563, 4, 31713, 34331, 34203, 2673),
    (1, 1, 50, 6, 31953, 50730, 0, 3370),
    (11, 0, 16125, 7, 31194, 46017, 34346, 2674),
    (3, 1, 54, 1, 31708, 50415, 0, 3870),
    (4, 0, 55, 11, 30883, 50603, 0, 1899),
    (3, 0, 53, 6, 31127, 50737, 34329, 3225),
)
LOCAL_APPEARANCE = (1, 0, 49, 1, 49)


def crowd_roster(count=DEFAULT_CROWD_SIZE, *, stress=False):
    if (count != M2_STRESS_SIZE if stress else count != SMALL_BENCHMARK_CROWD and count not in CROWD_SIZES):
        raise ValueError(f'The M2 stress scene needs {M2_STRESS_SIZE} players' if stress else 'The crowd needs 8 or 50–128 players')
    forward_x, forward_y = math.cos(SPAWN[3]), math.sin(SPAWN[3])
    roster = {}
    columns = 32 if stress else 12
    for index in range(count):
        row, column = divmod(index, columns)
        outfit = OUTFITS[(column * 3 + row) % len(OUTFITS)]
        if stress:
            depth = 8 + 1.35 * row + .28 * (column % 3)
            side = ((column - (columns - 1) / 2) / columns) * depth * 1.2 + (row % 2 - .5) * .28
            name_row, name_column = divmod(index, 26)
        else:
            depth = 5.5 + 2.1 * row + .28 * (column % 3)
            side = (column - (columns - 1) / 2) * 1.3 + (row % 2 - .5) * .65
            name_row, name_column = row, column
        position = (SPAWN[0] + depth * forward_x + side * forward_y,
                    SPAWN[1] + depth * forward_y - side * forward_x,
                    SPAWN[2], SPAWN[3] + math.pi + .18 * (column % 3 - 1))
        name = f'Fixture{chr(65 + name_row)}{chr(97 + name_column)}'.encode('ascii') + b'\0'
        roster[index + 2] = (name, position, outfit[:5], outfit[5:])
    return roster


def scene_roster(scene, crowd_size=DEFAULT_CROWD_SIZE):
    if scene == THRONE:
        # Keep the benchmark's name queries, with the other players outside the hall.
        return scene_roster(STORMWIND, crowd_size)
    if scene == GOLDSHIRE_INN:
        # Keep the benchmark's name queries, with the other players outside the inn.
        return scene_roster(CANOPY, crowd_size)
    if scene == QUEST:
        crowd = crowd_roster(SMALL_BENCHMARK_CROWD)
        return {guid: crowd[source] for guid, source in zip(QUEST_STATUS, (7, 8))}
    if scene in (SUBMERGED, SEWERS, HARBOUR, MAGMA, AURORA, CANOPY, FELWOOD, STORMWIND, UNDERCITY, GRIZZLY_TRANSMISSION):
        roster = crowd_roster(SMALL_BENCHMARK_CROWD)
        spawn = spawn_for(scene)
        for guid, (name, pos, appearance, equipment) in roster.items():
            shifted = tuple(pos[i] - SPAWN[i] + spawn[i] for i in range(3)) + (pos[3],)
            roster[guid] = name, shifted, appearance, equipment
        return roster
    if scene in (RATCHET_PAN, VALGARDE):
        # Ground heights sampled from the stock ADTs. Each ring alternates an
        # enchanted character and one without a weapon or enchant.
        if scene == RATCHET_PAN:
            prefix = 'Ratchet'
            heights = ((7.95, 8.21, 7.90, 6.95, 6.15, 5.73, 5.58, 5.52, 5.41, 5.37, 5.53, 5.61, 5.46, 5.63, 6.44, 7.32),
                       (9.34, 9.33, 8.57, 6.92, 5.68, 5.65, 5.70, 5.32, 4.97, 4.82, 4.72, 4.19, 3.96, 4.87, 6.93, 8.76))
        else:
            prefix = 'Valgarde'
            heights = ((17.77, 17.66, 17.67, 17.82, 18.13, 18.54, 18.93, 19.23, 19.40, 19.50, 19.40, 19.33, 18.98, 18.73, 18.33, 18.00),
                       (17.36, 17.15, 16.97, 17.95, 18.67, 18.35, 17.21, 16.08, 15.34, 13.90, 12.50, 11.51, 12.39, 15.47, 18.31, 17.67))
        x, y, _, _ = spawn_for(scene)
        roster = {}
        for ring, (radius, levels) in enumerate(zip((9., 17.), heights)):
            for i, height in enumerate(levels):
                angle = (i + ring * .5) * math.tau / len(levels)
                appearance = OUTFITS[(i // 2 + 3 * ring) % len(OUTFITS)]
                position = (x + radius * math.cos(angle), y + radius * math.sin(angle),
                            height + .05, (angle + math.pi) % math.tau)
                name = f'{prefix}{chr(65 + ring)}{chr(97 + i)}'.encode('ascii') + b'\0'
                roster[2 + len(roster)] = (name, position, appearance[:5], appearance[5:] if (i + ring) % 2 == 0 else ())
        return roster
    if scene == 'm2-stress':
        return crowd_roster(M2_STRESS_SIZE, stress=True)
    return crowd_roster(crowd_size) if scene == 'crowd' else {}


def outfit_count(roster):
    return len({(player[2], player[3]) for player in roster.values()})


def spawn_record(roster, packet):
    return f'CROWD_SPAWN players={len(roster)} outfits={outfit_count(roster)} sha256={sha256(packet).hexdigest()}'


def rain_packet():
    return weather_packet('rain')


def weather_packet(kind):
    return struct.pack('<IfB', WEATHER_STATES[kind], .85, 1)


def login_clock(world_minute=WORLD_MINUTE):
    if not 0 <= world_minute < 24 * 60:
        raise ValueError('World minute must be between 0 and 1439')
    hour, minute = divmod(world_minute, 60)
    return struct.pack('<IfI', (26 << 24) | (10 << 20) | (18 << 14) | (3 << 11) | (hour << 6) | minute, 0, 0)


def hash_bytes(*parts):
    return sha1(b''.join(parts)).digest()


def little(data):
    return int.from_bytes(data, 'little')


def integer(value):
    return value.to_bytes(32, 'little')


def session_key(secret):
    while secret.startswith(b'\0\0'):
        secret = secret[2:]
    if secret.startswith(b'\0'):
        secret = secret[2:]
    return bytes(value for pair in zip(hash_bytes(secret[::2]), hash_bytes(secret[1::2])) for value in pair)


def login_proof(salt, public_a, public_b, key):
    group = bytes(a ^ b for a, b in zip(hash_bytes(integer(PRIME)), hash_bytes(bytes([GENERATOR]))))
    return hash_bytes(group, hash_bytes(ACCOUNT), salt, public_a, public_b, key)


def cipher(key, direction):
    key = hmac.digest(direction, key, 'sha1')
    state = list(range(256))
    j = 0
    for i in range(256):
        j = (j + state[i] + key[i % len(key)]) & 255
        state[i], state[j] = state[j], state[i]
    i = j = 0

    def crypt(data):
        nonlocal i, j
        result = bytearray()
        for byte in data:
            i = (i + 1) & 255
            j = (j + state[i]) & 255
            state[i], state[j] = state[j], state[i]
            result.append(byte ^ state[(state[i] + state[j]) & 255])
        return bytes(result)

    crypt(bytes(1024))
    return crypt


def login(sock, world_port, session):
    with sock.makefile('rb') as incoming:
        header = incoming.read(4)
        if not header:
            return
        if len(header) != 4 or header[0] != 0 or not 30 <= little(header[2:]) <= 70:
            raise ValueError('Invalid login challenge')
        hello = incoming.read(little(header[2:]))
        if len(hello) < 30 or little(hello[7:9]) != BUILD or hello[29] != len(hello[30:]) or hello[30:].upper() != ACCOUNT:
            sock.sendall(b'\x00\x00\x04')
            return
        salt, private_b = secrets.token_bytes(32), secrets.randbelow(PRIME - 1) + 1
        x = little(hash_bytes(salt, hash_bytes(ACCOUNT, b':', PASSWORD)))
        verifier = pow(GENERATOR, x, PRIME)
        public_b = integer((3 * verifier + pow(GENERATOR, private_b, PRIME)) % PRIME)
        sock.sendall(b'\0\0\0' + public_b + bytes([1, GENERATOR, 32]) + integer(PRIME) + salt + bytes(17))
        response = incoming.read(75)
        if len(response) != 75 or response[0] != 1:
            raise ValueError('Invalid SRP proof packet')
        public_a, proof = response[1:33], response[33:53]
        a = little(public_a)
        if not 0 < a < PRIME:
            raise ValueError('Invalid SRP public value')
        u = little(hash_bytes(public_a, public_b))
        key = session_key(integer(pow(a * pow(verifier, u, PRIME), private_b, PRIME)))
        if not hmac.compare_digest(login_proof(salt, public_a, public_b, key), proof):
            sock.sendall(b'\x01\x04\x00\x00')
            return
        session['key'] = key
        sock.sendall(b'\x01\x00' + hash_bytes(public_a, proof, key) + bytes(10))
        print('LOGIN_OK', flush=True)
        send_realm_lists(incoming, sock, world_port)


def send_realm_lists(incoming, sock, world_port):
    entry = b'\0\0\0' + REALM + f'127.0.0.1:{world_port}'.encode('ascii') + b'\0'
    entry += struct.pack('<fBBB', 0.0, 1, 1, 1)
    payload = struct.pack('<IH', 0, 1) + entry + b'\x10\0'
    response = b'\x10' + struct.pack('<H', len(payload)) + payload
    while request := incoming.read(5):
        # The authenticated CMSG_REALM_LIST has four unused bytes after its opcode.
        if len(request) != 5 or request[0] != 0x10:
            raise ValueError('Invalid realm-list request')
        sock.sendall(response)
        print('REALM_LIST_SENT', flush=True)


def parse_spawn(values):
    """Parse X, Y, Z and orientation (radians) from a string or sequence of tokens."""
    text = values if isinstance(values, str) else ' '.join(str(part) for part in values)
    tokens = [token for token in re.split(r'[,\s]+', text.strip()) if token]
    if len(tokens) != 4:
        raise ValueError('expected 4 numbers: X Y Z ORIENTATION (or X,Y,Z,ORIENTATION)')
    try:
        coords = tuple(float(token) for token in tokens)
    except ValueError as error:
        raise ValueError('spawn coordinates must be finite numbers') from error
    if not all(math.isfinite(value) for value in coords):
        raise ValueError('spawn coordinates must be finite numbers')
    return coords


SPAWN_MAPS = {
    '0': (0, 12, 'Azeroth'),
    'azeroth': (0, 12, 'Azeroth'),
    '1': (1, 392, 'Kalimdor'),
    'kalimdor': (1, 392, 'Kalimdor'),
    '530': (530, 3483, 'Expansion01'),
    'expansion01': (530, 3483, 'Expansion01'),
    'outland': (530, 3483, 'Expansion01'),
    '571': (MAP, ZONE, 'Northrend'),
    'northrend': (MAP, ZONE, 'Northrend'),
}


def parse_spawn_map(value):
    """Parse a map ID or name into (map_id, default_zone, world_cache_name)."""
    key = str(value).strip().lower()
    if key not in SPAWN_MAPS:
        raise ValueError('expected 0/Azeroth, 1/Kalimdor, 530/Expansion01/Outland or 571/Northrend')
    return SPAWN_MAPS[key]


def spawn_for(scene):
    return {'shoreline': SHORELINE_SPAWN, 'interior': INTERIOR_SPAWN,
            'terrain': TERRAIN_SPAWN, RATCHET_PAN: RATCHET_SPAWN, SUBMERGED: SUBMERGED_SPAWN,
            HARBOUR: HARBOUR_SPAWN, MAGMA: MAGMA_SPAWN, VALGARDE: VALGARDE_SPAWN,
            AURORA: AURORA_SPAWN, SEWERS: SEWERS_SPAWN, CANOPY: CANOPY_SPAWN, FELWOOD: FELWOOD_SPAWN,
            STORMWIND: STORMWIND_SPAWN, UNDERCITY: UNDERCITY_SPAWN, THRONE: THRONE_SPAWN, GOLDSHIRE_INN: GOLDSHIRE_INN_SPAWN,
            GRIZZLY_TRANSMISSION: GRIZZLY_TRANSMISSION_SPAWN}.get(scene, SPAWN)


def map_for(scene):
    if scene == MAGMA:
        return (0, 51, 'Azeroth')
    if scene == VALGARDE:
        return (MAP, 495, 'Northrend')
    if scene == GRIZZLY_TRANSMISSION:
        return (MAP, 394, 'Northrend')
    if scene == SEWERS:
        return (MAP, 4560, 'Northrend')
    if scene == AURORA:
        return (MAP, 210, 'Northrend')
    if scene in (CANOPY, GOLDSHIRE_INN):
        return (0, 12, 'Azeroth')
    if scene in (STORMWIND, THRONE):
        return (0, 1519, 'Azeroth')
    if scene == UNDERCITY:
        return (0, 1497, 'Azeroth')
    if scene == FELWOOD:
        return (1, 2077, 'Kalimdor')
    return (1, 392, 'Kalimdor') if scene in (RATCHET_PAN, SUBMERGED, HARBOUR) else (MAP, ZONE, 'Northrend')


PHOTO_DESTINATIONS = {
    'ratchet': (1, RATCHET_SPAWN),
    'valgarde': (MAP, VALGARDE_SPAWN),
    'wintergarde': (MAP, INTERIOR_SPAWN),
    'icecrown': (MAP, AURORA_SPAWN),
    'elwynn': (0, CANOPY_SPAWN),
    'stormwind': (0, STORMWIND_SPAWN),
    'tirisfal': (0, (1804.9482, 1605.0103, 104.65, 1.30)),
    'tanaris': (1, (-7173.26, -3785.6, 12.0, 0.0)),
    'telredor': (530, (278.582, 6001.27, 149.0, 0.0)),
}
PHOTO_WEATHER = {'clear': 0, 'rain': RAIN_STATE, 'snow': SNOW_STATE, 'sand': SAND_STATE}
PHOTO_HELP = ('Photo mode: .photo fly on|off, .photo speed 1-10, .photo time HH:MM, '
              '.photo weather clear|rain|snow|sand [0-100], .photo go PLACE, .photo spots')


def photo_message(body):
    if not (9 <= len(body) <= 264 and body[:4] == struct.pack('<I', 1) and body.endswith(b'\0')):
        return None
    words = body[8:-1].lower().split()
    if words and words[0] == b'.photo':
        return [word.decode('ascii', errors='replace') for word in words[1:]]
    return None


def ratchet_camera_marker(body):
    # CMSG_MESSAGECHAT: 32-bit type and language, followed by the SAY text.
    if body[:4] == struct.pack('<I', 1):
        return next((phase for phase in RATCHET_PHASES
                     if body[8:] == f'NorthlightRatchet:{phase}\0'.encode('ascii')), None)
    return None


def gameplay_message(body):
    if body[:4] != struct.pack('<I', 1) or not body.endswith(b'\0') or len(body) > 264:
        return None
    prefix = b'NorthlightBench:'
    if body[8:].startswith(prefix):
        message = body[8 + len(prefix):-1].decode('ascii', errors='replace')
        if message.isascii() and message.isprintable():
            return message
    return None


def account_data_times(mask):
    """Nothing is stored on the server, so the client uses its own files. It applies no key bindings before this arrives."""
    return struct.pack('<IBI', int(time.time()), 1, mask) + bytes(4 * mask.bit_count())


def character_list(spawn=SPAWN, *, map_id=MAP, zone=ZONE, race=1):
    appearance = bytes([race, 1, 0, 0, 0, 0, 0, 0, 80])
    position = struct.pack('<II3f', zone, map_id, *spawn[:3])
    return b'\x01' + struct.pack('<Q', 1) + PLAYER + appearance + position + bytes(25 + 23 * 9)


def as_field_float(value):
    return little(struct.pack('<f', value))


def field_values(data):
    mask = [0] * (max(data) // 32 + 1)
    for field in data:
        mask[field // 32] |= 1 << (field % 32)
    return bytes([len(mask)]) + struct.pack(f'<{len(mask)}I', *mask) + struct.pack(
        f'<{len(data)}I', *(data[index] for index in sorted(data)))


def packed_guid(guid):
    raw = struct.pack('<Q', guid)
    return bytes((sum(1 << i for i, byte in enumerate(raw) if byte),)) + bytes(byte for byte in raw if byte)


def player_block(guid, position, appearance, outfit=(), *, flying=False, quest_giver=False):
    # OBJECT, UNIT and PLAYER fields from the 12340 update table.
    race, sex, native_display, player_class, display = appearance
    data = {
        0x00: guid, 0x02: 0x19, 0x04: as_field_float(1),
        0x17: race | (player_class << 8) | (sex << 16), 0x18: 1000, 0x20: 1000,
        0x36: 80, 0x37: 1, 0x41: as_field_float(0.389),
        0x42: as_field_float(1.5), 0x43: display, 0x44: native_display,
        0x50: as_field_float(1.0),
    }
    if quest_giver:
        data[0x52] = 2  # UNIT_NPC_FLAGS: quest giver.
    if outfit:
        data[0x7A] = 1  # UNIT_FIELD_BYTES_2: draw melee weapons in hand.
        data[0x9B] = sex  # PLAYER_BYTES_3: native gender.
        main_hand, off_hand, enchant = outfit
        data.update({0x139: main_hand, 0x13A: enchant})
        if off_hand:
            data[0x13B] = off_hand
    flight_flags = FLIGHT_FLAGS if flying else 0
    movement = struct.pack('<IHI4f', flight_flags, 0, 0, *position)
    if flying:
        # Build 12340 includes pitch between position and fall time while flying.
        movement += struct.pack('<f', 0.)
    movement += struct.pack('<I9f', 0, 2.5, 7, 4.5, 4.7, 2.5, 7, 4.5, 3.14, 3.14)
    return b'\x03' + packed_guid(guid) + struct.pack('<BH', 4, 0x21 if guid == 1 else 0x20) + movement + field_values(data)


def player_create(spawn=SPAWN, *, flying=False):
    return struct.pack('<I', 1) + player_block(1, spawn, LOCAL_APPEARANCE, flying=flying)


def gameobject_block(counter, display, position, *, scale=1.):
    entry = 930001  # Local fixture entry. The client resolves the supplied DBC display.
    guid = (0xf110 << 48) | (entry << 24) | counter
    fields = {0: guid & 0xffffffff, 1: guid >> 32, 2: 0x21, 3: entry,
              4: as_field_float(scale), 8: display, 13: as_field_float(1),
              17: int.from_bytes(bytes((1, 5, 0, 255)), 'little')}
    # Stationary GameObject, zero rotation, no transport.
    movement = struct.pack('<HB8fIQ', 0x350, 0, *position, *position, 0., 0., counter, 0)
    block = b'\x03' + packed_guid(guid) + b'\x05' + movement + field_values(fields)
    return guid, block


def gameobject_updates(previous_guid, block=b''):
    packets = []
    if previous_guid is not None:
        packets.append((0x0AA, struct.pack('<QB', previous_guid, 0)))
    if block:
        packets.append((0x0A9, struct.pack('<I', 1) + block))
    return packets


def crowd_create(roster, quest_givers=()):
    return struct.pack('<I', len(roster)) + b''.join(
        player_block(guid, position, appearance, outfit, quest_giver=guid in quest_givers)
        for guid, (_, position, appearance, outfit) in roster.items())


def crowd_packets(roster, quest_givers=()):
    players = list(roster.items())
    return [crowd_create(dict(players[start:start + CROWD_BATCH_SIZE]), quest_givers)
            for start in range(0, len(players), CROWD_BATCH_SIZE)]


def teleport_packet(position, move_time, sequence, *, flying=False):
    # MSG_MOVE_TELEPORT_ACK server message: packed GUID, sequence and movement status.
    flags = FLIGHT_FLAGS if flying else 0
    status = struct.pack('<IHI4f', flags, 0, move_time, *position)
    if flying:
        status += struct.pack('<f', 0.)
    return packed_guid(1) + struct.pack('<I', sequence) + status + struct.pack('<I', 0)


def parse_movement(body):
    """Return (flags, client milliseconds, (x, y, z, orientation)), or None unless the local player's packet is well formed."""
    guid = packed_guid(1)
    offset = len(guid)
    if body[:offset] != guid:
        return None
    try:
        flags, extra, move_time, *position = struct.unpack_from('<IHI4f', body, offset)
        offset += 26
        if flags & MOVE_ON_TRANSPORT:
            # Packed GUID, position, time and seat.
            offset += 1 + bin(body[offset]).count('1') + 21 + (4 if extra & MOVE_EXTRA_INTERPOLATED else 0)
        if flags & MOVE_PITCHED or extra & MOVE_EXTRA_PITCHED:
            offset += 4
        offset += 4  # Fall time.
    except (struct.error, IndexError):
        return None
    if flags & MOVE_FALLING:
        offset += 16
    if flags & MOVE_SPLINE_ELEVATION:
        offset += 4
    if offset != len(body) or not all(map(math.isfinite, position)):
        return None
    return flags, move_time, tuple(position)


class MovementLog:
    """Limits logged movement, letting a change of movement flags skip the interval but not the limit per second."""
    def __init__(self):
        self.ticks = deque(maxlen=MOVE_LOG_PER_SECOND)
        self.flags = None

    def due(self, tick_ns, flags):
        if self.ticks:
            if flags == self.flags and tick_ns - self.ticks[-1] < MOVE_LOG_INTERVAL_NS:
                return False
            if len(self.ticks) == MOVE_LOG_PER_SECOND and tick_ns - self.ticks[0] < 1_000_000_000:
                return False
        self.ticks.append(tick_ns)
        self.flags = flags
        return True


def turn_packet(spawn, move_time, *, flying=False):
    position = (*spawn[:3], (spawn[3] + math.pi / 3) % math.tau)
    return teleport_packet(position, move_time, 1, flying=flying)


def spell_visual_packet(guid, kit):
    # SMSG_PLAY_SPELL_VISUAL reads the full GUID followed by the SpellVisualKit row.
    return struct.pack('<QI', guid, kit)


def mesh_travel_stop(spawn, sequence):
    if sequence == 2:
        return (spawn[0] + 96.0, *spawn[1:])
    if sequence == 3:
        return spawn
    raise ValueError('Unexpected mesh travel sequence')


def world(sock, session, scene, crowd_size=DEFAULT_CROWD_SIZE, return_to_menu=None, camera_turn=None, *,
          flying=False, camera_route=None, camera_updates=None, mesh_travel=None, gameplay_benchmark=False,
          rain=False, snow=False, sand=False,
          world_minute=WORLD_MINUTE, menu_race=1, weather=None, spell_visual_kit=None, photo_mode=False, photo_crowd=False,
          stress_roster=None, stress_laps=1, westfall=None, spawn=None, spawn_map=None):
    roster = {} if (photo_mode and not photo_crowd) or stress_roster is not None or westfall else scene_roster(scene, crowd_size)
    quests = QUEST_STATUS if scene == QUEST else {}
    spawn = spawn_for(scene) if spawn is None else spawn
    map_id, zone, _ = map_for(scene) if spawn_map is None else spawn_map
    home_map = map_id
    if westfall:
        from stress_route import creature_name
        spawn, map_id, zone = westfall.observer, 0, 40
    precipitation = weather or ('sand' if sand else 'snow' if snow else 'rain' if rain or scene in ('rain', 'shoreline') else None)
    outgoing = incoming_cipher = lambda data: data
    with sock.makefile('rb') as incoming:
        def receive():
            header = incoming.read(6)
            if not header:
                return None, b''
            if len(header) != 6:
                raise ValueError('Incomplete world header')
            wire_header = header
            header = incoming_cipher(header)
            size, opcode = int.from_bytes(header[:2], 'big'), little(header[2:])
            if not 4 <= size <= 8192:
                raise ValueError(f'Unexpected world header {wire_header.hex()} decoded={header.hex()}')
            body = incoming.read(size - 4)
            if len(body) != size - 4:
                raise ValueError('Incomplete world body')
            return opcode, body

        def send(opcode, payload):
            header = struct.pack('>H', len(payload) + 2) + struct.pack('<H', opcode)
            sock.sendall(outgoing(header) + payload)

        seed = secrets.token_bytes(4)
        send(0x1EC, struct.pack('<I', 1) + seed + secrets.token_bytes(32))
        opcode, payload = receive()
        if opcode is None:
            return
        end = payload.find(b'\0', 8)
        key = session.get('key')
        if (opcode != 0x1ED or not key or end < 8 or len(payload) < end + 49 or
                little(payload[:4]) != BUILD or payload[8:end].upper() != ACCOUNT):
            raise ValueError('Invalid world authentication message')
        credentials = payload[end + 1:]
        expected = hash_bytes(payload[8:end], bytes(4), credentials[4:8], seed, key)
        if not hmac.compare_digest(expected, credentials[28:48]):
            raise ValueError('World authentication proof mismatch')
        outgoing, incoming_cipher = cipher(key, SERVER_KEY), cipher(key, CLIENT_KEY)
        send(0x1EE, b'\x0c' + bytes(9) + b'\x02')
        send(0x4AB, bytes(4))  # Client cache version.
        send(0x0FD, bytes(32))  # Tutorial flags.
        print('WORLD_AUTH_OK', flush=True)
        in_world = False
        named = set()
        weather_triggered = set()
        pending_camera = None
        route_sequence = 1
        benchmark_requested = benchmark_armed = False
        visual_due = []
        movement_log = MovementLog()

        weather_kind = precipitation or 'clear'
        weather_state = PHOTO_WEATHER[weather_kind]
        pending_destination = None
        photo_intensity = .85 if weather_state else 0.
        flight_speed = 1

        def system_message(text):
            payload = text.encode('ascii') + b'\0'
            send(0x096, struct.pack('<BIQIQI', 0, 0, 0, 0, 0, len(payload)) + payload + b'\0')

        stress = None
        if stress_roster is not None:
            from stress_route import Session
            stress = Session(send, system_message, stress_roster, stress_laps)

        def photo_weather():
            send(0x2F4, struct.pack('<IfB', weather_state, photo_intensity, 1))

        def flight_update():
            send(0x343 if flying else 0x344, packed_guid(1) + struct.pack('<I', 0))
            if not flying:
                send(0x4D0, packed_guid(1) + struct.pack('<I', 0))  # SMSG_MOVE_ENABLE_GRAVITY

        def flight_speed_update():
            send(0x381, packed_guid(1) + struct.pack('<If', 0, 7. * flight_speed))

        def photo_command(words):
            nonlocal flying, flight_speed, world_minute, weather_kind, weather_state, photo_intensity
            nonlocal spawn, pending_destination, pending_camera, route_sequence
            if words == ['spots']:
                return 'Photo spots: ' + ', '.join(PHOTO_DESTINATIONS)
            if not 2 <= len(words) <= 3:
                return PHOTO_HELP
            action, value, *extra = words
            if action == 'weather' and value in PHOTO_WEATHER:
                intensity = extra[0] if extra else '85'
                if not (intensity.isascii() and intensity.isdecimal() and 0 <= int(intensity) <= 100):
                    return 'Weather intensity must be between 0 and 100.'
                weather_kind = value if int(intensity) else 'clear'
                weather_state = PHOTO_WEATHER[weather_kind]
                photo_intensity = int(intensity) / 100 if weather_state else 0.
                photo_weather()
                return f'Weather set to {weather_kind} at {photo_intensity:.0%}.'
            if extra:
                return PHOTO_HELP
            if action == 'fly' and value in ('on', 'off'):
                flying = value == 'on'
                flight_update()
                return f'Flight {value}. Space to ascend, X to descend.'
            if action == 'speed' and value.isascii() and value.isdecimal() and 1 <= int(value) <= 10:
                flight_speed = int(value)
                flight_speed_update()
                return f'Flight speed set to {flight_speed}x.'
            if action == 'time':
                parts = value.split(':')
                if len(parts) != 2 or not all(p.isascii() and p.isdecimal() for p in parts):
                    return 'Use .photo time HH:MM.'
                hour, minute = map(int, parts)
                if not (0 <= hour < 24 and 0 <= minute < 60):
                    return 'Use a time between 00:00 and 23:59.'
                world_minute = hour * 60 + minute
                send(0x042, login_clock(world_minute))
                return f'Time set to {hour:02}:{minute:02}.'
            if action == 'go' and value in PHOTO_DESTINATIONS and pending_camera is None:
                destination_map, position = PHOTO_DESTINATIONS[value]
                if destination_map != map_id:
                    pending_destination = destination_map, position
                    send(0x03F, struct.pack('<I', destination_map))  # SMSG_TRANSFER_PENDING
                    send(0x03E, struct.pack('<I4f', destination_map, *position))  # SMSG_NEW_WORLD
                else:
                    route_sequence += 1
                    now = (time.monotonic_ns() // 1_000_000) & 0xFFFFFFFF
                    send(0x0C7, teleport_packet(position, now, route_sequence, flying=flying))
                    pending_camera = route_sequence
                    spawn = position
                return f'Travelling to {value}.'
            return PHOTO_HELP

        def send_crowd():
            if not (roster or westfall) or map_id != home_map:
                return
            crowd = westfall.packets if westfall else crowd_packets(roster, quests)
            for index, packet in enumerate(crowd):
                # Give the client an update interval between bursts while
                # the loading UI and first scene resources are active.
                if index:
                    time.sleep(.2)
                send(0x0A9, packet)
            print(westfall.stamp if westfall else spawn_record(roster, b''.join(crowd)), flush=True)

        def arm_benchmark():
            nonlocal benchmark_armed
            ready = len(named) == (len(westfall.templates) if westfall else len(roster))
            if benchmark_requested and not benchmark_armed and ready:
                system_message('NorthlightBenchReady')
                benchmark_armed = True
                print(f'BENCH_ARM actors={westfall.count if westfall else len(named)}', flush=True)

        def send_camera_updates(sequence):
            if camera_updates:
                for opcode, payload in camera_updates.get(sequence, ()):
                    send(opcode, payload)

        def end_world():
            nonlocal benchmark_requested, benchmark_armed
            send(0x04C, bytes(4) + b'\x01')
            send(0x04D, b'')
            named.clear()
            weather_triggered.clear()
            visual_due.clear()
            benchmark_requested = benchmark_armed = False
            print('PLAYER_LOGOUT', flush=True)
        while True:
            if in_world and (return_to_menu is not None or camera_turn is not None or camera_route is not None or mesh_travel is not None or visual_due):
                if visual_due and time.monotonic() >= visual_due[0]:
                    visual_due.pop(0)
                    actors = tuple(roster)[:3] or (1,)
                    for guid in actors:
                        send(0x1F3, spell_visual_packet(guid, spell_visual_kit))
                    print(f'SPELL_VISUAL_SENT kit={spell_visual_kit} actors={len(actors)}', flush=True)
                if return_to_menu is not None and return_to_menu.is_file():
                    return_to_menu.unlink()
                    return_to_menu = None
                    end_world()
                    in_world = False
                    continue
                if pending_camera is None and camera_turn is not None and camera_turn.is_file():
                    camera_turn.unlink()
                    camera_turn = None
                    now = (time.monotonic_ns() // 1_000_000) & 0xFFFFFFFF
                    send(0x0C7, turn_packet(spawn, now, flying=flying))
                    pending_camera = 1
                    print('CAMERA_TURN_SENT sequence=1', flush=True)
                travel_ready = mesh_travel is not None and mesh_travel.is_file()
                if pending_camera is None and (travel_ready or (camera_route is not None and not camera_route.empty())):
                    route_sequence += 1
                    if travel_ready:
                        mesh_travel.unlink()
                        position = mesh_travel_stop(spawn, route_sequence)
                    else:
                        position = camera_route.get_nowait()
                    now = (time.monotonic_ns() // 1_000_000) & 0xFFFFFFFF
                    send(0x0C7, teleport_packet(position, now, route_sequence, flying=flying))
                    send_camera_updates(route_sequence)
                    pending_camera = route_sequence
                    print(f'CAMERA_ROUTE_SENT sequence={route_sequence}', flush=True)
                if not select.select([sock], [], [], .25)[0]:
                    continue
            opcode, body = receive()
            if opcode is None:
                return
            if opcode == 0x037:
                send(0x03B, character_list(spawn, map_id=map_id, zone=zone, race=menu_race))
                print('CHAR_LIST', flush=True)
            elif opcode == 0x4FF and photo_mode:
                send(0x209, account_data_times(0x15))
            elif opcode == 0x03D and body == struct.pack('<Q', 1) and not in_world:
                send(0x236, struct.pack('<I4f', map_id, *spawn))
                if photo_mode:
                    send(0x209, account_data_times(0xEA))
                send(0x042, login_clock(world_minute))
                send(0x12A, bytes(5))  # Initial spell and cooldown counts.
                send(0x0A9, player_create(spawn, flying=flying))
                send_camera_updates(1)
                if flying:
                    send(0x343, packed_guid(1) + struct.pack('<I', 0))  # SMSG_MOVE_SET_CAN_FLY
                    print('PLAYER_FLIGHT_ENABLED', flush=True)
                send_crowd()
                send(0x390, bytes(4))  # Time sync request.
                if photo_mode:
                    system_message('Northlight Photo Mode. Enter .photo help in Say chat.')
                    flight_speed_update()
                print(f'PLAYER_SPAWN map={map_id} position={spawn}', flush=True)
                in_world = True
                if stress:
                    stress.arrive()
            elif opcode == 0x1DC and len(body) == 8:
                send(0x1DD, body[:4])
            elif opcode == 0x182 and len(body) == 8 and little(body) in quests:
                send(0x183, body + bytes((quests[little(body)],)))
            elif opcode == 0x417 and quests and in_world:
                status = b''.join(struct.pack('<QB', guid, value) for guid, value in quests.items())
                send(0x418, struct.pack('<I', len(quests)) + status)
            elif opcode == 0x095 and in_world:
                if gameplay_benchmark and (message := gameplay_message(body)):
                    if stress:
                        stress.message(message)
                    elif message == 'arm':
                        benchmark_requested = True
                        arm_benchmark()
                    elif benchmark_armed and message in ('start', 'right', 'done'):
                        print(f'BENCH phase={message} tick_ns={benchmark_clock_ns()}', flush=True)
                        if message == 'start' and spell_visual_kit:
                            start = time.monotonic()
                            visual_due[:] = [start, start + 2.5, start + 5.0]
                        elif message == 'done':
                            visual_due.clear()
                    elif benchmark_armed and message.startswith('effects:'):
                        print(f'BENCH_EFFECTS {message.removeprefix("effects:")}', flush=True)
                    elif benchmark_armed and (message.startswith(('header:', 'data:')) or message == 'complete'):
                        print(f'BENCH_PAYLOAD {message}', flush=True)
                elif scene == RATCHET_PAN and (phase := ratchet_camera_marker(body)):
                    tick = ctypes.windll.kernel32.GetTickCount() & 0xffffffff
                    print(f'RATCHET_CAMERA phase={phase} tick={tick}', flush=True)
                elif photo_mode and pending_destination is None and (command := photo_message(body)) is not None:
                    reply = photo_command(command)
                    system_message(reply)
                    print(f'PHOTO_COMMAND {reply}', flush=True)
            elif stress and stress.pending == 'world' and opcode == 0x0DC and not body:
                map_id = map_for(stress.stop.scene)[0]
                spawn = spawn_for(stress.stop.scene)
                send(0x0A9, player_create(spawn, flying=True))
                flight_update()
                send(0x390, bytes(4))
                stress.arrive()
            elif stress and stress.pending == 'local' and opcode == 0x0C7 and len(body) == 10 and (
                    body[:6] == packed_guid(1) + struct.pack('<I', stress.visit + 1)):
                spawn = spawn_for(stress.stop.scene)
                stress.arrive()
            elif westfall and opcode == 0x060 and len(body) == 12:
                entry = little(body[:4])
                if entry in westfall.templates:
                    send(0x061, creature_name(entry, westfall.templates[entry]))
                    if entry not in named:
                        named.add(entry)
                        print(f'NPC_TEMPLATE entry={entry}', flush=True)
                        arm_benchmark()
            elif stress and opcode == 0x060 and len(body) == 12:
                stress.query(little(body[:4]))
            elif stress and in_world and (opcode, len(body)) in ((0x1F4, 4), (0x391, 8)):
                if not stress.pending:
                    stress.weather()
            elif photo_mode and opcode == 0x0DC and not body and pending_destination is not None:
                map_id, spawn = pending_destination
                pending_destination = None
                send(0x0A9, player_create(spawn, flying=flying))
                flight_update()
                flight_speed_update()
                photo_weather()
                send_crowd()
                print(f'PHOTO_WORLD map={map_id} position={spawn}', flush=True)
            elif (opcode == 0x0C7 and pending_camera is not None and len(body) == 10 and
                  body[:6] == packed_guid(1) + struct.pack('<I', pending_camera)):
                label = 'CAMERA_TURN_ACK' if pending_camera == 1 else 'CAMERA_ROUTE_ACK'
                print(f'{label} sequence={pending_camera}', flush=True)
                pending_camera = None
            elif photo_mode and in_world and (opcode, len(body)) == (0x1F4, 4):
                photo_weather()
            elif precipitation and in_world and (opcode, len(body)) in ((0x1F4, 4), (0x391, 8)):
                if opcode not in weather_triggered:
                    body = weather_packet(precipitation)
                    send(0x2F4, body)
                    weather_triggered.add(opcode)
                    print(f'WEATHER_SENT kind={precipitation} source={opcode:03x} packet={body.hex()}', flush=True)
            elif opcode == 0x050 and len(body) == 8:
                guid = little(body)
                if guid == 1 or guid in roster:
                    name, _, (race, sex, _, player_class, _), _ = roster.get(guid, (PLAYER, spawn, LOCAL_APPEARANCE, ()))
                    send(0x051, packed_guid(guid) + b'\0' + name + bytes((0, race, sex, player_class, 0)))
                    if guid != 1 and guid not in named:
                        named.add(guid)
                        print(f'CROWD_NAME guid={guid}', flush=True)
                        if guid in quests:
                            send(0x183, struct.pack('<QB', guid, quests[guid]))
                            print(f'QUEST_GIVER_STATUS guid={guid} status={quests[guid]}', flush=True)
                        arm_benchmark()
            elif opcode in MOVEMENT_OPCODES and in_world:
                tick = benchmark_clock_ns()
                movement = parse_movement(body)
                if movement_log.due(tick, movement and movement[0]):
                    if movement is None:
                        print(f'PLAYER_MOVE_MALFORMED tick_ns={tick} opcode={opcode:03x} size={len(body)}', flush=True)
                    else:
                        flags, _, (x, y, z, facing) = movement
                        print(f'PLAYER_MOVE tick_ns={tick} map={map_id} position={x:.3f},{y:.3f},{z:.3f} '
                              f'facing={facing:.4f} flags={flags:08x} opcode={opcode:03x}', flush=True)
            elif opcode == 0x04B and in_world:
                end_world()
                in_world = False


def listen(port):
    server = socket.socket()
    server.bind(('127.0.0.1', port))
    server.listen(1)
    return server


def serve(server, handler):
    while True:
        connection, _ = server.accept()
        with connection:
            connection.settimeout(90)
            try:
                handler(connection)
            except (ValueError, OSError) as error:
                detail = (f'{type(error).__name__} errno={error.errno} winerror={getattr(error, "winerror", None)}'
                          if isinstance(error, OSError) else str(error))
                print(f'CONNECTION_ENDED {detail}', flush=True)


def main():
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument('--auth-port', type=int, default=3724)
    parser.add_argument('--scene', choices=SCENES, default='solo')
    parser.add_argument('--spawn', nargs='+', metavar='X,Y,Z,O',
                        help='Override the scene spawn position and facing orientation in radians (X Y Z O or X,Y,Z,O)')
    parser.add_argument('--spawn-map', metavar='MAP',
                        help='Override the scene map (0/Azeroth, 1/Kalimdor, 530/Expansion01/Outland, 571/Northrend); requires --spawn')
    parser.add_argument('--return-to-menu', type=Path, help='Private runner marker for a server-initiated logout')
    parser.add_argument('--mesh-travel', type=Path, help='Private marker for two fixed mesh streaming stops')
    parser.add_argument('--camera-turn', type=Path, help='Private runner marker for a same-position heading change')
    parser.add_argument('--flying', action='store_true', help='Spawn the local player in flight with gravity disabled')
    parser.add_argument('--crowd-size', type=int, choices=(SMALL_BENCHMARK_CROWD, *CROWD_SIZES),
                        default=DEFAULT_CROWD_SIZE, metavar='8,50..128')
    parser.add_argument('--gameplay-benchmark', action='store_true', help='Authorize the in-world timing add-on')
    parser.add_argument('--photo-mode', action='store_true', help='Enable solo travel and live .photo commands in Say chat')
    parser.add_argument('--photo-crowd', action='store_true', help='Keep the scene characters in photo mode')
    parser.add_argument('--spell-visual-kit', type=int, help='Play the selected installed SpellVisualKit on fixture actors')
    weather_fixture = parser.add_mutually_exclusive_group()
    weather_fixture.add_argument('--rain', action='store_true', help='Send the heavy rain fixture in this scene')
    weather_fixture.add_argument('--snow', action='store_true', help='Send the heavy snow fixture in this scene')
    weather_fixture.add_argument('--sand', action='store_true', help='Send the sandstorm fixture in this scene')
    weather_fixture.add_argument('--weather', choices=WEATHER_STATES, help='Send a heavy weather fixture')
    parser.add_argument('--world-minute', type=int, choices=range(1440), default=WORLD_MINUTE,
                        metavar='0..1439', help='Frozen world clock, in minutes after midnight')
    parser.add_argument('--menu-race', type=int, choices=(1, 2, 3, 4), default=1,
                        help='Human, orc, dwarf or night elf character-menu backdrop, before entering the human gameplay fixture')
    parser.add_argument('--westfall-npcs', type=Path, help='Use a 512-creature Forever Westfall scene.json')
    parser.add_argument('--stress-roster', type=Path, help='Private stress route asset catalog')
    parser.add_argument('--stress-laps', type=int, choices=(1, 2), default=1)
    args = parser.parse_args()
    spawn = None
    if args.spawn is not None:
        try:
            spawn = parse_spawn(args.spawn)
        except ValueError as error:
            parser.error(f'--spawn: {error}')
        if args.westfall_npcs or args.stress_roster:
            parser.error('--spawn cannot be combined with --westfall-npcs or --stress-roster')
    spawn_map = None
    if args.spawn_map is not None:
        if spawn is None:
            parser.error('--spawn-map requires --spawn')
        try:
            spawn_map = parse_spawn_map(args.spawn_map)
        except ValueError as error:
            parser.error(f'--spawn-map: {error}')
    westfall = None
    if args.westfall_npcs:
        if (not args.gameplay_benchmark or args.scene != 'm2-stress' or args.photo_mode
                or args.spell_visual_kit is not None or args.stress_roster or args.flying):
            parser.error('Westfall NPCs require the stationary m2-stress gameplay benchmark')
        from forever_m2_fixture import WestfallCrowd
        westfall = WestfallCrowd(args.westfall_npcs)
    stress_roster = None
    if args.stress_roster:
        if not (args.gameplay_benchmark and args.flying and args.scene == RATCHET_PAN):
            parser.error('The stress route requires a flying Ratchet gameplay fixture')
        from stress_route import load_catalog
        stress_roster = load_catalog(args.stress_roster)
    if args.photo_crowd and not args.photo_mode:
        parser.error('--photo-crowd requires --photo-mode')
    if args.crowd_size == SMALL_BENCHMARK_CROWD and not (args.gameplay_benchmark or args.photo_crowd):
        parser.error('The 8-player crowd requires --gameplay-benchmark or --photo-crowd')
    if args.spell_visual_kit is not None and (not args.gameplay_benchmark or not 1 <= args.spell_visual_kit <= 0xFFFFFFFF):
        parser.error('A spell visual kit must be a positive uint32 on the gameplay benchmark')
    if args.photo_mode and (args.gameplay_benchmark or (args.scene == QUEST and not args.photo_crowd)):
        parser.error('Photo mode cannot run the benchmark, and the quest scene needs --photo-crowd')
    session = {}
    with listen(args.auth_port) as auth, listen(0) as game:
        port = game.getsockname()[1]
        thread = threading.Thread(target=serve, args=(auth, lambda sock: login(sock, port, session)), daemon=True)
        thread.start()
        print(f'READY auth={auth.getsockname()[1]} world={port}', flush=True)
        serve(game, lambda sock: world(sock, session, args.scene, args.crowd_size, args.return_to_menu,
                                       args.camera_turn, flying=args.flying, mesh_travel=args.mesh_travel, gameplay_benchmark=args.gameplay_benchmark,
                                       rain=args.rain, snow=args.snow, sand=args.sand,
                                       world_minute=args.world_minute, menu_race=args.menu_race,
                                       weather=args.weather, spell_visual_kit=args.spell_visual_kit,
                                       photo_mode=args.photo_mode, photo_crowd=args.photo_crowd, stress_roster=stress_roster,
                                       stress_laps=args.stress_laps, westfall=westfall, spawn=spawn, spawn_map=spawn_map))


if __name__ == '__main__':
    main()
