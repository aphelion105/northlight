#!/usr/bin/env python3
"""Startup source identity follows build inputs, not private settings or line endings."""

from source_units import source_text
from pathlib import Path
import sys
import tempfile
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
fp.use_source_modules()
import build_renderer as build

with tempfile.TemporaryDirectory() as folder:
    root=Path(folder)
    for name in ('src/generated/example.h','shaders/example.hlsl','shaders/compiled/example.bin',
                 'scripts/build_renderer.py','northlight_paths.py'):
        path=root/name;path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(b'input\n')
    original=build.source_identity(root)
    assert len(original)==64 and original==build.source_identity(root)
    header=root/'src/generated/example.h';header.write_bytes(b'input\r\n')
    assert build.source_identity(root)==original
    (root/'northlight-quality.ini').write_text('Personal settings')
    assert build.source_identity(root)==original
    index=root/'src/.vs/src/FileContentIndex/example.vsidx';index.parent.mkdir(parents=True);index.write_bytes(b'IDE index')
    assert build.source_identity(root)==original,'an IDE folder under src/ changed the build identity'
    hidden=root/'src/generated/.build-input';hidden.write_bytes(b'Hidden build input')
    assert build.source_identity(root)!=original,'a non-IDE input under src/ must affect the build identity'
    hidden.unlink()
    for name in ('src/generated/example.h','shaders/example.hlsl','shaders/compiled/example.bin',
                 'scripts/build_renderer.py','northlight_paths.py'):
        path=root/name;before=path.read_bytes();path.write_bytes(before+b'changed')
        assert build.source_identity(root)!=original,name
        path.write_bytes(before)
    (root/'src/Z.h').write_bytes(b'upper\n')
    (root/'src/a.h').write_bytes(b'lower\n')
    ordered=build.source_identity(root)
    assert ordered=='2999f0c376f87e604ca537470577a54e8d79fc483fd09d0f4ae81428986a1742'
    (root/'src/new.cpp').write_text('Added input')
    assert build.source_identity(root)!=ordered
    before_assets=build.source_identity(root)
    (root/'scripts/build_renderer_assets.py').write_text('Resource pack generator')
    assert build.source_identity(root)!=before_assets
source=source_text(fp.src('renderer.cpp'))
assert 'BUILD identity source=%s' in source and 'NORTHLIGHT_SOURCE_ID' in source
assert '__DATE__' not in source and '__TIME__' not in source
panel=fp.src('settings_panel.cpp').read_text()
assert '#include "build_identity.h"' in panel and '#include "build_identity.h"' in source
assert 'build %.12s###NorthlightSettings"' in panel and 'st.graphicsApi.c_str(),NORTHLIGHT_SOURCE_ID' in panel
assert 'ImGui::Begin(title,&open,ImGuiWindowFlags_NoCollapse)' in panel
# Diagnostics shows the source ID and UTC build time together in one wrapping line.
assert 'ImGui::TextWrapped("Build %.12s  |  %s",NORTHLIGHT_SOURCE_ID,NORTHLIGHT_BUILD_UTC)' in panel
assert 'built=%s",NORTHLIGHT_SOURCE_ID,NORTHLIGHT_BUILD_UTC' in source
build_script=(fp.SCRIPTS/'build_renderer.py').read_text()
assert 'datetime.now(timezone.utc)' in build_script
assert 'str(build_info)' in build_script and '-DNORTHLIGHT_BUILD_INFO_EXTERN=1' in build_script
assert 'northlight_source_id[]="{identity}"' in build_script and 'northlight_build_utc[]="{built_utc}"' in build_script
assert '-DNORTHLIGHT_BUILD_UTC=' not in build_script and '-DNORTHLIGHT_SOURCE_ID=' not in build_script
assert source.count('logf("BUILD identity source=%s built=%s",NORTHLIGHT_SOURCE_ID,NORTHLIGHT_BUILD_UTC);') == 2
print('PASS source identity: source/shader/binary/tool changes, added file, CRLF equivalence, case-sensitive path order, private settings, startup wiring')
