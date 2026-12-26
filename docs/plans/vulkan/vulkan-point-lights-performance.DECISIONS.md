# Vulkan point light performance decisions

- Task 1.4 captures point shadows on and off in one launch by switching `PointShadows` in the in-game panel, because the setting applies live and this keeps the view identical.
- Task 1.4 isolation runs start from the shipped Quality preset, not the tester's own settings, so the result applies to default installs.
- Task 2.1 also edits `lamp_actor_casters.h`, which P1A.1 does not list, because the count of placed models tested is only known inside `placed()`. It is added up once per call, not once per model.
- Task 2.3 compares against a fresh build of `73d0d598`, not the archived baseline DLLs, because a merge after those builds changed other layer code.
- After task 2.3 the user chose to skip Groups 3 to 5 (tasks 3.1 to 5.2) and run tasks 6.1 to 6.4 next. The task 2.3 captures replace the 5.2 comparison as the gate for 6.1 to 6.3, and Group 6 no longer depends on Group 5, because the remaining cost is mostly lamp actor CPU time.
- Task 6.2 narrows `Regs` to two vec4s, not one, and adds no buffer. The dynamic offset selects the face's existing caster constants in `PointShadowCubes::constants`, where `LocalSphere` is the second row, so a merge uploads nothing. The render pass and pipeline are cached by the effect host, which also destroys them. `hostAddPool` gained dynamic uniform buffers for the per-frame set, as Phase 2 allows.
- Task 6.3 compares three builds, not two, so 6.1 and 6.2 each get a verdict. All three include merge `79208c09`, because it changed light code the layer shares and the task 2.3 builds predate it.
