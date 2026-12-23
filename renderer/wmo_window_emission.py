#!/usr/bin/env python3
"""Night lights for building windows, read from WMO materials that glow after dark."""
import math

CAST_SHADOW = 2
NIGHT_ONLY = 1024
SELF_LIT_AT_NIGHT = 0x10   # SMOMaterial::F_SIDN
EXTERIOR_LIT = 0x48        # SMOGroup::EXTERIOR | EXTERIOR_LIT
WINDOW_INTENSITY = 2.5
WINDOW_RANGE = 12.
# Far enough out to clear the sill, so the wall's own shadow falls inside the building.
STANDOFF = .6
# One light serves the panes of a facade that lie this close together.
MERGE_DISTANCE = 6.
MERGE_DEPTH = .75
MIN_AREA = 2.
FIRST_IDENTITY = 0xA0000000
MAX_GROUPS = 1024
MAX_GROUP_WINDOWS = 4096

def candidates(root):
    """Opaque window materials that the client lights up at night: {material index: texture}."""
    from world_scene_builder import array, chunks, string
    data = dict(chunks(root)); names = data.get('MOTX', b'')
    if len(data.get('MOMT', b'')) % 64:
        raise ValueError('Invalid WMO material records')
    materials = {i: (m[0], m[2], string(names, m[3])) for i, m in
                 enumerate(array(data['MOMT'], 0, len(data['MOMT']) // 64, '<16I'))}
    return {i: texture for i, (flags, blend, texture) in materials.items()
            if flags & SELF_LIT_AT_NIGHT and blend == 0 and 'window' in texture.lower()}

def glow_colour(read_texture, texture):
    """Colour of the bright panes, with peak 1. Weighted by brightness so the dark frame does not count."""
    from world_scene_builder import decode_blp, srgb_to_linear
    width, height, rgba = decode_blp(read_texture(texture), 64)
    total = [0., 0., 0.]
    for i in range(width*height):
        rgb = [srgb_to_linear(rgba[i*4+k]/255.) for k in range(3)]
        weight = sum(rgb)**2
        for k in range(3):total[k] += rgb[k]*weight
    peak = max(total)
    return tuple(c/peak for c in total) if peak > 0 else None

def panes(sub, material):
    """(centre, outward normal, area) of each triangle that uses the material."""
    from world_scene_builder import array
    vertices = array(sub['MOVT'], 0, len(sub['MOVT']) // 12, '<3f')
    normals = array(sub['MONR'], 0, len(sub['MONR']) // 12, '<3f')
    indices = [row[0] for row in array(sub['MOVI'], 0, len(sub['MOVI']) // 2, '<H')]
    if len(vertices) != len(normals):
        raise ValueError('Window vertex/normal mismatch')
    result = []
    for batch in array(sub.get('MOBA', b''), 0, len(sub.get('MOBA', b'')) // 24, '<6hI3H2B'):
        if batch[11] != material:
            continue
        first, count = batch[6:8]
        if first + count > len(indices) or count % 3:
            raise ValueError('Invalid window batch')
        for offset in range(first, first + count, 3):
            tri = indices[offset:offset+3]
            if max(tri) >= len(vertices) or not all(math.isfinite(x) for i in tri for x in (*vertices[i], *normals[i])):
                raise ValueError('Invalid window geometry')
            p, q, r = (vertices[i] for i in tri); u = [q[k]-p[k] for k in range(3)]; v = [r[k]-p[k] for k in range(3)]
            n = (u[1]*v[2]-u[2]*v[1], u[2]*v[0]-u[0]*v[2], u[0]*v[1]-u[1]*v[0]); length = math.sqrt(sum(x*x for x in n))
            if length <= 1e-6:
                continue
            side = -1. if sum(n[k]*normals[i][k] for i in tri for k in range(3)) < 0 else 1.
            result.append((tuple(sum(vertices[i][k] for i in tri)/3 for k in range(3)), tuple(side*x/length for x in n), length/2))
    return result

def analyze(root, group, read_texture, group_index=0, materials=None):
    """Return the window lights of one group: (position, colour, start, end, identity, kind, flags)."""
    from world_scene_builder import chunks, unpack, wmo_group
    materials = candidates(root) if materials is None else materials
    if not materials or not 0 <= group_index < MAX_GROUPS:
        return []
    header = wmo_group(group)[0]['MOGP']
    if not unpack('<I', header, 8)[0] & EXTERIOR_LIT:
        return []
    sub = {}
    for tag, payload in chunks(header, 68):sub.setdefault(tag, payload)
    lights = []
    for material, texture in sorted(materials.items()):
        facades = []
        for centre, normal, area in sorted(panes(sub, material), key=lambda pane: (-pane[2], pane)):
            for facade in facades:
                seed, facing, members = facade
                if (math.dist(seed, centre) < MERGE_DISTANCE and sum(facing[k]*normal[k] for k in range(3)) > .9 and
                        abs(sum((centre[k]-seed[k])*facing[k] for k in range(3))) < MERGE_DEPTH):
                    members.append((centre, normal, area)); break
            else:facades.append((centre, normal, [(centre, normal, area)]))
        facades = [members for _, _, members in facades if sum(m[2] for m in members) >= MIN_AREA]
        colour = glow_colour(read_texture, texture) if facades else None
        if colour is None:
            continue
        for members in facades:
            area = sum(m[2] for m in members)
            middle = tuple(sum(m[0][k]*m[2] for m in members)/area for k in range(3))
            # The middle can fall between two windows, behind a pillar. A real pane cannot.
            centre, normal, _ = min(members, key=lambda m: (math.dist(m[0], middle), m))
            if len(lights) >= MAX_GROUP_WINDOWS:
                raise ValueError('Window light limit')
            lights.append((tuple(centre[k]+STANDOFF*normal[k] for k in range(3)), tuple(c*WINDOW_INTENSITY for c in colour),
                           1., WINDOW_RANGE, FIRST_IDENTITY + group_index*MAX_GROUP_WINDOWS + len(lights), 3, CAST_SHADOW | NIGHT_ONLY))
    return lights
