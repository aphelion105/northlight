"""Compile the inputs of the spell-fog SPIR-V fold tests in vklayer_logic.cpp: the donor and a stock-shaped fixture."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer  # noqa: E402


def include_flags():
    """Return both Vulkan and generated shader include paths for vklayer_logic.cpp."""
    headers = layer.headers(None)
    generated = fp.output_dir() / 'vklayer-spell-fold'
    generated.mkdir(parents=True, exist_ok=True)
    tool = layer.glslang(None)
    layer.compile_spell_fog(tool, generated)
    layer.compile_material_donors(tool, generated)
    subprocess.run([str(tool), '-V', '--target-env', 'vulkan1.0', '--spirv-val', '-I' + str(fp.SHADERS),
                    '--vn', 'stock_quest_colour_frag_spv', '-o', str(generated / 'stock_quest_colour_frag.h'),
                    str(fp.SRC / 'vklayer' / 'stock_quest_colour.frag')], check=True)
    # SPIR-V 1.0, like the client's stock shaders (VulkanShaders/*.spv).
    subprocess.run([str(tool), '-V', '-S', 'frag', '--target-env', 'vulkan1.0', '--spirv-val', '--vn', 'SpellFoldFixture_frag_spv',
                    '-o', str(generated / 'SpellFoldFixture_frag.h'), str(fp.TESTS / 'vklayer_spell_fold_fixture.glsl')],
                   check=True)
    subprocess.run([str(tool), '-V', '-S', 'frag', '--target-env', 'vulkan1.0', '--spirv-val', '--vn', 'MaterialFixture_spv',
                    '-o', str(generated / 'MaterialFixture.h'), str(fp.TESTS / 'vklayer_material_sampling.glsl')], check=True)
    return ['-I', str(headers), '-I', str(generated)]
