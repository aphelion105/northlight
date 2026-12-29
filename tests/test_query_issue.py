#!/usr/bin/env python3
# northlight-test: requires=zig
"""Replay failed D3D9 query issues through the real command queue and SDK stub."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.TESTS))
import test_command_stream as stream

out = fp.output_dir()
# Use the linked-stream fixture's portable waits and SDK, without its scenarios.
preamble = (fp.TESTS / 'test_linked_stream.cpp').read_text(encoding='utf-8').split('#define main unused_stream_main')[0]
(out / 'query_issue_platform.inc').write_text(preamble, encoding='utf-8')
(out / 'd3d9_stub.h').write_text('#ifndef FALSE\n#define FALSE 0\n#endif\n' + stream.stub(), encoding='utf-8')
stream.write_native_shadow_stub(out)
exe = out / ('query-issue' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++17', '-O0', '-UNDEBUG', '-DNL_STUB', '-pthread',
                  '-I', out, *fp.test_include_flags(), fp.TESTS / 'query_issue.cpp', '-o', exe])
subprocess.run([str(exe)], check=True, timeout=30)
