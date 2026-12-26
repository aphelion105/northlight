#!/usr/bin/env python3
"""Stage equal water settings for the benchmark, build run receipts and check that two receipts match."""

import argparse
from datetime import datetime, timezone
import json
from pathlib import Path
import re
import sys

import run_northrend_baseline as live

RENDERERS = {'x64-dxvk': 'd3d9.dll', 'x64-vklayer': 'northlight/northlight.vulkan.dll',
             'native-vulkan': 'WowClientNorthlight64.exe'}
CASES = tuple(RENDERERS)
SHARED_FILES = ('northlight-quality.ini', 'water.ini', 'water-host.ini', 'celestial-profiles.ini', 'shadow-range-profiles.ini')
REQUIRED_FILES = SHARED_FILES[:2]
# The benchmark sets these itself, and the value depends on the backend.
BACKEND_KEYS = {'commandstream', 'streamframeskip', 'diagreplayprobe'}
MATCHED_KEYS = ('scene', 'world_minute', 'weather', 'camera_route', 'resolution', 'msaa', 'locale', 'desktop',
                'focus_mode', 'render_profile', 'graphics_preset_sha256', 'preset')

# Values of ReflectionDistance, and the yards that OwnedWorldRegion gives them.
DISTANCE_VALUES = {'0': 'standard', '1': 'short', '2': 'far'}
DISTANCE_YARDS = {528: 'standard', 480: 'short', 816: 'far'}
DISTANCE_CHOICES = {'short': ('ReflectionDistance', '1'), 'standard': ('ReflectionDistance', '0'),
                    'far': ('ReflectionDistance', '2'), 'legacy-short': ('ShortReflectionDistance', '1'),
                    'legacy-standard': ('ShortReflectionDistance', '0')}

DRAW = re.compile(r'TIDEGLASS (?:(?!settings:).*\bactive\b|actor reflection submitted\b|magma halo prepared\b|native rain impacts drawn\b).*')
# The passes of a view with lava and no water or slime. Lava reflects no scenery.
LAVA_ONLY = re.compile(r'TIDEGLASS (?:magma |ground heights active\b|liquid medium active .*\bslime=0 magma=1\b)')


def read_text(path):
    return path.read_text(encoding='utf-8-sig')


def ini_section(text, section):
    """The keys of one section, read as GetPrivateProfileString does: any case, and the first entry of a key wins."""
    values, seen, inside = {}, set(), False
    for line in map(str.strip, text.splitlines()):
        if line.startswith('['):
            inside = line[1:].partition(']')[0].strip().lower() == section.lower()
        elif inside and '=' in line and not line.startswith((';', '#')):
            key, _, value = line.partition('=')
            if key.strip().lower() not in seen:
                seen.add(key.strip().lower())
                values[key.strip()] = value.strip()
    return values


def lookup(values, key):
    return next((value for name, value in values.items() if name.lower() == key.lower()), None)


def shared_files(directory):
    """The shared settings files of a directory, by their place in the client."""
    missing = [name for name in REQUIRED_FILES if not (directory / name).is_file()]
    if missing:
        raise ValueError(f'The shared settings directory needs {" and ".join(missing)}')
    files = {Path(name): directory / name for name in SHARED_FILES if (directory / name).is_file()}
    for preset in sorted((directory / 'appearance-presets').glob('*.ini')):
        files[preset.relative_to(directory)] = preset
    return files


def use_shared_files(files, directory):
    """Replace every shared settings file that the run would take from its own client or runtime."""
    shared = shared_files(directory)
    for relative in [path for path in files if path.as_posix() in SHARED_FILES or path.parts[0] == 'appearance-presets']:
        del files[relative]
    files.update(shared)
    return {relative.as_posix(): live.digest(source) for relative, source in shared.items()}


def reflection_reader(case, executable):
    """Which distance key the renderer reads. Builds before Tideglass 0.2.0 only know ShortReflectionDistance."""
    if case != 'native-vulkan':
        return 'canonical'
    data = executable.read_bytes()
    # Both kinds of build hold the two distance names for the settings panel. Only the new settings reader holds this one.
    if b'ReflectionOwnedTextureCacheMiB' in data:
        return 'canonical'
    return 'legacy' if b'ShortReflectionDistance' in data else 'unknown'


def set_reflection_distance(path, choice, reader):
    key, value = DISTANCE_CHOICES[choice]
    if reader == 'unknown' or (reader == 'legacy' and key == 'ReflectionDistance'):
        raise ValueError(f'This Native client cannot read {key} ({reader} settings reader)')
    text = re.sub(r'(?im)^[ \t]*(?:Short)?ReflectionDistance[ \t]*=[^\r\n]*(?:\r?\n|$)', '', read_text(path))
    text, count = re.subn(r'(?im)^([ \t]*\[Water\][^\r\n]*)$', rf'\1\n{key}={value}', text, count=1)
    if not count:
        raise ValueError('water.ini needs a [Water] section')
    path.write_bytes(text.encode('utf-8'))
    return {key: value}


def resolve_reflection_distance(water, reader):
    """The key that decides the distance and the distance it gives. None when the value or the reader is unknown."""
    canonical, legacy = lookup(water, 'ReflectionDistance'), lookup(water, 'ShortReflectionDistance')
    if reader == 'unknown':
        return None, None
    if reader == 'canonical' and canonical is not None:
        return 'ReflectionDistance', DISTANCE_VALUES.get(canonical)
    if legacy is None:
        return 'default', 'standard'
    return 'ShortReflectionDistance', ('short' if int(legacy) else 'standard') if re.fullmatch(r'[+-]?\d+', legacy) else None


def staged_settings(client, case, reader, *, shared=None, quality=None, water=None, reflection_distance=None):
    """What the private client is about to read. `quality` and `water` are the keys that the benchmark changed."""
    sections = {}
    for name, path, section in (('quality', 'northlight-quality.ini', 'Quality'), ('water', 'water.ini', 'Water'),
                                ('regional_slime', 'water.ini', 'RegionalSlime')):
        sections[name] = ini_section(read_text(client / path), section) if (client / path).is_file() else {}
    names = [*SHARED_FILES, 'northlight-renderer.ini', 'northlight/northlight.debug.ini',
             *(path.relative_to(client).as_posix() for path in sorted((client / 'appearance-presets').glob('*.ini')))]
    key, resolved = resolve_reflection_distance(sections['water'], reader)
    return {'files': {name: live.digest(client / name) for name in names if (client / name).is_file()},
            'shared_files': shared, **sections,
            'overrides': {'quality': {name: str(value) for name, value in (quality or {}).items()}, 'water': water or {}},
            'reflection_distance': {'requested': reflection_distance, 'reader': reader, 'key': key, 'resolved': resolved}}


def layer_draws(lines):
    """The different Tideglass passes in a layer log, one line each."""
    return list(dict.fromkeys(match[0] for line in lines if (match := DRAW.search(line))))


def layer_switches_on(lines):
    return sorted({name for line in lines if 'TIDEGLASS settings:' in line
                   for name, value in re.findall(r'(\w+)=(\d+)', line.partition('TIDEGLASS settings:')[2]) if value != '0'})


def logged_distance(case, output):
    """The distances in yards that the renderer logged. Native Vulkan logs none."""
    if case == 'x64-vklayer':
        lines, pattern = live.log_lines(output / 'northlight.vulkan.log'), r'TIDEGLASS static mirror ready .* reach=\d+ of (\d+) '
    elif case == 'x64-dxvk':
        lines, pattern = live.log_lines(output / 'water-core.log'), r'owned receiving body=.* complete_reach=(\d+)'
    else:
        return None
    return sorted({int(match[1]) for line in lines if (match := re.search(pattern, line))})


def hardware(case, output, report):
    adapter = (report.get('backend') or {}).get('adapter')
    if case == 'x64-dxvk':
        device = adapter.get('device') if isinstance(adapter, dict) else None
        lines = [line for name in ('Wow_d3d9.log', 'WowClient64_d3d9.log') for line in live.log_lines(output / name)]
        driver = next((match[1] for line in lines if device and (match := re.search(
            rf'Found device: {re.escape(device)} \(.*?([\d.]+)\)$', line))), None)
        return {'gpu': device, 'driver': driver}
    match = re.search(r"chose adapter \d+ '([^']+)'.*?\bdriver ([\d.]+\d)", adapter or '')
    return {'gpu': match[1] if match else None, 'driver': match[2] if match else None}


def weather(args):
    return getattr(args, 'weather', None) or next(
        (name for name in ('rain', 'snow', 'sand') if getattr(args, name, False)), 'clear')


def build(args, output, report):
    """The receipt of one attempt. A failed attempt gets one too, with its gaps listed in `missing`."""
    case, settings = report['case'], report.get('settings') or {}
    inputs, backend = report.get('runtime_sha256') or {}, report.get('backend') or {}
    distance = dict(settings.get('reflection_distance') or {})
    distance['logged_yards'] = logged_distance(case, output)
    receipt = {
        'run': {'id': report.get('run_id'), 'started': report.get('started'),
                'finished': datetime.now(timezone.utc).isoformat(timespec='seconds'), 'output': str(output)},
        'status': report['status'], 'case': case, 'scene': report.get('scene'), 'weather': weather(args),
        **{key: report.get(key) for key in ('world_minute', 'camera_route', 'resolution', 'msaa', 'locale', 'desktop', 'focus_mode')},
        'render_profile': bool(report.get('render_profile_requested')),
        'client_sha256': (report.get('client_sha256') or {}).get('launched'),
        'renderer_sha256': inputs.get(RENDERERS[case]),
        'shader_manifest_sha256': inputs.get('Vulkan manifest.txt'),
        'graphics_preset_sha256': report.get('graphics_preset_sha256'),
        **hardware(case, output, report),
        'preset': (report.get('runtime') or {}).get('quality_preset') or lookup(settings.get('quality') or {}, 'Preset') or 'Quality',
        'effects': report.get('effects_requested'), 'evidence_family': report.get('evidence_family'),
        'settings': {**settings, 'reflection_distance': distance},
        'tideglass_draws': backend.get('tideglass_draws'),
        'timings': {key: report[key] for key in ('timing', 'present_timing') if report.get(key)},
        'images': {name: {key: image[key] for key in ('file', 'stage', 'width', 'height', 'sha256')}
                   for name, image in (report.get('frame_images') or {}).items() if isinstance(image, dict) and image.get('sha256')},
    }
    if case == 'x64-dxvk':
        receipt.update(water_core_sha256=inputs.get('water-core.dll'), dxvk_sha256=inputs.get('backend_d3d9.dll'),
                       tideglass_draws=[backend['tideglass_witness']] if backend.get('tideglass_witness') else None)
    receipt['missing'] = missing(receipt)
    return receipt


def missing(receipt):
    needed = ['client_sha256', 'renderer_sha256', 'graphics_preset_sha256', 'gpu', 'driver', 'scene', 'resolution', 'preset',
              'timings', 'images']
    if receipt['case'] != 'x64-dxvk':
        needed.append('shader_manifest_sha256')
    gaps = [key for key in needed if not receipt.get(key)]
    gaps += [f'run.{key}' for key in ('id', 'started') if not receipt['run'].get(key)]
    gaps += [f'settings.files.{name}' for name in REQUIRED_FILES if name not in (receipt['settings'].get('files') or {})]
    if receipt['timings'] and not receipt['timings'].get('timing'):
        gaps.append('timings.timing')
    return gaps


def control(receipt):
    """A run with Tideglass off. It draws no water, so its log cannot confirm a distance."""
    return receipt['effects'] == 0 or receipt['tideglass_draws'] == []


def only_lava(receipt):
    """A layer run that drew lava and nothing that uses the reflection distance, so its log has none."""
    draws = receipt['tideglass_draws'] or []
    return receipt['case'] == 'x64-vklayer' and any(draw.startswith('TIDEGLASS magma ') for draw in draws) and all(map(LAVA_ONLY.match, draws))


def distance_problem(receipt):
    """Why the reflection distance of a run is not proven, or None."""
    distance = receipt['settings']['reflection_distance']
    resolved, logged = distance.get('resolved'), distance.get('logged_yards')
    if not resolved:
        return f'unknown reflection distance (reader {distance.get("reader")}, key {distance.get("key")})'
    if distance.get('requested') and resolved != distance['requested'].removeprefix('legacy-'):
        return f'reflection distance resolved to {resolved}, requested {distance["requested"]}'
    if logged is None or control(receipt) or (not logged and only_lava(receipt)):
        return None
    # D3D9 also logs the smaller region that it uses while memory is short.
    if {DISTANCE_YARDS[yards] for yards in logged if yards in DISTANCE_YARDS} != {resolved}:
        return f'reflection distance {resolved} not confirmed by the renderer log ({logged or "no distance logged"})'


def validate(receipt):
    """Reject a passed run whose receipt cannot be used in a comparison."""
    if receipt['missing']:
        raise ValueError(f'The run receipt is incomplete ({", ".join(receipt["missing"])})')
    if receipt['settings']['reflection_distance'].get('requested') and (problem := distance_problem(receipt)):
        raise ValueError(problem[0].upper() + problem[1:])


def load(path):
    report = json.loads(path.read_text(encoding='utf-8'))
    receipt = report.get('receipt')
    if report.get('status') != 'PASS' or not receipt or receipt['status'] != 'PASS' or receipt['missing']:
        raise ValueError(f'{path} is not a passed run with a complete receipt')
    if not receipt['settings'].get('shared_files'):
        raise ValueError(f'{path} did not use --shared-settings')
    for image in receipt['images'].values():
        if live.digest(path.with_name(image['file'])) != image['sha256']:
            raise ValueError(f'{path}: {image["file"]} differs from its receipt')
    return receipt


def effective(receipt):
    settings = receipt['settings']
    quality = {key.lower(): value for key, value in settings['quality'].items() if key.lower() not in BACKEND_KEYS}
    quality.setdefault('effects', '1')
    return {'quality': quality, **{name: {key.lower(): value for key, value in settings[name].items()}
                                   for name in ('water', 'regional_slime')}}


def driver(receipt):
    # DXVK leaves out the last zero that the client logs.
    return re.sub(r'(?:\.0)+$', '', receipt['driver'])


def differences(first, second):
    found = [key for key in MATCHED_KEYS if first.get(key) != second.get(key)]
    found += [key for key, read in (('gpu', lambda item: item['gpu']), ('driver', driver)) if read(first) != read(second)]
    if first['settings']['shared_files'] != second['settings']['shared_files']:
        found.append('shared settings files')
    before, after = effective(first), effective(second)
    for name in before:
        found += [f'{name}.{key}' for key in sorted(before[name].keys() | after[name].keys())
                  if before[name].get(key) != after[name].get(key)]
    if first['case'] == second['case']:
        found += [key for key in ('client_sha256', 'renderer_sha256', 'shader_manifest_sha256') if first.get(key) != second.get(key)]
    return found


def verify_pair(first, second):
    """Check two receipts: two backends with equal settings, or a layer run and its Tideglass or Effects=0 control."""
    if first['run']['id'] == second['run']['id']:
        raise ValueError('Both receipts come from the same run')
    allowed = set()
    if first['case'] != second['case']:
        kind = 'backends'
        for receipt in (first, second):
            if control(receipt):
                raise ValueError(f'{receipt["case"]} ran with Tideglass off')
            if problem := distance_problem(receipt):
                raise ValueError(f'{receipt["case"]}: {problem}')
        distances = [receipt['settings']['reflection_distance']['resolved'] for receipt in (first, second)]
        if distances[0] != distances[1]:
            raise ValueError(f'The reflection distances differ ({distances[0]} and {distances[1]})')
    elif first['case'] == 'x64-vklayer' and first['effects'] == 1 and second['effects'] in (0, 1):
        kind = 'effects-off' if second['effects'] == 0 else 'family-control'
        if kind == 'effects-off':
            allowed = {'quality.effects'}
        elif first['evidence_family'] == second['evidence_family']:
            raise ValueError('The control needs another evidence family')
        if not first['tideglass_draws']:
            raise ValueError('The first run drew nothing with Tideglass')
        if second['tideglass_draws'] != []:
            raise ValueError(f'The control has no proof of zero Tideglass draws ({second["tideglass_draws"]})')
    else:
        raise ValueError('Compare two backends, or an x64-vklayer run with Effects=1 and its control')
    if found := [item for item in differences(first, second) if item not in allowed]:
        raise ValueError(f'The runs do not match ({", ".join(found)})')
    return {'status': 'PASS', 'comparison': kind, 'scene': first['scene'],
            'reflection_distance': first['settings']['reflection_distance']['resolved'],
            'runs': [{key: receipt[key] for key in ('run', 'case', 'effects', 'evidence_family')} for receipt in (first, second)]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('first', type=Path, help='result.json of one backend, or of the layer run with Tideglass on')
    parser.add_argument('second', type=Path, help='result.json of the other backend, or of the control run')
    args = parser.parse_args()
    try:
        result = verify_pair(load(args.first), load(args.second))
    except (KeyError, OSError, TypeError, ValueError) as error:
        print(f'The receipts do not match: {error}', file=sys.stderr)
        return 1
    print(json.dumps(result, indent=2))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
