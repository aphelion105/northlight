"""Resolve one complete 0.3.94 Duskwood capture without mixing sessions."""
import os
from pathlib import Path

import northlight_paths as fp


FILES = tuple(f'capture-{frame}-s0-c{cascade}-{kind}'
              for frame in (3, 4) for cascade in (0, 1)
              for kind in ('frame.json', 'static.fgr', 'live.fgr'))
OVERRIDE = 'NORTHLIGHT_DUSKWOOD_CAPTURE'
DIRECTORY = 'runtime-diagnostics-0.3.94'


def _missing(session):
    return [name for name in FILES
            if not (session / name).is_file() or not (session / name).stat().st_size]


def resolve():
    override = os.environ.get(OVERRIDE)
    if override:
        session = Path(override).expanduser().resolve()
        missing = _missing(session)
        if missing:
            raise fp.Missing(f'{OVERRIDE} needs a complete 0.3.94 session. '
                             f'{len(missing)} files missing or empty, including {missing[0]}')
        return session

    archive = fp.archive(required=False)
    root = archive / DIRECTORY if archive is not None else None
    if root is not None and root.is_dir():
        candidates = [root, *(p for p in root.iterdir() if p.is_dir())]
        complete = [p for p in candidates if not _missing(p)]
        if len(complete) == 1:
            return complete[0]
        if complete:
            raise fp.Missing(f'Multiple 0.3.94 sessions found. Set {OVERRIDE} to the Duskwood session')
    raise fp.Missing(f'Set {OVERRIDE} or supply NORTHLIGHT_ARCHIVE/renderer/{DIRECTORY} '
                     'with captures 3 and 4 from one Duskwood session '
                     '(s0-c0 and s0-c1, frame.json, static.fgr, live.fgr)')
