#!/usr/bin/env python3
"""Khronos validation with synchronization checks for Northlight Vulkan layer runs.

enable() adds the layer through the loader's own variables (never VK_LAYER_PATH, see
.agents/docs/vulkan-layer-rules.md) and logs to a file; summary() reads that file back.
Call enable() after the caller has stripped the loader variables from the child environment.
"""
from collections import Counter
import itertools
import os
from pathlib import Path
import re

LAYER = 'VK_LAYER_KHRONOS_validation'
KNOB = 'VKLAYER_GPU_VALIDATION'   # a folder: the GPU tests then run with validation and one log per run in it
_runs = itertools.count(1)
MANIFEST = 'VkLayer_khronos_validation.json'
NORTHLIGHT_LAYER = 'VK_LAYER_NORTHLIGHT'


def sdk_bin(environ=None, root=Path('C:/VulkanSDK')):
    """The Vulkan SDK Bin folder that holds the validation layer manifest: $VULKAN_SDK, else the newest under root."""
    environ = os.environ if environ is None else environ
    candidates = []
    if environ.get('VULKAN_SDK'):
        candidates.append(Path(environ['VULKAN_SDK']) / 'Bin')
    if root.is_dir():
        candidates += [folder / 'Bin' for folder in sorted(root.iterdir(), reverse=True)]
    for folder in candidates:
        if (folder / MANIFEST).is_file():
            return folder
    raise FileNotFoundError('The Khronos validation layer was not found: install the Vulkan SDK or set VULKAN_SDK')


def enable(env, log_path, bin_dir=None):
    """Turn on validation and synchronization validation in env, logging to log_path."""
    bin_dir = sdk_bin() if bin_dir is None else Path(bin_dir)
    paths = [p for p in env.get('VK_ADD_LAYER_PATH', '').split(os.pathsep) if p]
    if str(bin_dir) not in paths:
        paths.append(str(bin_dir))
    env['VK_ADD_LAYER_PATH'] = os.pathsep.join(paths)
    layers = [name for name in env.get('VK_LOADER_LAYERS_ENABLE', '').split(',') if name]
    if LAYER not in layers:
        layers.append(LAYER)
    env['VK_LOADER_LAYERS_ENABLE'] = ','.join(layers)
    env.update(VK_KHRONOS_VALIDATION_VALIDATE_SYNC='true',
               VK_KHRONOS_VALIDATION_DEBUG_ACTION='VK_DBG_LAYER_ACTION_LOG_MSG',
               VK_KHRONOS_VALIDATION_REPORT_FLAGS='info,warn,error',
               VK_KHRONOS_VALIDATION_LOG_FILENAME=str(log_path))
    return env


def summary(text):
    """What a validation log shows: the layer loaded with synchronization checks on, sync hazards by type, error and warning counts."""
    hazards = Counter(re.findall(r'Validation Error: \[ (SYNC-HAZARD[\w-]*) \]', text))
    return {'loaded': 'CURRENT-VALIDATION-ENABLED' in text and re.search(r'^\s*- Synchronization\s*$', text, re.M) is not None,
            'sync_hazards': dict(hazards),
            'errors': len(re.findall(r'Validation Error:', text)),
            'warnings': len(re.findall(r'Validation Warning:', text))}


def from_knob(env, environ=None):
    """GPU test hook: with $VKLAYER_GPU_VALIDATION set, validate this child run and log into that folder."""
    environ = os.environ if environ is None else environ
    folder = environ.get(KNOB)
    if folder:
        bin_dir = sdk_bin(environ)
        Path(folder).mkdir(parents=True, exist_ok=True)
        enable(env, Path(folder) / f'run-{os.getpid()}-{next(_runs)}.log', bin_dir)
    return env
