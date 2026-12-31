#!/usr/bin/env python3
# northlight-test: requires=zig
"""Exercise the stock Vulkan caster selection and its per-source call site without a GPU."""
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root))
import northlight_paths as fp


def section(source, first, after):
    start = source.index(first)
    return source[start:source.index(after, start)]


vk = root / 'src' / 'vklayer'
selection = (vk / 'actor_shadow_selection.inl').read_text(encoding='utf-8')
state = (vk / 'actor_shadow_state.h').read_text(encoding='utf-8')
draw = (vk / 'actor_shadow_draw.inl').read_text(encoding='utf-8')
lamp = (vk / 'lamp_actor_shadow.inl').read_text(encoding='utf-8')
host = (vk / 'effect_host.inl').read_text(encoding='utf-8')
out = fp.output_dir()
(out / 'actor_detail_state.inc').write_text(
    section(state, 'struct ActorSelectionDevice {', 'struct State {'), encoding='utf-8')
(out / 'actor_detail_types.inc').write_text('\n'.join([
    section(draw, 'enum class ActorRegion', 'template<class Emit> void visitActorCommands('),
    section(selection, 'struct ActorSelection {', 'bool indirectCommands('),
    section(selection, 'struct ActorRecord {', 'ActorRecord readActorRecord('),
    section(draw, 'struct ActorProjectionDraws {', 'ActorProjectionDraws replayActorProjection('),
]), encoding='utf-8')
(out / 'actor_detail_targets.inc').write_text('\n'.join([
    section(host, 'VkFramebuffer hostFramebuffer(', '// A descriptor set of the frame'),
    section(draw, 'const HostTarget* drawActorMap(', 'void drawSunActors('),
]), encoding='utf-8')
(out / 'actor_detail_select.inc').write_text(selection[selection.index('ActorSelection selectActorCasters('):], encoding='utf-8')
(out / 'actor_detail_indirect.inc').write_text(
    section(draw, '        // Preserve the original offsets', '\n    };'), encoding='utf-8')
(out / 'actor_detail_faces.inc').write_text(
    section(lamp, '// The commands one face replays', 'HostPass lampMergePass('), encoding='utf-8')
(out / 'actor_detail_call.inc').write_text(
    section(draw, '    const auto selection=selectActorCasters(', '    float matrix[4][4];'), encoding='utf-8')
(out / 'actor_detail_coverage.inc').write_text(
    section(draw, '    // An empty near pass', '    if(output.nearActors)record('), encoding='utf-8')
(out / 'actor_cpu_timer.inc').write_text(
    section(selection, 'struct ActorCpuTimer {', '// The draws the selection leaves out'), encoding='utf-8')
# Leave the actual timer scopes around simulated work. Neither fixture pays for a GPU or a busy wait.
(out / 'actor_cpu_sun.inc').write_text(
    section(draw, 'void drawSunActors(', '    const auto firstRows=').split('{', 1)[1], encoding='utf-8')
(out / 'actor_cpu_lamp.inc').write_text(
    section(lamp, '!state.hazeInputs)return 0;', '    std::vector<ActorCommand> commands;').split(';', 1)[1], encoding='utf-8')
exe = out / ('actor-detail' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-Wall', '-Werror', '-UNDEBUG',
                  '-I', out, '-I', vk, *fp.test_include_flags(),
                  root / 'tests' / 'vklayer_actor_detail.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=15)
