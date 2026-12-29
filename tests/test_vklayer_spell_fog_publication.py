#!/usr/bin/env python3
# northlight-test: requires=zig,vulkan-headers
"""Vulkan spell fog leases, publication failures and split resumption without a GPU."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer

out = fp.output_dir()
exe = out / ('spell-fog-publication' + ('.exe' if sys.platform == 'win32' else ''))
state = fp.src('vklayer_device_state.inl').read_text(encoding='utf-8')
consumer = fp.src('spell_fog_consumer.inl').read_text(encoding='utf-8')
early = fp.src('spell_fog_early.inl').read_text(encoding='utf-8')
(out / 'spell_open_pass.inc').write_text(state[state.index('struct OpenPass {'):state.index('struct LiveProjection {')],
                                        encoding='utf-8')
subject = consumer[consumer.index('bool spellConsumerLease('):consumer.index('void spellConsumerFree(')]
subject += early[early.index('bool rejectEarlySpellFog('):]
(out / 'spell_publication.inc').write_text(subject, encoding='utf-8')
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-UNDEBUG',
                  '-I', out, '-I', fp.SRC / 'vklayer', '-I', layer.headers(None),
                  fp.TESTS / 'vklayer_spell_fog_publication.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=15)
