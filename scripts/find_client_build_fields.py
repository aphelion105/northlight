#!/usr/bin/env python3
"""Find the per-build fields of a WowClient64.exe for northlight-client-builds.json.

Usage: python scripts/find_client_shadow_fields.py <WowClient64.exe> [--merge <northlight-client-builds.json>]

Prints a JSON object holding one build entry, keyed by the SHA-256 of the exe, ready to paste into the "builds" object of
northlight-client-builds.json (src/vklayer/). --merge instead prints the whole file with the entry added or replaced; the
entry's existing "frame", "precipitation" and "sky" sections are kept.
Progress and warnings go to stderr, so stdout is always valid JSON.

The "frame", "precipitation" and "sky" sections (see src/world/client_builds.h) are derived too; a section whose code is not
found is left out with a warning, and --merge keeps the entry's existing one.

How the fields are found (x86-64 byte patterns; the script never disassembles generally):
  registration  `lea rcx,[extShadowQuality]` .. `lea rax,[callback]` .. `call` .. `mov [cvar],rax`  -> cvar global, proof #1
  callback      the registered change handler; its last call is the mode setter                          -> proof #2
  mode setter   `mov [quality],reg` followed by `mov dword [dirty],1` and the function's return            -> quality, dirty, proof #3
  consumers     a load of the dirty flag, a store that clears it, and the `quality < 1` early exit        -> proofs #4-#6 (optional)
  frame         the serial getter, UsedThisFrame, the serial increment, the two BeginCommandBuffer calls, the open publish
  precipitation Weather::GetType, the world update's call, the sky's weather intensity, the storm remap, the clock store
  sky           the six cloud colour reads of the cloud bump map setup, the default cloud density and weather intensity reads
Each proof is {rva,size,hash}, hash being FNV-1a 64 of the code bytes, as NorthlightX64World::verifyCode computes it. Run the
result through the layer (STATICSUN native owned=... in northlight.vulkan.log) before trusting it.
"""
import argparse
import bisect
import hashlib
import json
import re
import struct
import sys
from pathlib import Path

NAME = b'extShadowQuality\0'
MAX_PROOF = 80  # NorthlightX64World::verifyCode's buffer
KEPT_SECTIONS = ('frame', 'precipitation', 'sky')


class Image:
    def __init__(self, data):
        self.data = data
        if data[:2] != b'MZ':
            raise SystemExit('not a PE file')
        self.nt = struct.unpack_from('<I', data, 0x3c)[0]
        if data[self.nt:self.nt + 4] != b'PE\0\0' or struct.unpack_from('<H', data, self.nt + 4)[0] != 0x8664:
            raise SystemExit('not an x64 PE file')
        count, = struct.unpack_from('<H', data, self.nt + 6)
        optional_size, = struct.unpack_from('<H', data, self.nt + 20)
        self.timestamp, = struct.unpack_from('<I', data, self.nt + 8)
        self.image_size, = struct.unpack_from('<I', data, self.nt + 24 + 56)
        self.sections = {}
        for i in range(count):
            o = self.nt + 24 + optional_size + i * 40
            name = data[o:o + 8].rstrip(b'\0').decode('ascii', 'replace')
            virtual_size, rva, raw_size, raw = struct.unpack_from('<IIII', data, o + 8)
            self.sections[name] = (rva, virtual_size, raw, raw_size)
        for needed in ('.text', '.rdata', '.data', '.pdata'):
            if needed not in self.sections:
                raise SystemExit(f'no {needed} section')
        rva, size, raw, raw_size = self.sections['.text']
        self.text_rva, self.text = rva, data[raw:raw + min(size, raw_size)]
        rva, size, raw, raw_size = self.sections['.pdata']
        table = data[raw:raw + raw_size]
        self.functions = [struct.unpack_from('<II', table, i) for i in range(0, len(table) - 11, 12)]
        self.function_starts = [f[0] for f in self.functions]

    def in_data(self, rva, size=4):
        start, vsize, _, _ = self.sections['.data']
        return start <= rva and rva + size <= start + vsize

    def dword(self, rva):
        for start, vsize, raw, raw_size in self.sections.values():
            if start <= rva and rva + 4 <= start + min(vsize, raw_size):
                return struct.unpack_from('<I', self.data, raw + rva - start)[0]
        return None

    def code(self, rva, size):
        o = rva - self.text_rva
        return self.text[o:o + size] if 0 <= o and o + size <= len(self.text) else b''

    def function(self, rva):
        i = bisect.bisect_right(self.function_starts, rva) - 1
        if i >= 0 and self.functions[i][0] <= rva < self.functions[i][1]:
            return self.functions[i]
        return None

def fnv1a(data):
    h = 0xcbf29ce484222325
    for c in data:
        h = ((h ^ c) * 0x100000001b3) & 0xffffffffffffffff
    return h


def disp_at(image, at):
    return struct.unpack_from('<i', image.text, at)[0]


def rip_refs(image, target, tail=0):
    """All offsets k where text[k:k+4] is a disp32 that points at `target` when the instruction ends at k+4+tail."""
    out = []
    text = image.text
    n = len(text) - 4
    unpack = struct.unpack_from
    base = image.text_rva
    for k in range(n):
        if base + k + 4 + tail + unpack('<i', text, k)[0] == target:
            out.append(k)
    return out


def find_registration(image, name_rva):
    """Yield (start_offset, callback_rva, cvar_rva, end_offset) for `lea rcx,[name]; ...; lea rax,[cb]; ...; call; mov [cvar],rax`."""
    text = image.text
    for k in rip_refs(image, name_rva):
        if text[k - 3:k] != b'\x48\x8d\x0d':
            continue
        start = k - 3
        window = text[start:start + 160]
        lea = window.find(b'\x48\x8d\x05', 7)
        if lea < 0:
            continue  # a lookup by name, not a registration
        callback = image.text_rva + start + lea + 7 + struct.unpack_from('<i', window, lea + 3)[0]
        call = window.find(b'\xe8', lea + 7)
        while call >= 0:
            store = window.find(b'\x48\x89\x05', call + 5)
            if 0 <= store <= call + 5 + 40:
                end = start + store + 7
                cvar = image.text_rva + end + struct.unpack_from('<i', window, store + 3)[0]
                yield start, callback, cvar, end
                break
            call = window.find(b'\xe8', call + 1)


def last_call(image, function):
    begin, end = function
    code = image.code(begin, end - begin)
    calls = [m.start() for m in re.finditer(b'\xe8', code) if m.start() + 5 <= len(code)]
    for at in reversed(calls):
        target = begin + at + 5 + struct.unpack_from('<i', code, at + 1)[0]
        if image.function(target) and image.function(target)[0] == target:
            return target
    return None


def find_setter_fields(image, setter):
    """`mov [quality],reg` immediately followed by `mov dword [dirty],1`, inside the setter."""
    begin, end = image.function(setter)
    code = image.code(begin, end - begin)
    for m in re.finditer(b'[\x05\x0d\x15\x1d\x25\x2d\x35\x3d]', code):
        at = m.start()
        if at < 1 or code[at - 1] != 0x89 or code[at + 5:at + 7] != b'\xc7\x05' or code[at + 11:at + 15] != b'\x01\x00\x00\x00':
            continue
        quality = begin + at + 5 + struct.unpack_from('<i', code, at + 1)[0]
        dirty = begin + at + 11 + 4 + struct.unpack_from('<i', code, at + 7)[0]
        store = begin + at - 1
        ret = code.find(b'\xc3', at + 15)
        if ret < 0:
            continue
        first = store - 5 if code[at - 6:at - 1] == b'\xb8\x01\x00\x00\x00' else store
        return quality, dirty, first, begin + ret + 1 - first
    return None


def proof(image, rva, size, label, warnings, required):
    code = image.code(rva, size)
    if not code or size > MAX_PROOF:
        warnings.append(f'{label}: {size} bytes at {rva:#x} unusable' + (' (REQUIRED)' if required else ''))
        return None
    return {'rva': f'{rva:#x}', 'size': size, 'hash': f'{fnv1a(code):#018x}'}


def consumers(image, quality, dirty, setter):
    """Optional proofs from the code that reads and clears the dirty flag and exits at quality level zero."""
    found = []
    skip = image.function(setter)

    def outside(k):
        return not (skip and skip[0] <= image.text_rva + k < skip[1])
    text = image.text
    # dirty read: `mov r32,[dirty]` then `test eax,eax; je` soon after
    for k in rip_refs(image, dirty):
        if outside(k) and text[k - 2] == 0x8b and (text[k - 1] & 0xc7) == 0x05 and b'\x85\xc0\x0f\x84' in text[k + 4:k + 20]:
            s = k - 2
            found.append(('dirty read', image.text_rva + s, 23))
            break
    # dirty clear: `mov [dirty],r32` (optionally REX-prefixed)
    for k in rip_refs(image, dirty):
        if outside(k) and text[k - 2] == 0x89 and (text[k - 1] & 0xc7) == 0x05:
            s = k - 3 if text[k - 3] in (0x44, 0x41, 0x45, 0x4c) else k - 2
            found.append(('dirty clear', image.text_rva + s, 14))
            break
    # level-zero exit: `mov r32,[quality]; cmp r32,1; jl`
    for k in rip_refs(image, quality):
        if outside(k) and text[k - 2] == 0x8b and (text[k - 1] & 0xc7) == 0x05 and text[k + 4] == 0x83 and text[k + 6] == 0x01 and text[k + 7:k + 9] == b'\x0f\x8c':
            found.append(('level-zero exit', image.text_rva + k - 2, 15))
            break
    return found


def derive(image, warnings):
    rdata_rva, rdata_size, rdata_raw, _ = image.sections['.rdata']
    names = [m.start() for m in re.finditer(re.escape(NAME), image.data)]
    names = [rdata_rva + o - rdata_raw for o in names if rdata_raw <= o < rdata_raw + rdata_size]
    if not names:
        raise SystemExit('extShadowQuality string not found in .rdata')
    for name_rva in names:
        for start, callback, cvar, end in find_registration(image, name_rva):
            break
        else:
            continue
        break
    else:
        raise SystemExit('no extShadowQuality registration (lea rcx / lea rax callback / call / mov [cvar],rax) found')
    function = image.function(callback)
    if not function or function[0] != callback:
        raise SystemExit(f'callback {callback:#x} is not a function start')
    setter = last_call(image, function)
    if setter is None:
        raise SystemExit('the callback calls no function')
    fields = find_setter_fields(image, setter)
    if fields is None:
        raise SystemExit(f'mode setter {setter:#x} has no `mov [quality],reg; mov dword [dirty],1`')
    quality, dirty, tail_rva, tail_size = fields
    for label, rva in (('quality', quality), ('dirty', dirty)):
        if not image.in_data(rva):
            raise SystemExit(f'{label} {rva:#x} is outside .data')
    if not image.in_data(cvar, 8):
        raise SystemExit(f'cvar {cvar:#x} is outside .data')
    proofs = [
        proof(image, image.text_rva + start, end - start, 'registration', warnings, True),
        proof(image, function[0], function[1] - function[0], 'callback', warnings, True),
        proof(image, tail_rva, tail_size, 'setter tail', warnings, True),
    ]
    for label, rva, size in consumers(image, quality, dirty, setter):
        proofs.append(proof(image, rva, size, label, warnings, False))
    for label in ('dirty read', 'dirty clear', 'level-zero exit'):
        if label not in [c[0] for c in consumers(image, quality, dirty, setter)]:
            warnings.append(f'{label}: pattern not found, proof omitted')
    if not all(proofs[:3]):
        raise SystemExit('a required proof is unusable: ' + '; '.join(warnings))
    print(f'registration {image.text_rva + start:#x}, callback {callback:#x}, setter {setter:#x}', file=sys.stderr)
    return {
        'note': f'WowClient64.exe, PE timestamp {image.timestamp:#x}, image size {image.image_size:#x}',
        'quality': f'{quality:#x}', 'dirty': f'{dirty:#x}', 'cvar': f'{cvar:#x}',
        'proofs': [p for p in proofs if p],
    }


def wild(*parts):
    """Regex for code bytes; None stands for a four byte displacement."""
    return b''.join(re.escape(p) if isinstance(p, bytes) else b'.{4}' for p in parts)


def sites(image, pattern):
    return [m.start() for m in re.finditer(pattern, image.text, re.S)]


def target(image, at, end):
    """RVA addressed by the rip-relative disp32 at text offset `at`, in an instruction ending at text offset `end`."""
    return image.text_rva + end + struct.unpack_from('<i', image.text, at)[0]


def need(proofs):
    if not all(proofs):
        raise LookupError('a proof is unusable')
    return proofs


def frame_getters(image):
    """Yield the location, size and referenced globals of each serial getter."""
    patterns = (
        # cmp [open],0; mov rax,[serial]; jne return; inc rax; ret
        (wild(b'\x80\x3d', None, b'\x00\x48\x8b\x05', None, b'\x75\x03\x48\xff\xc0\xc3'),
         (2, 7), (10, 14)),
        # mov rax,[serial]; cmp [open],0; lea rcx,[rax+1]; cmove rax,rcx; ret
        (wild(b'\x48\x8b\x05', None, b'\x80\x3d', None, b'\x00\x48\x8d\x48\x01\x48\x0f\x44\xc1\xc3'),
         (9, 14), (3, 7)),
    )
    for pattern, (open_disp, open_end), (serial_disp, serial_end) in patterns:
        for match in re.finditer(pattern, image.text, re.S):
            at = match.start()
            yield (at, match.end() - at, target(image, at + open_disp, at + open_end),
                   target(image, at + serial_disp, at + serial_end))


def derive_frame(image, warnings):
    """The renderer frame's open flag and serial, from the serial getter and the code that publishes and uses them."""
    rva = image.text_rva
    for at, getter_size, open_, serial in frame_getters(image):
        used = [k for k in sites(image, wild(b'\x80\x3d', None, b'\x00\x74\x0c\x48\x3b\x0d', None, b'\x75\x03\xb0\x01\xc3\x32\xc0\xc3'))
                if target(image, k + 2, k + 7) == open_ and target(image, k + 12, k + 16) == serial]
        increment = [k for k in sites(image, wild(b'\x48\xff\x05', None, b'\x48\x8b\xcb\x48\x83\xc4\x20\x5b\xe9', None))
                     if target(image, k + 3, k + 7) == serial]
        publish = [k for k in sites(image, wild(b'\x66\xc7\x05', None, b'\x01\x00')) if target(image, k + 3, k + 9) == open_]
        if len(used) != 1 or len(increment) != 1 or len(publish) != 1:
            continue
        begin = sites(image, wild(b'\xff\x57\x78\x85\xc0\x0f\x85', None, b'\x48\x8b\x0b\x48\x8d\x54\x24\x20\xff\x57\x78\x85\xc0\x0f\x85', None))
        if len(begin) != 1:
            continue
        return {'open': f'{open_:#x}', 'serial': f'{serial:#x}', 'proofs': need([
            proof(image, rva + at, getter_size, 'frame serial getter', warnings, True),
            proof(image, rva + used[0], 24, 'used this frame', warnings, True),
            proof(image, rva + increment[0], 20, 'frame increment', warnings, True),
            proof(image, rva + begin[0], 30, 'begin command buffers', warnings, True),
            proof(image, rva + publish[0], 9, 'frame open publish', warnings, True)])}
    raise LookupError('no serial getter with matching users')


GET_TYPE = bytes.fromhex('4883b940010000007406b801000000c3' '4883b948010000007406b802000000c3' '488b8150010000' '48f7d8' '1bc0' '83e003' 'c3')


def derive_precipitation(image, warnings):
    """The weather slot, clock and storm constants, from the weather wind read and the storm intensity remap."""
    rva = image.text_rva
    wind = sites(image, wild(b'\x48\x8b\x05', None, b'\xf3\x0f\x10\x80\x9c\x01\x00\x00\xf3\x0f\x10\x90\xa0\x01\x00\x00'))
    storm = sites(image, rb'\xf3\x0f\x11[\x40-\x47]\x08\xf3\x0f\x5c\x05.{4}\xf3\x0f\x59\x05.{4}\xf3\x0f\x5f.')
    get_type = sites(image, re.escape(GET_TYPE))
    clock = sites(image, wild(b'\xf3\x0f\x58\xd0\x89\x15', None, b'\xf3\x0f\x11\x05', None, b'\xf3\x0f\x2c\xc1'))
    if len(wind) != 1 or len(storm) != 1 or len(get_type) != 1 or len(clock) != 1:
        raise LookupError(f'expected one wind read, storm remap, GetType and clock store, found {len(wind)}, {len(storm)}, {len(get_type)}, {len(clock)}')
    slot = target(image, wind[0] + 3, wind[0] + 7)
    quarter, third = target(image, storm[0] + 9, storm[0] + 13), target(image, storm[0] + 17, storm[0] + 21)
    if image.dword(quarter) != 0x3e800000 or image.dword(third) != 0x3faaaaab:
        raise LookupError('the storm remap constants are not 0.25 and 4/3')
    tick = target(image, clock[0] + 6, clock[0] + 10)
    # Weather::Update is the call target just ahead of the wind read it contains.
    callers = [k for k in sites(image, wild(b'\x48\x8b\x0d', None, b'\xe8', None))
               if target(image, k + 3, k + 7) == slot and rva + wind[0] - 0x400 < target(image, k + 8, k + 12) <= rva + wind[0]]
    sky = [m for m in re.finditer(rb'\x48\x8b\x05.{4}.{0,40}?\xf3\x0f\x10\x40\x28\xf3\x0f\x59\x40\x14.{0,20}?\xf3\x0f\x11[\x40-\x7f]\x4c', image.text, re.S)
           if target(image, m.start() + 3, m.start() + 7) == slot]
    if len(callers) != 1 or len(sky) != 1:
        raise LookupError(f'expected one Weather::Update call and one sky weather intensity read, found {len(callers)}, {len(sky)}')
    return {'weatherSlot': f'{slot:#x}', 'updateTick': f'{tick:#x}', 'quarter': f'{quarter:#x}', 'fourThirds': f'{third:#x}', 'proofs': need([
        proof(image, rva + get_type[0], len(GET_TYPE), 'Weather::GetType', warnings, True),
        proof(image, rva + callers[0], 12, 'world update', warnings, True),
        proof(image, rva + sky[0].start(), sky[0].end() - sky[0].start(), 'sky weather intensity', warnings, True),
        proof(image, rva + storm[0], 25, 'storm remap', warnings, True),
        proof(image, rva + clock[0] + 4, 14, 'clock store', warnings, True)])}


# Offsets into the sky block of the cloud band bytes the bump map setup reads, in the order it reads them.
CLOUD_COLOURS = (('lit red', 0x126), ('lit blue', 0x124), ('sun red', 0x122), ('sun blue', 0x120), ('shaded red', 0x12a), ('shaded blue', 0x128))


def reads(image, pattern, disp_at, end):
    found = {}
    for k in sites(image, pattern):
        found.setdefault(target(image, k + disp_at, k + end), []).append(k)
    return found


def derive_sky(image, warnings):
    """The sky block, from the one function that reads all six cloud band colours, plus its density and weather intensity reads."""
    rva = image.text_rva
    bytes_ = reads(image, rb'\x0f\xb6[\x05\x0d\x15\x1d\x25\x2d\x35\x3d].{4}', 3, 7)
    floats = reads(image, rb'\xf3\x0f\x10[\x05\x0d\x15\x1d\x25\x2d\x35\x3d].{4}', 4, 8)
    for base in sorted(bytes_):
        sky = base - 0x120
        found = [bytes_.get(sky + offset, []) for _, offset in CLOUD_COLOURS]
        if any(len(ks) != 1 for ks in found) or len({image.function(rva + ks[0]) for ks in found}) != 1:
            continue
        density, intensity = floats.get(sky + 0x158, []), floats.get(sky + 0x4c, [])
        if len(density) != 1 or len(intensity) != 1:
            continue
        proofs = [proof(image, rva + ks[0], 7, label, warnings, True) for (label, _), ks in zip(CLOUD_COLOURS, found)]
        proofs += [proof(image, rva + density[0], 8, 'cloud density', warnings, True),
                   proof(image, rva + intensity[0], 8, 'sky weather intensity read', warnings, True)]
        return {'info': f'{sky:#x}', 'proofs': need(proofs)}
    raise LookupError('no sky block whose six cloud colours one function reads')


def derive_sections(image, warnings):
    sections = {}
    for name, make in (('frame', derive_frame), ('precipitation', derive_precipitation), ('sky', derive_sky)):
        try:
            sections[name] = make(image, warnings)
        except LookupError as error:
            warnings.append(f'{name}: {error}; section omitted')
    return sections


def format_entry(sha, entry):
    lines = [f'"{sha}": {{', f'  "note": {json.dumps(entry["note"])},']
    for key in ('quality', 'dirty', 'cvar'):
        lines.append(f'  "{key}": "{entry[key]}",')
    lines.append('  "proofs": [')
    rows = [f'    {{"rva": "{p["rva"]}", "size": {p["size"]}, "hash": "{p["hash"]}"}}' for p in entry['proofs']]
    lines.append(',\n'.join(rows))
    closing = [f'  ]{"," if any(name in entry for name in KEPT_SECTIONS) else ""}']
    lines += closing
    sections = [name for name in KEPT_SECTIONS if name in entry]
    for n, name in enumerate(sections):
        value = entry[name]
        lines.append(f'  "{name}": {{')
        keys = [k for k in value if k != 'proofs']
        lines += [f'    "{k}": "{value[k]}",' for k in keys]
        lines.append('    "proofs": [')
        lines.append(',\n'.join(f'      {{"rva": "{p["rva"]}", "size": {p["size"]}, "hash": "{p["hash"]}"}}' for p in value['proofs']))
        lines += ['    ]', '  }' + (',' if n + 1 < len(sections) else '')]
    lines.append('}')
    return '\n'.join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('exe', type=Path)
    parser.add_argument('--merge', type=Path, help='print this builds file with the entry added or replaced')
    args = parser.parse_args()
    data = args.exe.read_bytes()
    sha = hashlib.sha256(data).hexdigest()
    warnings = []
    image = Image(data)
    entry = derive(image, warnings)
    entry.update(derive_sections(image, warnings))
    for w in warnings:
        print('warning:', w, file=sys.stderr)
    if args.merge:
        document = json.loads(args.merge.read_text(encoding='utf-8')) if args.merge.exists() else {}
        builds = document.setdefault('builds', {})
        entry.update({k: v for k, v in builds.get(sha, {}).items() if k in KEPT_SECTIONS and k not in entry})
        builds[sha] = entry
        print(json.dumps(document, indent=2))
    else:
        print(format_entry(sha, entry))


if __name__ == '__main__':
    main()
