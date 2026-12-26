# Vulkan point light performance decisions

- Task 1.4 captures point shadows on and off in one launch by switching `PointShadows` in the in-game panel, because the setting applies live and this keeps the view identical.
- Task 1.4 isolation runs start from the shipped Quality preset, not the tester's own settings, so the result applies to default installs.
- Task 2.1 also edits `lamp_actor_casters.h`, which P1A.1 does not list, because the count of placed models tested is only known inside `placed()`. It is added up once per call, not once per model.
