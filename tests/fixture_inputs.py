"""Isolated runner defaults for the standalone D3D9 comparison fixtures."""
import hashlib
import json
import os
import struct
from pathlib import Path

import northlight_paths as fp


def default_d3d9():
    """Default device DLL for single-backend test fixtures with a CLI override."""
    override = os.environ.get('NORTHLIGHT_TEST_D3D9')
    if override:
        return Path(override).resolve()
    client = fp.client_root(required=False)
    if client:
        backend = client / 'renderer-backends/dxvk/dxvk_d3d9.dll'
        if fp.pe_arch(backend) == fp.test_arch():
            return backend
    return fp.system_d3d9()


def human_receiver(folder):
    """Rebuild section zero of the stock HumanFemale model in the GPU fixture format."""
    fp.use_source_modules()
    from world_scene_builder import Assets

    assets = Assets(archives='stock')
    try:
        model = assets.read(r'character\human\female\humanfemale.m2')
        skin = assets.read(r'character\human\female\humanfemale00.skin')
    finally:
        assets.close()
    assert model[:4] == b'MD20' and skin[:4] == b'SKIN'
    vertices, start = struct.unpack_from('<II', model, 60)
    lookups, lookup, indices, triangles, bones, palette, sections, table = struct.unpack_from('<8I', skin, 4)
    part, level, first, count, offset, size, joints = struct.unpack_from('<7H', skin, table)
    assert sections and part == level == 0 and 0 < joints <= 75
    assert first + count <= min(lookups, bones) and offset + size <= indices and size % 3 == 0
    mesh = bytearray(struct.pack('<III', 0x3148534d, count, size))
    for index in range(first, first + count):
        vertex, = struct.unpack_from('<H', skin, lookup + 2 * index)
        assert vertex < vertices
        pos = start + vertex * 48
        data = bytearray(model[pos:pos + 48])
        data[16:20] = skin[palette + 4 * index:palette + 4 * index + 4]
        assert len(data) == 48 and all(not weight or joint < joints for weight, joint in zip(data[12:16], data[16:20]))
        mesh.extend(data)
    sequence = struct.unpack_from(f'<{size}H', skin, triangles + 2 * offset)
    assert min(sequence) >= first and max(sequence) < first + count
    mesh.extend(struct.pack(f'<{size}I', *(index - first for index in sequence)))
    folder.mkdir(parents=True, exist_ok=True)
    (folder / 'human-0.mesh').write_bytes(mesh)
    inputs = {'mesh_sha256': hashlib.sha256(mesh).hexdigest(), 'model': hashlib.sha256(model).hexdigest(),
              'skin': hashlib.sha256(skin).hexdigest(), 'part': part, 'vertices': count, 'triangles': size // 3}
    (folder / 'provenance.json').write_text(json.dumps(inputs, indent=2) + '\n', encoding='utf-8')
    return folder


def model_programs(assets, folder):
    from extract_signatures import variants

    programs = {i: code for i, _, code in variants(assets.read(r'shaders\vertex\vs_3_0\diffuse_t1.bls'))}
    folder.mkdir(parents=True, exist_ok=True)
    for name, index in [('rigid', 1), ('skinned', 11), ('weighted', 21), ('weighted4', 51)]:
        (folder / f'model-vs3-{name}.bin').write_bytes(programs[index])


def native_programs(folder):
    """Prepare the real model and world-object programs used by the local light oracles."""
    fp.use_source_modules()
    import asset_hashes
    from extract_signatures import variants, fnv1a64
    from world_scene_builder import Assets

    assets = Assets(archives='stock')
    try:
        hashes = asset_hashes.resolve(fp.TESTS / 'test_native_local_light_gpu.py', assets)

        def shader(path, expected=None):
            return next(code for _, _, code in variants(assets.read(path))
                        if expected is None or fnv1a64(code) == expected)

        model = shader(r'shaders\vertex\vs_3_0\diffuse_t1.bls', hashes['m2_vertex'])
        world = shader(r'shaders\vertex\vs_3_0\mapobjdiffuse_t1.bls', hashes['wmo'])
        for name, vertex, pixel in [('m2', model, 'combiners_mod'), ('wmo', world, 'mapobjdiffuse'),
                                    ('opaque', model, 'combiners_opaque')]:
            target = folder / name
            target.mkdir(parents=True, exist_ok=True)
            (target / 'native-vs.bin').write_bytes(vertex)
            (target / 'native-ps.bin').write_bytes(shader(fr'shaders\pixel\ps_3_0\{pixel}.bls'))
    finally:
        assets.close()
    return folder


def terrain_material(folder):
    """Create the oblique Dalaran material and terrain programs from client archives."""
    fp.use_source_modules()
    from extract_signatures import variants
    from world_scene_builder import Assets, decode_blp
    from scripts.shaders.shader_compiler import Compiler
    from scripts.shaders.shader_sources import copy_sources

    folder.mkdir(parents=True, exist_ok=True)
    assets = Assets(archives='stock')
    try:
        tile = min(n for n in assets.providers if 'dalaran' in n and 'floor' in n
                   and n.endswith('.blp') and not n.endswith('_s.blp'))
        texture = assets.read(tile)
        for name, path in [('terrain-vs', r'shaders\vertex\vs_3_0\terrain.bls'),
                           ('terrain-ps', r'shaders\pixel\ps_3_0\terrain1.bls')]:
            (folder / (name + '.bin')).write_bytes(next(variants(assets.read(path)))[2])
    finally:
        assets.close()
    for level in range(10):
        w, h, rgba = decode_blp(texture, max(1, 256 >> level))
        bgra = bytearray(rgba)
        bgra[0::4], bgra[2::4] = rgba[2::4], rgba[0::4]
        payload = struct.pack('<5I', 0x31524746, w, h, 21, 4) + bgra
        (folder / f'source.fgr.{level}').write_bytes(payload)
        if level == 0:
            (folder / 'source.fgr').write_bytes(payload)
        if w == h == 1:
            break
    Compiler(allow_compatible_binary=True).compile(
        fp.SHADERS / 'auto_normal_preview.hlsl', 'PreviewBase', 'ps_3_0', folder / 'PreviewBase.bin')
    return folder


def receiver_camera(folder):
    """Provide an independent geometric normal and depth raster for the skinned mesh."""
    from historical_headers import git_bytes
    from scripts.shaders.shader_compiler import Compiler
    from scripts.shaders.shader_sources import copy_sources

    mesh = (folder / 'human-0.mesh').read_bytes()
    _, vertex_count, index_count = struct.unpack_from('<III', mesh)
    indices = struct.unpack_from(f'<{index_count}I', mesh, 12 + vertex_count * 48)
    # Omit the skin weights and joint indices. This control uses an ordinary
    # position/normal/UV stream and never runs the model-normal shader patch.
    vertices = [struct.unpack_from('<3f8x3f2f', mesh, 12 + i * 48) for i in range(vertex_count)]
    stream = bytearray()
    samples = []
    for first in range(0, index_count, 3):
        triangle = [vertices[i] for i in indices[first:first + 3]]
        for vertex in triangle:
            stream.extend(struct.pack('<8f', *vertex))
        # Track the frontal part of the head, where a receiver stays visible
        # through the orbit. Silhouette triangles can change visibility for
        # geometric reasons. Keep the complete mesh for all raster passes.
        facing = sum(v[3] for v in triangle) / 3  # Camera starts on the +X side.
        if max(v[2] for v in triangle) >= 1.65 and facing >= .5:
            # One centroid and three interior samples per triangle.
            center = tuple(sum(v[k] for v in triangle) / 3 for k in range(3))
            samples.append(center)
            for vertex in triangle:
                samples.append(tuple((a + b) * .5 for a, b in zip(center, vertex)))
    assert samples
    # A narrow beam outside the camera frustum casts a distinct shadow at
    # the middle sun elevation. Self-shadow alone is weak on a frontal face
    # and would let the disabled-lighting negative control pass as lit.
    corners = [(-.1, 2.), (.65, 2.), (.65, 2.25), (-.1, 2.25)]
    for i in (0, 1, 2, 0, 2, 3):
        x, z = corners[i]
        stream.extend(struct.pack('<8f', x, -.75, z, 0., 1., 0., 0., 0.))
    header = struct.pack('<II3f', index_count + 6, len(samples), 0., 0., 1.35)
    (folder / 'terrain.bin').write_bytes(header + stream + b''.join(struct.pack('<3f', *p) for p in samples))
    # Use the light and shadow consumers from the last pre-skinned revision.
    revision = '6329142d'
    for name in ('ShadowVS', 'ShadowPS', 'ActorShadow', 'ActorTiles'):
        path = f'shaders/compiled/{name}.bin'
        (folder / (name + '.bin')).write_bytes(git_bytes('cat-file', 'blob', revision + ':' + path))
    compiler = Compiler(allow_compatible_binary=True)
    # Since the original capture the half-resolution pass has moved to
    # explicit texel centers. Isolate only the native normal contribution.
    copy_sources(fp.SHADERS / 'world_normals.hlsl', folder)
    baseline = folder / 'world_normals.hlsl'
    normal = baseline.read_text(encoding='utf-8')
    marker = '[branch]if(ModelNormalInfo.x>.5){'
    assert normal.count(marker) == 1
    first = normal.index(marker)
    last = normal.index('float3 p=viewPositionDistance(c,z);', first)
    assert 'tex2Dlod(ModelNormals,' in normal[first:last]
    baseline.write_text(normal[:first] + normal[last:], encoding='utf-8')
    compiler.compile(baseline, 'WorldNormals', 'ps_3_0', folder / 'WorldNormals.bin')
    source = folder / 'receiver.hlsl'
    source.write_text("""
row_major float4x4 View : register(c100);
float4 Lens : register(c104);
struct Projected { float4 position:POSITION; float3 normal:TEXCOORD0; float depth:TEXCOORD1; };
Projected RasterVS(float3 p:POSITION,float3 n:NORMAL) {
    float3 v=mul(float4(p,1),View).xyz;
    Projected o;
    o.position=float4(v.xy*Lens.xy,v.z*Lens.z-Lens.w,v.z);
    o.normal=n;
    o.depth=v.z;
    return o;
}
struct Outputs { float4 depth:COLOR0; float4 geometric:COLOR1; };
Outputs RasterPS(float3 n:TEXCOORD0,float z:TEXCOORD1) {
    Outputs o;
    o.depth=Lens.z-Lens.w/z;
    o.geometric=float4(normalize(n),1);
    return o;
}
""", encoding='ascii')
    for entry, target in [('RasterVS', 'vs_3_0'), ('RasterPS', 'ps_3_0')]:
        compiler.compile(source, entry, target, folder / (entry + '.bin'))
    inputs = json.loads((folder / 'provenance.json').read_text())
    inputs.update(reference=revision, geometry_sha256=hashlib.sha256((folder / 'terrain.bin').read_bytes()).hexdigest(),
                  shaders={p.stem: hashlib.sha256(p.read_bytes()).hexdigest()
                           for p in sorted(folder.glob('*.bin')) if p.name != 'terrain.bin'})
    (folder / 'inputs.json').write_text(json.dumps(inputs, indent=2) + '\n', encoding='utf-8')
