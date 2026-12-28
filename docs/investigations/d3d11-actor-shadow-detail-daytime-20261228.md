# D3D11: `ActorShadowDetail=1` drops fine actor shadows during daytime (2026-12-28)

Fixed in the primary actor capture path. The GPU fixture now supplies a scene centre for both detail settings and checks that twilight preserves the primary projection.

## Symptom

With `ActorShadowDetail=1` on the native D3D11 add-on (`src/d3d11/`), the fine actor shadow map is built and inset actors are removed from the near cascade, but the daytime fine actor visibility pass evaluates an all-zero matrix (`world[68..72]`), returning `1.0` (unshadowed).

## Cause

- `src/d3d11/d3d11_addon.cpp:2570` calls `s->actors->capture(...)` for the main directional light with `cascadeCenter = frame.scene.pose` (non-null).
- `src/d3d11/d3d11_actor.h:442` passes `cascadeCenter ? nullptr : rows+68` as `fineOutput` to `ActorCasters::begin(...)`.
- Because `cascadeCenter` is non-null during gameplay, `begin()` never copies `fineRows` into `frame.world[68..72]` (`ActorMatrix` in `68..71` and `ActorInfo` `{1, 1/1024, 12, 0}` in `72`).
- `src/d3d11/d3d11_addon.cpp:1587` binds `s.actors->fineMap`, `s.actors->tiles`, and `s.actors->visibility`, and `src/d3d11/d3d11_addon.cpp:1660` sets `frame.world[72][0] = 1.f`, leaving `frame.world[68..71]` and `frame.world[72][1..2]` zero.
- `src/d3d11/d3d11_contact.h:668-672` runs `ActorShadow` / `ActorShadowUniform` against those zero registers (`q.z <= 0` -> returns `1.0`).
- `src/d3d11/d3d11_actor.h:479` (`bindFog`) also copies `rows[68]` (all zeros) instead of `fineRows` into `source.actorMatrix`.
- Menu lighting (`src/d3d11/d3d11_menu_lighting.h`) and the existing GPU test (`tests/d3d11_lighting_cases.inl:1240`) passed `cascadeCenter = nullptr`, and twilight alternate bodies (`src/d3d11/d3d11_addon.cpp:1611`) passed `extra->fineRows` explicitly, hiding the bug.

## Applied fix

1. Add `bool primary = true` to `ActorCasters::capture(Batch&, ...)` in `src/d3d11/d3d11_actor.h` and pass `primary ? rows+68 : nullptr` to `begin(...)` instead of `cascadeCenter ? nullptr : rows+68`.
2. Pass `primary = false` at the `twilightActors` call site (`src/d3d11/d3d11_addon.cpp:2588`) so alternate twilight bodies do not overwrite the main light's `frame.world[68..72]`.
3. Copy `fineRows` directly (instead of `rows[68]`) in `ActorCasters::bindFog` (`src/d3d11/d3d11_actor.h:479`).
4. Extend `tests/d3d11_lighting_cases.inl` with a non-null `cascadeCenter` daytime test for both `detail=true` and `detail=false`, then verify via `test_d3d11_world_gpu.py`.
