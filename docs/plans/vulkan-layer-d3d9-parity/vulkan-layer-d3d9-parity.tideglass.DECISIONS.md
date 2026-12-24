# Tideglass parity: decisions

- Task 1.2: the `gpu` suite and the GPU tests in the `vklayer` suite (`test_vklayer_gpu.py`, `test_vklayer_dynamic_depth.py`) were not used as evidence, although §2 asks for them after each shared change. The user skipped them as unnecessary for a panel and settings-file task.
- Task 1.3: the `gpu` suite and the GPU tests in the `vklayer` suite were not run, although §2 asks for them after each shared change. The user skipped them for this task.
- Task 1.3: no panel control changed from unavailable to available. The underwater pass now reads `water.ini`, so `UnderwaterVisibility` and `UnderwaterDaylight` act from the file, but they stay greyed until task 6.3 checks them on the GPU.
- Task 2.1: the plan says slime arrives through the non-magma branch. `src/proxy/device_tideglass.inl` records that stock slime shares the magma shaders, so the liquid archive separates the medium per pixel for both verified shader pairs.
- Task 2.1: a magma-shader pixel without matching archive evidence keeps its native look, because magma and slime cannot be told apart there. Water-shader pixels without evidence stay water.
- Task 2.1: the `gpu_vulkan` suite was run instead of the `gpu` suite, although §2 asks for `gpu` after each shared change. The user asked for this.
- Task 3.1: shore foam and shore waves were left to task 7.1, which must also connect its ground height map to the water shader and check them. The shader needs that map and the layer has none yet. The user chose this.
- Task 3.1: the refraction fix lives in the layer's build-time copy of `water_ps.hlsl`, so D3D9's output is unchanged. Depth was read per texel but color was filtered, which mixed foreground color into water beside it.
- Task 3.1: the liquid clock now wraps at 3600 seconds like D3D9's, in the magma and underwater passes too, because all three must show the same waves. The layer wrapped at 86400, which cost fast waves their float precision.
- Task 3.1: the GPU tests check that each control works at its minimum and maximum, but they do not compare the image with D3D9. That comparison is left to the matched runs of step 13.
- Task 3.2: edge smoothing covers only the water that the layer paints. Slime and magma stay unsmoothed, because step 6 names only the water surface files. D3D9 smooths the whole frame.
- Task 3.2: edge smoothing and lamp glints are skipped while a `RefractionDebug` or reflection debug view is on, because those views show exact colors. `ReflectionView` and `SeabedDebug` do not count, because the layer does not draw them.
- Task 3.2: the `gpu` suite was not completed, although §2 asks for it after each shared change. The user skipped it for this task. The `vklayer`, `source` and `architecture` suites passed.
