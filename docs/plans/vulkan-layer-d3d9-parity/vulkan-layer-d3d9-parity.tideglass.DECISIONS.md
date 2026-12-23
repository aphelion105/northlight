# Tideglass parity: decisions

- Task 1.2: the `gpu` suite and the GPU tests in the `vklayer` suite (`test_vklayer_gpu.py`, `test_vklayer_dynamic_depth.py`) were not used as evidence, although §2 asks for them after each shared change. The user skipped them as unnecessary for a panel and settings-file task.
- Task 1.3: the `gpu` suite and the GPU tests in the `vklayer` suite were not run, although §2 asks for them after each shared change. The user skipped them for this task.
- Task 1.3: no panel control changed from unavailable to available. The underwater pass now reads `water.ini`, so `UnderwaterVisibility` and `UnderwaterDaylight` act from the file, but they stay greyed until task 6.3 checks them on the GPU.
