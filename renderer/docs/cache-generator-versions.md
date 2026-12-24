# Cache compatibility revisions

`scripts/install_world_cache.py` defines explicit `CACHE_VERSIONS` for scene,
lights, fog, celestial assets, transports, instance metadata and validation. They are recorded
in cache inputs, prebuilt variant manifests and installer `BUILD-INFO.json`.

The December 18 refresh of 0.4.1 advances every revision. Scene 5, lights 3,
fog 3, celestial 2, instances 2 and validation 2 replace the December 17
data in one pass. The installer saves the group selection before the swap
and rebuilds the selected dungeons and raids from the new geometry. Old
emitter indices and transmission meshes stay out of the replacement.
The art cache also includes these revisions in its input hash.

The Windows Vulkan installer shares the same upgrade path for an existing
managed cache. Run `Install.cmd "C:\Games\WoW" --cache-only` from that
package to refresh a shared x64 cache without changing graphics APIs.
Generated D3D9 material maps, Tideglass reflection textures and Vulkan
pipelines have separate keys and rebuild on demand.

A DLL release, rebuild, source edit or source hash change does not invalidate a
versioned cache. Source hashes remain provenance. The client archive chain,
locale, selected maps and tiles still identify the data being generated.

When generated data or its interpretation changes, increment the affected
revision. For local builds, a scene revision rebuilds geometry and its dependent lights/fog. A
light, fog, celestial or transports revision rebuilds only that step. Instance groups track
scene and light revisions separately, preserving geometry on a light-only update.
Validation-only instance updates run the validator without rebuilding geometry.

The transports step exports the ship and zeppelin models that map files never
place, as `transports/<display id>.fgs`, for water reflections. If a locally built
cache is otherwise current and lacks the `transports` revision, the installer
runs just that step. A present but invalid revision still causes a full rebuild.

Prebuilt variants have a file list and digest for the whole cache. If a variant
lacks the `transports` revision, the installer needs an updated archive or a
full local rebuild. The rebuild is subject to the installer’s memory check.

Revision 1 introduces this scheme together with native fixture ownership and
flame-origin data. Unversioned caches rebuild once. Historical source-equivalence
rules cannot mark an unversioned cache current. A missing native-fixture catalog
is repaired by rebuilding lights, even if the revision is unchanged.

The scene digest also includes a hash of the server spawn rows
(`renderer/server-spawns.tsv` by default, or `--server-spawns SOURCE`). The hash
covers the rows, not the file path, so regenerating the file from an unchanged
dump keeps the cache current. Caches built before this input existed rebuild
their scene once. Changing the spawn rows has the same effect as a scene
revision.

`test_install_world_cache.py` verifies unchanged files and timestamps after a
source-only reinstall, explicit revision changes, legacy migration, incomplete
data repair, instance reuse and interrupted swaps. `test_install_delivery.py`
checks version compatibility for prebuilt variants and complete package imports.
