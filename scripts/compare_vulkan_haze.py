#!/usr/bin/env python3
"""Compare matching Horizon Haze activation runs for both Vulkan backends."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import sys

from PIL import Image, ImageChops


BACKENDS = {
    'native-vulkan': ('WowClientNorthlight64.exe', 'game_screenshot', 'game-screenshot.png'),
    'x64-vklayer': ('WowClient64.exe', 'world', 'world.bmp'),
}
SCENE_KEYS = ('scene', 'world_minute', 'camera_route', 'resolution', 'msaa', 'locale', 'desktop', 'focus_mode')


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def valid_digest(value):
    return isinstance(value, str) and re.fullmatch(r'[a-f0-9]{64}', value) is not None


def read_run(path, case, enabled):
    report = json.loads(path.read_bytes())
    game, frame_key, frame_file = BACKENDS[case]
    runtime = report['runtime']
    if (report['status'] != 'PASS' or report['case'] != case or runtime['case'] != case or
            runtime['client_executable'] != game or runtime['renderer'] != 'Vulkan' or runtime['presentation'] != 'SDR' or
            (case == 'x64-vklayer' and report['backend']['layer_loaded'] is not True)):
        raise ValueError(f'{path} does not prove a successful {case} SDR run')
    strength = report['horizon_haze_requested']
    witness = runtime['effects']['HorizonHaze']
    expected = ('active' if enabled else 'disabled') if case == 'native-vulkan' else enabled
    if (type(strength) is not int or not 0 <= strength <= 100 or bool(strength) != enabled or
            report['effects_requested'] is not None or report['backend']['horizon_haze'] is not enabled or
            type(witness) is not type(expected) or witness != expected):
        raise ValueError(f'{path} does not prove isolated Horizon Haze {"on" if enabled else "off"}')
    inputs = report['runtime_sha256']
    required = {game, 'Vulkan manifest.txt'}
    if case == 'x64-vklayer':
        required.add('northlight/northlight.vulkan.dll')
    if (not required.issubset(inputs) or not valid_digest(report['graphics_sha256']) or
            not all(valid_digest(value) for value in inputs.values())):
        raise ValueError(f'{path} has incomplete runtime input hashes')
    image = report['frame_images'][frame_key]
    image_path = path.with_name(frame_file)
    if image['file'] != frame_file or image['sha256'] != digest(image_path):
        raise ValueError(f'{path} has a missing or mismatched {frame_file} hash')
    with Image.open(image_path) as frame:
        if frame.size != (image['width'], image['height']) or f'{frame.width}x{frame.height}' != report['resolution']:
            raise ValueError(f'{path} has unexpected frame dimensions')
        return report, frame.convert('RGB')


def verify(paths):
    comparisons = {}
    scene = None
    enabled_strength = None
    for (case, expected_files), (off_path, on_path) in zip(BACKENDS.items(), (paths[:2], paths[2:])):
        off, off_image = read_run(off_path, case, False)
        on, on_image = read_run(on_path, case, True)
        settings = {key: on[key] for key in SCENE_KEYS}
        if (any(off[key] != value for key, value in settings.items()) or
                off['graphics_sha256'] != on['graphics_sha256'] or
                off['render_profile_requested'] != on['render_profile_requested']):
            raise ValueError(f'{case} pair does not match the scene and graphics settings')
        if scene is not None and (settings != scene or on['horizon_haze_requested'] != enabled_strength):
            raise ValueError('The backends used different scenes or Horizon Haze strengths')
        scene, enabled_strength = settings, on['horizon_haze_requested']
        before, after = off['runtime_sha256'], on['runtime_sha256']
        profile = ('northlight-quality.ini' if case == 'native-vulkan' or 'northlight-quality.ini' in before
                   else 'northlight/northlight.debug.ini')
        if before.keys() != after.keys() or {key for key in before if before[key] != after[key]} != {profile}:
            raise ValueError(f'{case} pair must differ only in the staged {profile}')
        if ImageChops.difference(off_image, on_image).getbbox() is None:
            raise ValueError(f'{case} off and on captures contain identical RGB pixels')
        comparisons[case] = {
            'off_report': str(off_path.resolve()),
            'on_report': str(on_path.resolve()),
            'image': expected_files[2],
            'changed_runtime_input': profile,
        }
    return {
        'status': 'PASS',
        'scope': 'Horizon Haze activation on both Vulkan backends',
        'scene': scene,
        'enabled_strength': enabled_strength,
        'backends': comparisons,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('native_off', 'native_on', 'layer_off', 'layer_on'):
        parser.add_argument(name, type=Path, help='Gameplay result.json path')
    args = parser.parse_args()
    try:
        result = verify((args.native_off, args.native_on, args.layer_off, args.layer_on))
    except (KeyError, OSError, TypeError, ValueError) as error:
        print(f'Horizon Haze comparison failed: {error}', file=sys.stderr)
        return 1
    print(json.dumps(result, indent=2))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
