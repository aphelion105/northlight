"""Keep a rigid doodad's opaque base and additive overlay in one native pass."""
import struct

from world_scene_builder import array, skin_vertex_indices


def paired_skin(model, skin, materials):
    """Return a local override only for a proven two-pass, single-section skin."""
    if len(skin) < 48 or skin[:4] != b'SKIN':
        return None
    count, offset = struct.unpack_from('<II', skin, 36)
    sections, start = struct.unpack_from('<II', skin, 28)
    if count != 2 or sections != 1 or start < 48 or offset < start + 48:
        return None
    base, glow = array(skin, offset, count, '<2B11H')
    if (base[3] or glow[3] or base[7] != 0 or glow[7] != 1 or
            not (base[0] & glow[0] & 0x10) or base[8] != 1 or glow[8] != 1):
        return None
    if materials[base[6]] != (0, 0) or materials[glow[6]] != (17, 4):
        return None
    indices = skin_vertex_indices(model, skin)
    first, size = struct.unpack_from('<HH', skin, start + 8)
    if not size or size % 3 or first + size > len(indices):
        return None
    # The client hashes the two layers independently for instancing. If one
    # becomes a singleton, the base can overwrite its own earlier additive draw.
    # Do not change the global M2BatchDoodads setting or either material.
    result = bytearray(skin)
    for i in range(count):
        result[offset + 24*i] &= ~0x10
    return bytes(result)


def ordered_doodads(assets):
    overrides = {}
    rejected = 0
    for name in sorted(assets.providers):
        if not (name.startswith('world\\') and '\\doodads\\' in name and name.endswith('.m2')):
            continue
        try:
            model = assets.read(name)
            if (len(model) < 304 or model[:8] != b'MD20\x08\x01\0\0' or
                    struct.unpack_from('<I', model, 44)[0] != 1):
                continue
            views = struct.unpack_from('<I', model, 68)[0]
            count, offset = struct.unpack_from('<II', model, 112)
            if not 1 <= views <= 4 or count != 2 or offset < 304:
                continue
            materials = array(model, offset, count, '<HH')
            if set(materials) != {(0, 0), (17, 4)}:
                continue
            edits = {}
            for view in range(views):
                key = name[:-3] + f'{view:02}.skin'
                changed = paired_skin(model, assets.read(key), materials)
                if changed is not None:
                    edits[key] = changed
            overrides.update(edits)
        except (FileNotFoundError, ValueError, IndexError, struct.error):
            rejected += 1
    return overrides, {'step': 'ordered_doodads', 'profiles': sorted(overrides), 'rejected': rejected}
