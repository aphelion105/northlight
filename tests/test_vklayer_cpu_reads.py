#!/usr/bin/env python3
"""The Vulkan layer keeps per-draw reads of the client's video memory grouped.

A single CPU read there takes about a microsecond, so a read per draw or per instance costs milliseconds a frame."""
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REF = sys.argv[1] if len(sys.argv) > 1 else None   # a git revision to read the sources from


def read(path):
    if REF:
        return subprocess.run(['git', 'cat-file', 'blob', f'{REF}:{path}'], cwd=ROOT, capture_output=True, text=True,
                              check=True).stdout.replace('\r\n', '\n')
    return (ROOT / path).read_text(encoding='utf-8').replace('\r\n', '\n')


def body(source, signature):
    """The function that starts with `signature`, up to the closing brace in column 0."""
    start = source.index(signature)
    return source[start:source.index('\n}\n', start)]


failures = []


def check(ok, message):
    if not ok:
        failures.append(message)


indirect = body(read('src/vklayer/blob_shadow.inl'), 'BlobDraw blobIndirect(')
check(not re.search(r'bufferBytes|blobRecordDecal', indirect), 'blobIndirect reads mapped memory for an indirect call')

fog = read('src/vklayer/equipment_fog.inl')
check('readMappedBlocks<' in body(fog, 'template<class F> const char* readEquipmentBanks('), 'readEquipmentBanks reads each bank on its own')
append = body(fog, 'bool appendEquipmentFog(')
check('read&&read->complete' in append, "appendEquipmentFog does not reuse the frame's equipment light read")
layer = read('src/vklayer/vk_layer_northlight.cpp')
check('appendEquipmentFog(dev,pass,state,fogLights,s.lights.limit,equipmentLights?&equipmentRead:nullptr)' in layer,
      'the lamp fog does not get the equipment light read')

roots = body(read('src/vklayer/tideglass_ripples.inl'), 'std::vector<float> tideglassActorRoots(')
check('readPalettes(' in roots and 'readIndirect(' not in roots, 'tideglassActorRoots reads each palette on its own')
commands = body(read('src/vklayer/actor_shadow_selection.inl'), 'bool indirectCommands(')
check('NorthlightMappedRead::copy(' in commands, 'indirectCommands reads each command on its own')

for failure in failures:
    print('FAIL', failure)
if failures:
    sys.exit(1)
print('grouped mapped reads: ok')
