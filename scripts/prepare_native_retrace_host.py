#!/usr/bin/env python3
"""Prepare a distinctly named private apitrace host; never build or run it.

The original vendor tree/binaries remain unchanged. Exact pinned source bytes
and the Northlight helper inputs are recorded before copying. The parser and
generated D3D9 handlers receive no replay-behavior patches.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil

ROOT = Path(__file__).resolve().parents[1]
UPSTREAM_TREE = '18cfd388ac47a9e00978b34d6c20341f3e2cdb56'
EXCEPTION_OPTIONS = ('    if(MSVC)\n'
                     '        set_source_files_properties(northlight/native_retrace_bridge.cpp PROPERTIES COMPILE_OPTIONS /EHsc)\n'
                     '    else()\n'
                     '        set_source_files_properties(northlight/native_retrace_bridge.cpp PROPERTIES COMPILE_OPTIONS -fexceptions)\n'
                     '    endif()\n')
PINS = {
    'retrace/d3dretrace_main.cpp': 'bdbbfd149815c686fb09fe1e465e6a2c834e39d5ce2a15fa9056b9789534acc0',
    'retrace/CMakeLists.txt': '2fb980ce34df926dfcaef5fb7c07246c118f17b5a9a1c9c4ebd71b6e408c5a93',
    'retrace/retrace_main.cpp': '1fa455124180f60655ac90b3651d66d9a2b7c08fb18c736f31fb36ba9d2531e2',
    'retrace/retrace.cpp': '86ca0213673b72b9327e8e11f66e0504cc645d44c69c617c741901f8ab82eb1a',
    'retrace/retrace_swizzle.cpp': '1d934eef634284e5699e2417e0a90a236e9214e86206bbdf0f8f3879eee7edd0',
    'retrace/retrace.hpp': 'dd61f54b18345397c041f1d0ae66339dc1aa252bd1314e642ee857b738b170d9',
    'lib/trace/trace_parser.cpp': '0464d9cb784e86aa0a7c46058950e58ab2eb9d9f9fe11c35e789d16f10e8d44d',
    'lib/trace/trace_model.hpp': '318de8a0afccbd4114427430680bf86fbd4fe3233616a7b1e300f14c9255cef7',
    'wrappers/trace.py': '5ba796b93c86a9ce35944e4a8fd27b85ff5b1ef1bb1512678687e70fba349a45',
    'specs/d3d9.py': '5377d7aa156b93fe1958bfdeb9e1bba0fda9c229a31187c20d0215b27c10afc6',
}
WRAPPER_LOADER = 'wrappers/dlltrace.hpp'
WRAPPER_LOADER_SHA256 = '6258d4ecfd2dcae93b1d777a921f91524b155f4bfee36871b3a354d7782eeb42'
WRAPPER_GENERATOR = 'wrappers/d3d9trace.py'
WRAPPER_GENERATOR_SHA256 = '3f7d5013e504d02642556b0b23fb40ace72e7f69c167abc7ef1002135783ac0b'
DRAW_PROBE = Path(__file__).with_name('native_draw_probe.h')
QA_HEADERS = [Path(__file__).with_name(name) for name in
              ('qa_d3d9_writer.h', 'qa_trace_storage.h', 'qa_trace_events.h', 'qa_d3d9_checkpoint.h')]
QA_HEADERS.append(Path(__file__).resolve().parents[1] / 'src/core/qa_scene_capture.h')
WRITER_HEADER = 'lib/trace/trace_writer_local.hpp'
WRITER_SOURCE = 'lib/trace/trace_writer_local.cpp'
WRAPPER_EXPORTS = 'wrappers/d3d9.def'

BEFORE_DRAW = '''        draw_probe = interface.name == 'IDirect3DDevice9' and method.name == 'DrawIndexedPrimitive'
        if draw_probe:
            print('    const NorthlightDrawProbe::Draw _probe(_this, PrimitiveType, BaseVertexIndex, MinVertexIndex, NumVertices, startIndex, primCount);')
'''
AFTER_DRAW = '''        if draw_probe:
            print('    _probe.finish(_this, _call, _result);')
        if interface.name in ('IDirect3DDevice9', 'IDirect3DSwapChain9') and method.name == 'Present':
            print('    northlightQaPresent();')
'''

TEXTURE_WITNESS = '''
        created_texture = {
            'CreateTexture': ('ppTexture', 'IDirect3DTexture9'),
            'CreateCubeTexture': ('ppCubeTexture', 'IDirect3DCubeTexture9'),
            'CreateVolumeTexture': ('ppVolumeTexture', 'IDirect3DVolumeTexture9'),
        }.get(method.name)
        if interface.name == 'IDirect3DDevice9' and created_texture:
            output, texture_type = created_texture
            print('    if (SUCCEEDED(_result) && %s && *%s && (NorthlightQaWriter::target || getenv("NORTHLIGHT_APITRACE_D3D9_TARGET"))) {' % (output, output))
            print('        const auto exposed = reinterpret_cast<uintptr_t>(*%s);' % output)
            print('        auto* inner = *%s;' % output)
            print('        Wrap%s::_unwrap(__FUNCTION__, &inner);' % texture_type)
            print('        wchar_t witness[40];')
            print('        if (std::swprintf(witness, 40, L"NLTEX1;%08lx;%08lx", static_cast<unsigned long>(exposed), static_cast<unsigned long>(reinterpret_cast<uintptr_t>(inner))) == 24)')
            print('            D3DPERF_SetMarker(0x4e4c0002u, witness);')
            print('    }')
'''
HELPERS = ('stream/native_retrace_bridge.h', 'stream/native_retrace_bridge.cpp',
           'stream/client_image.h', 'stream/snapshot_archive.h', 'stream/snapshot_store.h',
           'stream/client_code_observation.h', 'lights/native_light_snapshot.h', 'world/menu_scene.h')


def digest(path):
    result = hashlib.sha256()
    with path.open('rb') as source:
        for block in iter(lambda: source.read(1024 * 1024), b''):
            result.update(block)
    return result.hexdigest()


def replace_once(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f'Upstream hook no longer unique: {old!r}')
    return text.replace(old, new)


def identity_header(disc, glare):
    """Reuse runtime reader math; observe terminals and rejected pointer shapes."""
    start = disc.index('inline bool clientPointer(')
    end = disc.index('class IdentityFrame {', start)
    body = disc[start:end]
    body = replace_once(body, '    if(result&&!clientPointer(result,4))return false;',
                        '    read.nativeIdentity(result);\n    if(result&&!clientPointer(result,4))return false;')
    body = replace_once(body, '    if(!clientPointer(handle,0x60))return false;',
                        '    if(!clientPointer(handle,0x60)){read.invalidPointer();return false;}')
    body = replace_once(body, '        if(!clientPointer(variant,0x1c)||!read(std::uintptr_t(variant)+0x18,&gx,4))return false;',
                        '        if(!clientPointer(variant,0x1c)){read.invalidPointer();return false;}\n'
                        '        if(!read(std::uintptr_t(variant)+0x18,&gx,4))return false;')
    body = replace_once(body, '    if(!clientPointer(gx,0x3c)||!read(std::uintptr_t(gx)+0x38,&result,4))return false;',
                        '    if(!clientPointer(gx,0x3c)){read.invalidPointer();return false;}\n'
                        '    if(!read(std::uintptr_t(gx)+0x38,&result,4))return false;')
    start = glare.index('template<class Read>inline NorthlightCelestialDisc::Identities readIdentities(')
    end = glare.index('// Only own a native glare', start)
    return ('#pragma once\n#include <cstddef>\n#include <cstdint>\n#include <cstring>\n'
            '// Source-derived reader math; terminal and invalid-pointer observations only.\n'
            'namespace NorthlightCelestialDisc {\n' + body + '\n}\n'
            'namespace NorthlightCelestialGlare {\n' + glare[start:end] + '\n}\n')


def prepare(args):
    source = args.upstream.resolve()
    target = args.output_source.resolve()
    if target.exists() or target == source or target.is_relative_to(source) or source.is_relative_to(target):
        raise ValueError('Private output must be new and outside the unchanged vendor tree')
    inputs = {source / name: expected for name, expected in PINS.items()}
    private_wrapper = getattr(args, 'private_wrapper', False)
    if private_wrapper:
        inputs[source / WRAPPER_LOADER] = WRAPPER_LOADER_SHA256
        inputs[source / WRAPPER_GENERATOR] = WRAPPER_GENERATOR_SHA256
        inputs[DRAW_PROBE] = digest(DRAW_PROBE)
        inputs.update({path: digest(path) for path in QA_HEADERS})
        inputs[source / WRITER_SOURCE] = 'c813fa9d483a75bb2def6bb9f03cc863ea4730855236fe560b05be4af3d85b3d'
        inputs[source / WRITER_HEADER] = '1ae838af4ccaad5d3f8f12df754c5e6dc4f33d6df6f27612fba8d6330b0e1ae5'
        inputs[source / WRAPPER_EXPORTS] = 'a6f5e6d1c71ab8e7337c2ec4da62dce9709be3ba5a8435e8d2ead56c2a0aa0dc'
    for path, expected in inputs.items():
        if digest(path) != expected:
            raise ValueError(f'Pinned upstream source differs: {path}')
    helpers = {ROOT / 'src' / name: digest(ROOT / 'src' / name) for name in HELPERS}
    inputs.update(helpers)
    fixture = ROOT / 'tests/test_native_retrace_aliases.cpp'
    inputs[fixture] = digest(fixture)
    sky = [ROOT / 'src/sky' / name for name in ('celestial_disc_native.h', 'celestial_glare_native.h')]
    inputs.update({p: digest(p) for p in sky})
    identities = identity_header(*(p.read_text(encoding='utf-8') for p in sky))
    inputs[Path(__file__).resolve()] = digest(Path(__file__).resolve())
    host = (source / 'retrace/d3dretrace_main.cpp').read_text(encoding='utf-8')
    common = (source / 'retrace/retrace_main.cpp').read_text(encoding='utf-8')
    cmake = (source / 'retrace/CMakeLists.txt').read_text(encoding='utf-8')
    host = replace_once(host, '#include "d3dretrace.hpp"',
                        '#include "d3dretrace.hpp"\n#include "northlight/native_retrace_bridge.h"')
    host = replace_once(host, '    retracer.addCallbacks(d3dretrace::dxgi_callbacks);\n#endif\n}',
                        '    retracer.addCallbacks(d3dretrace::dxgi_callbacks);\n#endif\n'
                        '    NorthlightNativeRetraceBridge::install(retracer);\n}')
    host = replace_once(host, 'retrace::cleanUp(void) {\n}',
                        'retrace::cleanUp(void) {\n    NorthlightNativeRetraceBridge::finish();\n}')
    common = replace_once(common, '#include "retrace.hpp"',
                          '#include "retrace.hpp"\n#ifdef NORTHLIGHT_NATIVE_RETRACE_BRIDGE\n'
                          '#include "northlight/native_retrace_bridge.h"\n#endif')
    common = replace_once(common, '            if (!parser->open(argv[i])) {',
                          '#ifdef NORTHLIGHT_NATIVE_RETRACE_BRIDGE\n'
                          '            if (!NorthlightNativeRetraceBridge::sourceTrace(argv[i],\n'
                          '                    loopCount != 0 || retrace::ignoreCalls || retrace::numPasses != 1)) return 1;\n'
                          '#endif\n            if (!parser->open(argv[i])) {')
    cmake = replace_once(cmake, '    install (TARGETS d3dretrace RUNTIME DESTINATION bin)',
                         '    target_sources(d3dretrace PRIVATE northlight/native_retrace_bridge.cpp)\n'
                         '    target_include_directories(d3dretrace PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/northlight")\n'
                         '    target_compile_features(d3dretrace PRIVATE cxx_std_17)\n'
                         + EXCEPTION_OPTIONS +
                         '    target_compile_definitions(retrace_common PRIVATE NORTHLIGHT_NATIVE_RETRACE_BRIDGE=1)\n'
                         '    set_target_properties(d3dretrace PROPERTIES OUTPUT_NAME northlight-native-retrace)\n'
                         '    add_executable(northlight-native-alias-fixture northlight/test_native_retrace_aliases.cpp retrace.cpp retrace_swizzle.cpp)\n'
                         '    target_include_directories(northlight-native-alias-fixture PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/northlight")\n'
                         '    target_compile_features(northlight-native-alias-fixture PRIVATE cxx_std_17)\n'
                         '    target_link_libraries(northlight-native-alias-fixture common image getopt dxerr winmm psapi advapi32)\n'
                         '    add_dependencies(northlight-native-alias-fixture version)\n'
                         + EXCEPTION_OPTIONS.replace('northlight/native_retrace_bridge.cpp', 'northlight/test_native_retrace_aliases.cpp') +
                         '    install (TARGETS d3dretrace RUNTIME DESTINATION bin)')
    shutil.copytree(source, target, ignore=shutil.ignore_patterns('.git', '__pycache__'))
    if private_wrapper:
        header = (source / WRITER_HEADER).read_text(encoding='utf-8')
        header = replace_once(header, '        LocalWriter();', '        LocalWriter();\n'
                              '        bool northlightOpen(const char* path);\n        void northlightPresent();')
        header = replace_once(header, '        int acquired;', '        int acquired;\n'
                              '        unsigned northlightDepth = 0;\n        void (*northlightChunk)() = nullptr;')
        (target / WRITER_HEADER).write_text(header, encoding='utf-8', newline='\n')
        impl = (source / WRITER_SOURCE).read_text(encoding='utf-8')
        impl = replace_once(impl, '    unsigned call_no = Writer::beginEnter(sig, thread_id);',
                            '    if (northlightChunk) ++northlightDepth;\n'
                            '    unsigned call_no = Writer::beginEnter(sig, thread_id);')
        impl = replace_once(impl, '    Writer::endLeave();',
                            '    Writer::endLeave();\n    if (northlightChunk && !--northlightDepth) northlightChunk();')
        (target / WRITER_SOURCE).write_text(impl, encoding='utf-8', newline='\n')
        exports = (source / WRAPPER_EXPORTS).read_text(encoding='utf-8')
        (target / WRAPPER_EXPORTS).write_text(exports + '\n        NorthlightQaStart2\n', encoding='utf-8', newline='\n')
        for path in QA_HEADERS:
            shutil.copyfile(path, target / 'wrappers' / path.name)
        with (target / 'wrappers/CMakeLists.txt').open('a', encoding='utf-8', newline='\n') as project:
            project.write("""
if (TARGET d3d9trace)
    target_link_libraries(d3d9trace Snappy::snappy)
    if (MSVC)
        target_compile_options(d3d9trace PRIVATE /EHsc)
    else()
        target_compile_options(d3d9trace PRIVATE -fexceptions)
    endif()
endif()
""")
        loader = (source / WRAPPER_LOADER).read_text(encoding='utf-8')
        loader = replace_once(loader, '    getProcAddress(LPCSTR lpProcName)\n    {\n        if (!m_hModule) {\n',
            '    getProcAddress(LPCSTR lpProcName)\n    {\n'
            '        if (!m_hModule && !strcmp(m_szName, "d3d9")) {\n'
            '            if (NorthlightQaWriter::target) return GetProcAddress(NorthlightQaWriter::target, lpProcName);\n'
            '            const char* target = getenv("NORTHLIGHT_APITRACE_D3D9_TARGET");\n'
            '            if (target && *target) {\n'
            '                m_hModule = LoadLibraryA(target);\n'
            '                return m_hModule ? GetProcAddress(m_hModule, lpProcName) : nullptr;\n'
            '            }\n'
            '        }\n'
            '        if (!m_hModule) {\n')
        (target / WRAPPER_LOADER).write_text(loader, encoding='utf-8', newline='\n')
        generator = (source / WRAPPER_GENERATOR).read_text(encoding='utf-8')
        generator = replace_once(generator, '        DllTracer.implementWrapperInterfaceMethodBody(self, interface, base, method)\n',
                                 BEFORE_DRAW + '        DllTracer.implementWrapperInterfaceMethodBody(self, interface, base, method)\n'
                                 + AFTER_DRAW + TEXTURE_WITNESS)
        generator = replace_once(generator, '    print(\'#include "d3d9imports.hpp"\')\n',
                                 '    print(\'#include "d3d9imports.hpp"\')\n    print(\'#include "native_draw_probe.h"\')\n    print(\'#include "qa_d3d9_writer.h"\')\n')
        (target / WRAPPER_GENERATOR).write_text(generator, encoding='utf-8', newline='\n')
        wrapper_probe = target / 'wrappers' / DRAW_PROBE.name
        shutil.copyfile(DRAW_PROBE, wrapper_probe)
        if digest(wrapper_probe) != inputs[DRAW_PROBE]:
            raise ValueError('Copied draw probe differs from its frozen source')
    for name, value in (('retrace/d3dretrace_main.cpp', host), ('retrace/retrace_main.cpp', common),
                        ('retrace/CMakeLists.txt', cmake)):
        (target / name).write_text(value, encoding='utf-8', newline='\n')
    helper_target = target / 'retrace/northlight'
    helper_target.mkdir()
    for path in helpers:
        shutil.copyfile(path, helper_target / path.name)
        if digest(helper_target / path.name) != helpers[path]:
            raise ValueError('Copied helper differs from its frozen source')
    shutil.copyfile(fixture, helper_target / fixture.name)
    if digest(helper_target / fixture.name) != inputs[fixture]:
        raise ValueError('Copied alias fixture differs from its frozen source')
    (helper_target / 'native_retrace_identity.h').write_text(identities, encoding='utf-8', newline='\n')
    for path, expected in inputs.items():
        if digest(path) != expected:
            raise ValueError(f'Input changed during preparation: {path}')
    for name, expected in PINS.items():
        if name not in ('retrace/d3dretrace_main.cpp', 'retrace/retrace_main.cpp', 'retrace/CMakeLists.txt'):
            if digest(target / name) != expected:
                raise ValueError(f'Unchanged official parser/handler input differs: {name}')
    manifest = {
        'format': 1, 'upstream_ref': '14.0', 'expected_upstream_tree': UPSTREAM_TREE,
        'upstream_identity_scope': 'Pinned hook/parser/generator input blobs; not a whole-tree assertion',
        'vendor_source': str(source), 'private_source': str(target),
        'inputs': {str(path): sha for path, sha in inputs.items()}, 'inputs_unchanged': True,
        'patched_files': {name: digest(target / name) for name in
                          ('retrace/d3dretrace_main.cpp', 'retrace/retrace_main.cpp', 'retrace/CMakeLists.txt')},
        'output_name': 'northlight-native-retrace.exe', 'plan_environment': 'NORTHLIGHT_RETRACE_PLAN',
        'generated_identity_header_sha256': digest(helper_target / 'native_retrace_identity.h'),
        'alias_fixture_sha256': digest(helper_target / fixture.name),
        'alias_fixture_target': 'northlight-native-alias-fixture',
        'built': False, 'executed': False, 'game_launched': False, 'vendor_modified': False,
        'aliases_complete': False, 'full_scene_replay_ready': False, 'fps_claimed': False,
        'planned_build': ['cmake', '--build', '<new-private-x86-build>', '--target', 'd3dretrace'],
    }
    if private_wrapper:
        manifest['private_wrapper_loader_sha256'] = digest(target / WRAPPER_LOADER)
        manifest['private_wrapper_generator_sha256'] = digest(target / WRAPPER_GENERATOR)
        manifest['private_wrapper_draw_probe_sha256'] = inputs[DRAW_PROBE]
        manifest['private_wrapper_qa_writer_sha256'] = {p.name: inputs[p] for p in QA_HEADERS}
        manifest['planned_build'].append('d3d9trace')
    (target / 'northlight-host-preparation.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    return manifest


def main():
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument('--upstream', required=True, type=Path)
    parser.add_argument('--output-source', required=True, type=Path)
    parser.add_argument('--private-wrapper', action='store_true', help='Add an explicit, distinct downstream D3D9 module path for game capture')
    args = parser.parse_args()
    print(json.dumps(prepare(args), indent=2))


if __name__ == '__main__':
    main()
