# Northrend transports in Tideglass reflections on WowClient64.exe

Worked 2026-11-28 to 2026-11-29.

## Status: done

The Valgarde ferry is reflected in Tideglass owned-world reflections on the installed WowClient64.exe (PE timestamp 0x6b089622). On the last in-game check, the ferry was docked at load and the water core logged `captured=10 cached_displays=1 model_draws=59`.

The work is three commits on `feat/tideglass-x64-transport-reflections`:

| # | Commit | What it does |
|---|---|---|
| 1 | Locate Tideglass x64 inputs from code signatures | Replaces fixed RVAs with signature-resolved globals, so liquid, materials and ship wakes work on the current client again |
| 2 | Reflect x64 transports in Tideglass owned reflections | Adds a host ABI tail for reflection objects. Reads transport poses from the transport list, GO type 11 transports and the object manager |
| 3 | Give Tideglass live reflection asset slots to the displays nearest the camera | Core fix: the 4 live model slots follow the nearest displays |

## The goal

The ships that sail Northrend harbours should show in water reflections on the x64 client: Valgarde ferries, Moa'ki and Kamagua turtle boats. On AMD64, Northlight builds the water frame itself, so it has to find the transports in client memory and pass their poses on.

## What happened, in order

### 1. Every Tideglass x64 read was off on the installed client

The AMD64 adapter used fixed RVAs gated by `legacyImageBase()`, which only admits build 0x6b05ba65. The installed client is 0x6b089622 and fails that gate. So the camera liquid state, the magma and slime materials and the ship wakes were all off, not just reflections.

**Fix (PR 1):** each global is resolved from masked code signatures, like the world context already does. A feature group (liquid, materials, ships) turns on only when all of its signatures match exactly once and their targets fall in the expected PE sections. On 0x6b05ba65 the resolver gives exactly the old constants. If a future client update moves these globals, they are found again. If it changes the code around them, the affected group switches off instead of reading the wrong memory.

Values on both builds:

| value | old 0x6b05ba65 | installed 0x6b089622 |
|---|---|---|
| CameraType | 0x1b746d8 | 0x1bfcf28 |
| CameraDepth | 0x1b6a840 | 0x1bf2eb0 |
| LiquidTypes | 0x193b750 | 0x19c3cb0 |
| LiquidSettings | 0x1bd9da8 | 0x1c62938 |
| TransportList | 0x1950ef0 | 0x19d9450 |
| MapObjTransport vtable | 0xadf1b8 | 0xb58418 |
| GO type 11 Transport vtable | 0xae7080 | 0xb60238 |

### 2. No path carried transports from the host to the core

`WaterHostWorldFrame` had no field for reflection objects, so live transports never reached the owned reflection world: `captured=0` every frame.

**Fix (PR 2, ABI):** an optional reflection-object tail is added to `WaterHostWorldFrame`.
- `copy_frame` accepts the record with or without the tail, and validates each object.
- The host client falls back to the shorter record for older cores, so old and new builds still work together.
- `tideglass/source.json` is re-pinned and has `northlight_changes` entries.

### 3. Transport poses

The following field offsets are the same in all 8 builds checked:
- **Type part pointer:** GO object +0x2e0 points to the type part. The type part's +8 points back to its owner.
- **Type part fields:** +0x38 position, +0x44 speed, +0x48 route time.
- **World matrix:** the owner's 4x4 world matrix (row vectors) is at +0x2f0, with the translation at +0x320.
- **Descriptors:** at owner +0x10. They hold the GUID at +0, the entry at +0xc, the scale at +0x10 and the display (GAMEOBJECT_DISPLAYID, field 8) at +0x20.

The type part's Move rebuilds the matrix **without** scale. CGGameObject_C's own rebuild (vtable slot 5) applies scale. Each pose is proven at runtime: the type part must point back to its owner, and the scale getter (vtable slot 15) must still be the expected 10 bytes.

**Transport list ships:** they are passed only while their route time moved in the last second. The client only advances a route on the current map, so this keeps ships on other maps out.

**GO type 11 transports:** some servers spawn harbour ships as GO type 11 instead of MapObjTransport. They share the getters and the Move pose layout, so their vtable is found from their constructor and admitted under the same proof.

First in-game check: zeppelins at Warsong Hold and Vengeance Landing were read correctly, and one reached the core (`captured=1 cached_displays=1`). **But the Valgarde ship that the user watched dock was never in the transport list.**

### 4. Why the ferry was missing: the server moves it

The client adds a transport to its list only when the type part has a client path (`typePart+0x18 != 0`). This happens in the list insert at installed 0x4637b0. The ferries and turtle boats are moved by server position updates and have no client path, so they never join the list. The only place that holds them is the object manager.

### 5. Finding the object manager, and two dead ends

The object manager lives in TLS: `[gs:0x58][tlsIndex] + slot`. Only the client's main thread has one, and Tideglass inputs are read on that thread.
- **TLS index:** at installed RVA 0x1e2ef10. It is checked against the PE TLS directory's AddressOfIndex.
- **Slot:** 0x71350 installed, 0x71340 old, 0x70ef0 in 5e0ee683 and Vulkan builds.

Both are read from the console status function, which prints "Active objects: %u objects (%u visible)".

**Dead end A, the visible list (+0x138):** in game it held one object, a client-routed lift. Objects are linked into and unlinked from it per GUID (0x4cd8d0 links, 0x4ccab0 unlinks), so it is not "everything near you".

**Dead end B, the full object list (+0x8):** in game the walk stopped after 1-2 objects.

**What worked, the hash table slot lists:** the slot array is at [manager+0x30] and the mask at [manager+0x40]. Each slot is 24 bytes {linkOffset, prev, next}, with link offset 0x30. Walking all slots found 14-66 objects and 16 transports, including the Valgarde ferry (display 7446, z ≈ 0, moving). The user saw its reflection once.

The table layout is proven by code: the unlink function 0x4ccab0 loads the same TLS index and slot, then calls the table lookup 0x4d0510. That lookup reads the mask at +0x40 and the 24-byte slot lists with the same TSExplicitList helpers the transport list uses. If any of this differs, the object manager source switches off. It resolves in 6 of 8 builds; the two test builds already lack poses, so it is off there.

**At runtime:**
- Every 500 ms the slot lists are walked. Owners whose type part is a ship or type 11 transport are kept, up to the 16 nearest the camera.
- Each frame reads only those 16 poses, without applying scale again (the GO rebuild already scaled the matrix).
- Being in the object manager means the ship is on this map, so these skip the route time gate.
- No Move runs for these ships, so their type part's position and speed are stale. They give reflections but no wakes.

### 6. The core starved the ferry of a model slot

With the object manager source, 10-12 transports of 7 displays reached the core (lifts and zeppelins across the map plus the ferry). But the core logged `cached_displays=0 model_draws=0`.

The core keeps `MaxLiveAssets = 4` live model slots (`world_scene.h`). `ObserveDisplays` freed a slot only when its display left the frame. The first 4 displays seen kept their slots for good, and the nearby ferry never got one.

**Fix (PR 3, core, re-pinned):** `SelectLiveDisplays` in `frame/reflection_object.h`:
- Valid objects are ranked by 2D distance to the camera, and the nearest 4 distinct displays are wanted.
- A slot keeps its display while that display is still wanted, so nothing reloads needlessly.
- Otherwise the slot goes to a nearer display that doesn't have one yet.
- An empty frame leaves the slots alone.

### 7. One run without a reflection, explained

After the core fix, one test showed no ferry reflection: the 16 kept transports were all 800+ units away. A diagnostic build logged what each object table walk saw. On the next test, the first scan right after loading saw only 24 objects and no ferry (the nearest 7446 was a different ferry 10 km away). The next scan, at 64 objects, had the Valgarde ferry 52 units from the camera, and the reflection showed. So the client creates the ferry's object a moment after the world loads, and the 500 ms rescan picks it up. The diagnostics were then removed. What remains is one transport count line every 5 s: layout, ships, known, posed, tracked, moving, in_range, emitted and the nearest display.

## Verification

- `python scripts/run_tests.py --suite source --strict`: 37/37 pass.
- `scripts/tideglass_source.py` verifies the re-pinned Tideglass source.
- The layout tests use synthetic `.text` with every signature placed once. Negative cases check that a wrong target, a changed offset, a duplicate match, an out-of-section global or a mismatched TLS index or slot each switch off the right group.
- The input tests cover route gating, known ships skipping it, and `SelectLiveDisplays` (nearest replaces farthest, others keep their slots, repeats count once, empty frames and invalid poses leave the slots alone).
- In game on 0x6b089622 at Valgarde: ferry reflected, `captured=10 cached_displays=1 model_draws=59`.

## Not covered, follow-ups

- **Turtle boats (display 7634) are M2 models.** `LiveAssets()` in the core only builds `.wmo` displays, so they reach the core but don't draw. This is the next core change.
- The `test_draw_gates` encoding fix.
- Transport poses for the `NATIVE_GX` path.
