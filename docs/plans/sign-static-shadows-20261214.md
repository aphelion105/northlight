# Plan: shop-sign shadows when the sign is off screen (Vulkan layer)

## Problem

Shop-sign shadows disappear once the sign is well outside the view. Today the
layer gets sign shadows only from the replayed actor casters, the client's own
draws for the frame. The client culls a model outside the view, so there is no
draw to replay. See the 14 Dec follow-up in
`docs/investigations/shadow-fog-camera-dropout-20261213.md`.

## Finding (14 Dec): the shop signs are not in the map files

The first plan was to cast the signs from the world cache, the way buildings
and terrain are cast. Step 1 of that plan showed it cannot work.

- **In game:** with the actor shadow radius set to 0 (only static casters left),
  the sign shadows disappear. The signs are not static casters.
- **World cache:** `scripts/probe_static_casters.py` lists the cached casters
  around Trade District (-8890, 577, 99):
  - 57 instances within 40 units, all WMO doodads of `Stormwind.wmo`: barrels,
    torches, jars, banners, two hanging lanterns, a signpost and so on
  - no ADT (MDDF) doodads at all
- **Client map files:**
  - `Stormwind.wmo` has one doodad set (`Set_$DefaultGlobal`, 6157 doodads). The
    only "sign" models in it are 20 `WOODSIGNPOSTNICE01` signposts, and those
    are cached.
  - The 351 doodads not cached are cobwebs, instance portals and two skeletons,
    all dropped by the caster rules as intended.
  - The ADT tiles 28..33 x 45..50 place no M2 doodad within 80 units of the
    point.

So the hanging shop signs come from the server, not the map files. They are
game objects the server spawns (a gameobject spawn plus a display id, which
gives the model), and the client draws them like any other model. The cache
builder never sees them, and no cache change can add them.

## Options

### A. Server spawn data into the cache (recommended if the server DB is reachable)

You run the server (mod-playerbots), so its gameobject spawn table is available.

1. **Export:** one script reads `gameobject` (map, position, rotation, scale,
   entry) joined to `gameobject_template.displayId`. It maps the display id to a
   model path through the client's `GameObjectDisplayInfo.dbc`, and keeps only
   static types (generic or text objects such as signs), never doors,
   transports or chests.
2. **Builder:** `renderer/world_scene_builder.py` places those models as a new
   instance category, or as category 1 with a separate uid range. It reuses
   `m2()` and its caster rules, so the shadows follow the client's rules.
   Rebuild the Azeroth cache and bump the cache version.
3. **Layer:** nothing new beyond the category mask, if a new category is used
   (`src/gi/world_gi.cpp:355` rejects categories above 3, and the near and far
   masks need the new bit).

Pros: correct whether the sign is on screen or not, cached like everything else,
no runtime cost. Cons:
- it ties the cache to one server's spawn data, so another server or a DB
  change needs a rebuild
- signs the server despawns or phases would still cast
- the shadow uses the rest pose, so it doesn't swing

### B. Remember casters seen at runtime

The layer already replays each sign while it is on screen. It could keep a
sign's caster for a while after the sign leaves the view. Its posed geometry
would need copying into a layer-owned buffer, because the client's own buffers
are reused once the frame finishes. The carried-journal attempt in the 14 Dec
investigation failed for exactly that reason.

Pros: no server or cache dependency. Cons:
- a sign never seen this session casts nothing (the "no shadows until I turn
  around" case comes back for signs)
- a copy pass and a memory budget per remembered object
- deciding when a remembered object is stale

### C. Accept the limit

Document it and keep the current behaviour.

## Recommendation

A, if you can export the server's `gameobject` table, because it is the only
option that gives a sign a shadow before it has been seen. Otherwise C. B costs
the most for the least.

## A: data source (chosen 14 Dec)

The server's AzerothCore checkout holds the world database as SQL, so no
database access is needed:
`C:\Users\jonre\Documents\azerothcore-wotlk\data\sql\base\db_world\`
- `gameobject.sql`: one spawn per line, `(guid, id, map, zoneId, areaId,
  spawnMask, phaseMask, position_x, position_y, position_z, orientation,
  rotation0..3, ...)`
- `gameobject_template.sql`: `(entry, type, displayId, name, ..., size, ...)`,
  with 21,581 templates
- `game_event_gameobject.sql` and `pool_gameobject.sql`: holiday and pooled
  spawns

A probe around (-8890, 577) confirms the signs: for example `Pestle's Apothecary`
(entry 25328, type 5, display 751) and `Stormwind Visitor's Center` (entry 63195,
display 681). There are also many holiday decorations (Hallow's End pumpkins,
Brewfest, Love is in the Air, PvP holiday banners) that appear only while their
event runs.

Selection rules:
- map 0 or 1 (and the other continents later)
- template type 5 (generic: signs, banners, decorations)
- not in `game_event_gameobject`, because holiday objects would otherwise cast
  all year
- not in `pool_gameobject`, because only one of the pool spawns at a time

The build reads only the base SQL. The updates folder (`data/sql/updates/db_world`,
42 files touching `gameobject`) is not applied; note this, and revisit it if a
sign is missing.

## If A is chosen: steps

1. **Test first:** a builder test with a fixture spawn row and display id. It
   checks that the instance lands in the right tile with the right transform and
   that its caster batches survive `m2()`. It must fail first.
2. Export script and builder change; rebuild the cache.
3. Probe again: the signs are listed near (-8890, 577).
4. In game, Trade District:
   - a sign's shadow stays when the sign is behind you
   - with the sign on screen, check for a double or darker shadow, where the
     static rest-pose caster and the swinging actor caster overlap
   - if it is darker, skip the static instance while the actor caster for the
     same object is drawn
5. Compare `EFFECTS gpu ms per pass` with the current build, and record the
   outcome in the investigation doc and the changelog.

## Files

- `scripts/probe_static_casters.py`: new, the diagnostic used above
- A: `renderer/world_scene_builder.py`, a new export script,
  `src/gi/world_gi.cpp` (category), tests

## Implementation (2026-12-14)

- `renderer/server_spawns.py` reads the AzerothCore base SQL (`gameobject`,
  `gameobject_template`, `game_event_gameobject`, `pool_gameobject`). It keeps
  continent spawns of type 5 (GENERIC), drops event and pool spawns, and maps
  display ids to models through the client's `GameObjectDisplayInfo.dbc`.
  Rotation is the quaternion `rotation0..3`; when that is all zeros, the yaw from
  `orientation` is used. Scale is the template `size`. Uids carry bit 63, so they
  cannot collide with map uids.
- `world_scene_builder.py --server-core DIR` adds the spawns to each tile as
  ordinary m2 records (category 1). The runtime needs no change.
- `install_world_cache.py --server-core DIR` passes the option through and adds
  a fingerprint of the SQL to the scene digest. Without the option, the digests
  stay the same as before.
- Tests: `tests/test_server_spawns.py` and `tests/test_install_world_cache.py`.
- Real data: 4799 spawns over 509 tiles. Stormwind tiles 30_47, 30_48, 31_47,
  31_48 and 31_49 gained 7, 104, 1, 42 and 10 records. No map records were
  removed.
- The live cache was hot-patched with those 5 tiles.
- Shipped data: the selected rows are in `renderer/server-spawns.tsv` (4799 rows,
  about 370 KB, AzerothCore data under GPL-2.0, see
  `licenses/azerothcore-spawns.txt`). The installer uses it by default, so
  players need no AzerothCore checkout. `--server-spawns SOURCE` accepts another
  TSV file or a checkout. Regenerate the file with
  `python renderer/server_spawns.py --server-core <checkout>`. The scene digest
  hashes the spawn rows, not the source path, so regenerating from an unchanged
  dump triggers no rebuild. Existing caches rebuild their scene once to gain the
  signs.
- In game (2026-12-14): sign shadows stay when the sign is off screen, and on-screen signs show no darker or doubled shadow. Still open: the step 5 GPU timing comparison.
