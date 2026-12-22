#!/usr/bin/env python3
# northlight-test:
"""Khronos validation with synchronization checks is switched on for the layer runs through the loader's own
variables only: the Northlight layer stays first, VK_LAYER_PATH is never set and the log goes to a file."""
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
import vk_validation as validation


class ValidationTests(unittest.TestCase):
    def test_enable_adds_the_layer_after_northlight_and_keeps_existing_paths(self):
        with TemporaryDirectory() as folder:
            bin_dir = Path(folder)
            (bin_dir / 'VkLayer_khronos_validation.json').write_text('{}')
            runtime = str(bin_dir / 'runtime')
            env = {'VK_ADD_LAYER_PATH': runtime, 'VK_LOADER_LAYERS_ENABLE': 'VK_LAYER_NORTHLIGHT'}
            validation.enable(env, Path(folder) / 'validation.log', bin_dir)
        self.assertEqual(env['VK_LOADER_LAYERS_ENABLE'], 'VK_LAYER_NORTHLIGHT,VK_LAYER_KHRONOS_validation')
        self.assertEqual(env['VK_ADD_LAYER_PATH'].split(os.pathsep), [runtime, str(bin_dir)])
        self.assertNotIn('VK_LAYER_PATH', env)
        self.assertEqual(env['VK_KHRONOS_VALIDATION_VALIDATE_SYNC'], 'true')
        self.assertTrue(env['VK_KHRONOS_VALIDATION_LOG_FILENAME'].endswith('validation.log'))

    def test_enable_is_idempotent(self):
        with TemporaryDirectory() as folder:
            bin_dir = Path(folder)
            (bin_dir / 'VkLayer_khronos_validation.json').write_text('{}')
            env = {}
            validation.enable(env, bin_dir / 'a.log', bin_dir)
            validation.enable(env, bin_dir / 'a.log', bin_dir)
        self.assertEqual(env['VK_LOADER_LAYERS_ENABLE'], 'VK_LAYER_KHRONOS_validation')
        self.assertEqual(env['VK_ADD_LAYER_PATH'], str(bin_dir))

    def test_gpu_knob_validates_only_when_set(self):
        with TemporaryDirectory() as folder:
            bin_dir = Path(folder) / 'Bin'
            bin_dir.mkdir()
            (bin_dir / 'VkLayer_khronos_validation.json').write_text('{}')
            logs = Path(folder) / 'logs'
            # A different valid SDK on the host must not mask a lost override.
            host = Path(folder) / 'host'
            (host / 'Bin').mkdir(parents=True)
            (host / 'Bin' / 'VkLayer_khronos_validation.json').write_text('{}')
            child = {'VK_LOADER_LAYERS_ENABLE': 'VK_LAYER_NORTHLIGHT'}
            with patch.dict(os.environ, {'VULKAN_SDK': str(host), validation.KNOB: str(host / 'logs')}):
                self.assertEqual(validation.from_knob(child.copy(), {}), child)
                env = validation.from_knob(child.copy(), {validation.KNOB: str(logs), 'VULKAN_SDK': folder})
                self.assertEqual(env['VK_ADD_LAYER_PATH'], str(bin_dir))
                self.assertEqual(env['VK_LOADER_LAYERS_ENABLE'], 'VK_LAYER_NORTHLIGHT,VK_LAYER_KHRONOS_validation')
                self.assertEqual(Path(env['VK_KHRONOS_VALIDATION_LOG_FILENAME']).parent, logs)
                self.assertTrue(logs.is_dir())
                self.assertFalse((host / 'logs').exists())
                default = validation.from_knob(child.copy())
                self.assertEqual(default['VK_ADD_LAYER_PATH'], str(host / 'Bin'))
                self.assertEqual(Path(default['VK_KHRONOS_VALIDATION_LOG_FILENAME']).parent, host / 'logs')

    def test_check_logs_requires_every_child_and_rejects_diagnostics(self):
        loaded = 'Validation Information: [ CURRENT-VALIDATION-ENABLED ]\n  - Core Checks\n  - Synchronization\n'
        with TemporaryDirectory() as folder:
            good, other = Path(folder) / 'good.log', Path(folder) / 'other.log'
            good.write_text(loaded)
            enabled = {validation.KNOB: folder}
            validation.check_logs([], {})
            validation.check_logs([good], enabled)
            for logs in ([], [good, good]):
                with self.assertRaisesRegex(AssertionError, 'unique'):
                    validation.check_logs(logs, enabled)
            with self.assertRaisesRegex(AssertionError, 'missing'):
                validation.check_logs([good, other], enabled)
            for text in ('', '  - Synchronization\n', loaded.replace('  - Synchronization\n', '')):
                other.write_text(text)
                with self.assertRaisesRegex(AssertionError, 'did not load'):
                    validation.check_logs([good, other], enabled)
            for level, code in [('Error', 'VUID-vkCmdDraw-None-08114'), ('Error', 'SYNC-HAZARD-WRITE-AFTER-WRITE'),
                                ('Warning', 'ShaderOutputNotConsumed'), ('Performance Warning', 'BestPractices')]:
                with self.subTest(level=level, code=code):
                    other.write_text(loaded + f'Validation {level}: [ {code} ] Object 0\n')
                    with self.assertRaisesRegex(AssertionError, code):
                        validation.check_logs([good, other], enabled)

    def test_from_knob_tracks_only_fresh_logs_even_after_pid_reuse(self):
        with TemporaryDirectory() as folder, patch.object(validation, '_runs', iter([1, 2, 3])):
            root = Path(folder).resolve()
            (root / 'Bin').mkdir()
            (root / 'Bin' / validation.MANIFEST).write_text('{}')
            stale = root / f'run-{os.getpid()}-1.log'
            stale.write_text('Validation Information: [ CURRENT-VALIDATION-ENABLED ]\n  - Synchronization\n')
            logs = []
            env = {validation.KNOB: folder, 'VULKAN_SDK': folder}
            validation.from_knob({}, {}, logs=logs)
            self.assertEqual(logs, [])
            children = [validation.from_knob({}, env, logs=logs) for _ in range(2)]
            self.assertEqual(logs, [root / f'run-{os.getpid()}-{i}.log' for i in (2, 3)])
            self.assertEqual(logs, [Path(child['VK_KHRONOS_VALIDATION_LOG_FILENAME']) for child in children])
            with self.assertRaisesRegex(AssertionError, 'missing'):
                validation.check_logs(logs, env)

    def test_missing_sdk_is_an_error(self):
        with TemporaryDirectory() as folder:
            with self.assertRaisesRegex(FileNotFoundError, 'validation layer'):
                validation.sdk_bin({'VULKAN_SDK': folder}, Path(folder) / 'none')

    def test_summary_counts_hazards_and_requires_the_layer_banner(self):
        text = ('Validation Information: [ CURRENT-VALIDATION-ENABLED ] | MessageID = 0x1\nvkCreateInstance(): Current Validation Enabled:\n'
                '  - Core Checks\n  - Synchronization\n'
                'Validation Error: [ SYNC-HAZARD-WRITE-AFTER-READ ] Object 0: x\n'
                'Validation Error: [ VUID-vkCmdDraw-None-02699 ] Object 0: y\n'
                'Validation Warning: [ BestPractices ] z\n')
        found = validation.summary(text)
        self.assertEqual(found, {'loaded': True, 'sync_hazards': {'SYNC-HAZARD-WRITE-AFTER-READ': 1}, 'errors': 2, 'warnings': 1})
        self.assertFalse(validation.summary('')['loaded'])
        self.assertFalse(validation.summary('Validation Information: [ CURRENT-VALIDATION-ENABLED ]\n  - Core Checks\n')['loaded'])


if __name__ == '__main__':
    unittest.main()
