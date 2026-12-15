"""Verify depth-only shader extraction keeps all stock discard paths."""
from pathlib import Path
import re
import struct
import sys

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'scripts' / 'shaders'))
from build_d3d11_materials import actor_coverage_sources
from d3d11_shader_catalog import instruction_hash, instructions


shader = '''cbuffer Extra : register(b1) { float4 gx_alpha; };
struct PSIn { float4 pos : SV_Position; float4 gx_i0 : COLOR0; };
struct PSOut { float4 color : SV_Target0; };
PSOut main(PSIn IN) {
  PSOut OUT;
  OUT.color = IN.gx_i0;
  clip(IN.pos.x - 3);
  [branch] if (gx_alpha.x > 0.5) clip(OUT.color.w - gx_alpha.y);
  return OUT;
}
'''
original, candidate = actor_coverage_sources(shader)
assert 'clip(IN.pos.x - 3)' in original and 'IN.pos.x' not in candidate
assert 'clip(IN.gx_i0.w - gx_alpha.y)' in candidate
assert 'void main(PSIn IN)' in original and 'return OUT' not in original
for rejected in (shader.replace('COLOR0', 'COLOR1'), shader + shader,
                 shader.replace('SV_Target0', 'SV_Depth'), shader.replace('SV_Target0', 'SV_Coverage')):
    assert actor_coverage_sources(rejected) is None

# The catalog looks up the unmodified shader's instruction stream, independent
# of optional debug chunks. The proof compares the complete reduced streams.
for tag in (b'SHEX', b'SHDR'):
    blob = bytes(28) + struct.pack('<II4sI', 1, 36, tag, 3) + b'abc' + b'padding'
    assert instructions(blob) == b'abc'
    assert instruction_hash(blob) == 0xe71fa2190541574b
    assert instructions(blob.replace(b'abc', b'abd')) != instructions(blob)

catalog = (root / 'src/d3d11/d3d11_actor_coverage.inl').read_text(encoding='ascii')
ids = re.findall(r'^case 0x([0-9a-f]{16})ull: return true;$', catalog, re.MULTILINE)
assert ids and ids == sorted(set(ids)) and len(ids) == len(catalog.splitlines()) - 1
print('D3D11 actor coverage extraction and shader IDs passed')
