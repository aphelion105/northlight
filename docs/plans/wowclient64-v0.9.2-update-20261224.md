# WowClient64 v0.9.2 (c5de6c80): Vulkan layer impact

Checked 24 December 2026. **Changes are needed.** The new client's data moved, so
the layer does not recognise the executable. The layer still loads and finds the camera,
but its client build check fails and several effects switch off. Three small changes
fix every break found. No shader or render hook change was found to be needed.

Nothing here was run in the game. The findings come from reading both executables
and running the layer's own address lookup code on them.

| | Installed client | New client |
| --- | --- | --- |
| SHA-256 | `aa791f98…94a372cbe`, listed in the build catalog | `1e28f195…d5ec8693`, not listed |
| Image size | `0x2582000` | `0x1fd0000` |

New executable: `D:\Games\wow64\WowClient64-v0.9.2-c5de6c80-Update\WowClient64.exe`

## What breaks without changes

The build catalog is `src/vklayer/northlight-client-builds.json`. It lists, per
executable hash, the addresses the layer may read and hashes of the code that proves them.

| Effect | Result on the new client | Cause |
| --- | --- | --- |
| Northlight sun shadows (`StaticShadows`) | Off. The layer cannot confirm that the game's own shadows are off | No catalog entry |
| Early spell fog, equipment fog and equipment lights | Rejected, because the layer cannot read the game's frame number | No catalog entry |
| Volumetric clouds | Replaced by the flat cloud layer | No catalog entry, including its weather section |
| Rain, snow and sand on the lens | Uses weather guessed from draws, not the game's own weather value | Address lookup fails |

The lens lookup is shared code. The D3D9 and D3D11 x64 backends lose the same weather
value, and the D3D9 x64 signature check fails for this reason alone.

## Required changes

### 1. Teach the weather lookup the new instruction order

File: `src/world/world_context_x64_layout.h`, function `resolveWeather`.

The lookup searches for the code that computes sky weather intensity. The compiler now
emits it without the two register restores the current patterns expect (new address
`0x561831`). The other weather patterns still match. Add a third pattern before `wind`:

```cpp
const auto reordered=view.unique("\x48\x8b\x05????\x0f\x28\x74\x24\x50\x0f\x28\x7c\x24\x40\xf3\x0f\x10\x40\x28\xf3\x0f\x59\x40\x14\xf3\x0f\x11\x47\x4c");
```

Then require exactly one of the three patterns, and read the address from that one:

```cpp
if(int(bool(density))+int(bool(alternate))+int(bool(reordered))!=1||!wind||(!type&&!inlineType)||!storm||!reset)return;
const auto slot=view.rip(density?density:alternate?alternate:reordered,3,7);
```

Test first: add the new instruction order to `testWeather` in
`tests/test_x64_client_signatures.cpp` and confirm it fails.

### 2. Teach the catalog script the inlined weather type check

File: `scripts/find_client_build_fields.py`, function `derive_precipitation`.

The script omits the `precipitation` section because the standalone function
`Weather::GetType` is gone. The compiler copied its body into the weather transition
(`0x72aaf0`). When the `GET_TYPE` bytes are not found, search for these 93 bytes instead:

```text
4883b94001000000 48896808 48897010 be01000000 4c896018 4c8968e0 440fb6ac24a0000000
4c8970d8 41b601 44886925 0f2970c8 7404 8bc6 eb20 4883b94801000000 7407 b802000000 eb0f
488b8150010000 48f7d8 1bc0 83e003 3bc7
```

Record them as two proofs of 48 and 45 bytes, because one proof can hold at most 80.
Keep preferring `GET_TYPE`: the installed client contains both forms, and its entry must
not change. Test first in `tests/test_find_client_build_fields.py`.

### 3. Add the new client to the build catalog

File: `src/vklayer/northlight-client-builds.json`. Run the script after change 2, or
paste this entry into `builds`. The unchanged script produces it without `precipitation`,
which would leave volumetric clouds off.

```json
"1e28f195ca9cb95cba04a3e8e822039558bbfb0d4fbe5334f78fcd2fd5ec8693": {
  "note": "WowClient64.exe, PE timestamp 0x327cd230, image size 0x1fd0000",
  "quality": "0x1b0aba4",
  "dirty": "0xf02a5c",
  "cvar": "0x1d60c10",
  "proofs": [
    {"rva": "0x75fb78", "size": 72, "hash": "0x0b2882e1e6b3e1b5"},
    {"rva": "0x75ef50", "size": 65, "hash": "0xe5a91746c1bcac9c"},
    {"rva": "0x245dc3", "size": 30, "hash": "0x8a428b0670b7cbc5"},
    {"rva": "0x245e57", "size": 23, "hash": "0x5c7e4ec5008b8728"},
    {"rva": "0x245f7c", "size": 14, "hash": "0x251b971fcc3735cc"},
    {"rva": "0x245fc7", "size": 15, "hash": "0xb132ff5cfd77c59f"}
  ],
  "frame": {
    "open": "0x103b57c",
    "serial": "0x103b598",
    "proofs": [
      {"rva": "0x8dae10", "size": 23, "hash": "0x16d8357e05aa29ac"},
      {"rva": "0x8db070", "size": 24, "hash": "0x045418ca10d1fcbc"},
      {"rva": "0x8d864b", "size": 20, "hash": "0xe6c7c29174372e37"},
      {"rva": "0x8d75ca", "size": 30, "hash": "0xcc41f5907bd317a9"},
      {"rva": "0x8d78a0", "size": 9, "hash": "0xe0449330f55af0ed"}
    ]
  },
  "precipitation": {
    "weatherSlot": "0x1d57cd0",
    "updateTick": "0x1d52758",
    "quarter": "0xb2111c",
    "fourThirds": "0xb87e70",
    "proofs": [
      {"rva": "0x72aaf0", "size": 48, "hash": "0x324f8551e2bef002"},
      {"rva": "0x72ab20", "size": 45, "hash": "0x0b39fb1216a8d477"},
      {"rva": "0x75aab3", "size": 12, "hash": "0x6a7b7d81263b9034"},
      {"rva": "0x561831", "size": 32, "hash": "0xb5906eb3ab040804"},
      {"rva": "0x72a8dc", "size": 25, "hash": "0x47ed7e6a0b54edb8"},
      {"rva": "0x728e5b", "size": 14, "hash": "0x82227921ab87c1db"}
    ]
  },
  "sky": {
    "info": "0x1d60d50",
    "proofs": [
      {"rva": "0x769f3a", "size": 7, "hash": "0xb529c263da51df17"},
      {"rva": "0x769f74", "size": 7, "hash": "0xbde3efb0f13a2928"},
      {"rva": "0x769f8b", "size": 7, "hash": "0xc4e804f16c141c91"},
      {"rva": "0x769fb8", "size": 7, "hash": "0xf42ddd568bb6b8c0"},
      {"rva": "0x769fcf", "size": 7, "hash": "0x2cfd0abb99e836ad"},
      {"rva": "0x769ffc", "size": 7, "hash": "0x56eeeb76ef4763dc"},
      {"rva": "0x76b0e7", "size": 8, "hash": "0x28b9f4977d732612"},
      {"rva": "0x76af2a", "size": 8, "hash": "0xdb3784a4193420cc"}
    ]
  }
}
```

If only the JSON file is replaced in the installed `northlight` folder, everything in the
table except the lens weather comes back. Lens weather needs a rebuilt DLL.

## Evidence

A scratch copy of the repository with changes 1 to 3 was tested on both executables:

- The new client resolves every address. All four catalog sections verify (shadow proofs
  6/6; frame, precipitation and sky pass), and the lookup and the catalog
  agree on the weather address.
- The full signature check passes on both clients, including its synthetic tests.
- The changed script reproduces the existing entries for `aa791f98` and `8fa38d3f` exactly.
- With the repository's current code, the same check fails on the new client only.

## Why the rest should keep working

- **Shaders.** The 1,581 files the update ships in `VulkanShaders` match the installed ones
  byte for byte. All 18 SPIR-V modules (compiled GPU programs) found inside the executable
  are identical too. Shader recognition and the per-draw data those shaders read
  therefore still apply.
- **Vulkan calls.** The Vulkan function and extension names in both executables are the
  same 187, so there is no sign of a call the layer has not seen.
- **Loading.** The client still imports `VERSION.dll`, which is how the layer gets in. The new
  overlay detection list does not contain Northlight.
- **Camera, sky, water, ships.** The lookup finds all of them. Camera and view offsets did
  not change.

## Changelog items to watch

No code change is proposed for these. The risks come from reading code, not from a failure.

| Client change | Possible effect on the layer | What to check |
| --- | --- | --- |
| Extended dynamic state (depth settings changed while recording) is now off by default on AMD | AMD players use the layer's older fixed-state path. `test_vklayer_dynamic_depth.py` compares both paths in several scenes | One session with `gxVkExtendedDynamicState 0`; compare masks and actor shadows |
| `gxVkBindless 0` replaces the 65,536-texture table with one slot | Aurora, blob shadows and weather textures look textures up in that table, so they may stop working. The default is automatic | Treat as a diagnostic setting; ask for its value in bug reports |
| Parallel capture for terrain, lower thresholds for buildings | The number of command buffers in the world pass may change. The layer uses it to recognise that pass, with fallbacks for low counts | Look at open ground, a city and an interior. Effects must appear once per frame |
| Fewer copies of shadow and bone data | More draws may share one data block. The layer already expects sharing | Shadows of several moving characters |
| Shadow draws re-sorted, far shadow culling | Only matters while the game's own shadows are on | One pass with the game's Very High shadows |
| New settings panel exposes render scale, sharpening and Hi-Z culling (skipping hidden objects on the GPU) | More players will use a scaled world image or GPU-written terrain draws | Render scale 75 and each Hi-Z mode |
| MSAA layout tracking fix | None expected. The layer's effects already skip multisampled passes | Start once with MSAA on, confirm no crash |
| Device loss at startup switches the next launch to D3D9Ex | A crash caused by the layer could look like "Northlight stopped loading" | Check `gxApi` and the client log for `early startup device loss` |

The remaining items (audio, saved variables, bug reporter, creature overrides, CPU culling,
library upgrades, cloud texture upload timing) touch nothing the layer was found to use.

## Verification after the changes

1. Run `python tests/test_x64_client_signatures.py <new exe>` and
   `python tests/test_vklayer_frame_state.py <new exe>`. The second must print
   `Screen weather slot: 1d57cd0`. It passes even when that value is 0, so read the line.
2. Run `python scripts/run_tests.py --agent test_find_client_build_fields.py`.
3. Run `python scripts/find_client_build_fields.py <new exe>` and confirm it prints no
   warnings and matches the `1e28f195…` entry in `src/vklayer/northlight-client-builds.json`
   (including all 6 precipitation proofs). While `aa791f98` is still installed, also run
   `python scripts/find_client_build_fields.py D:\Games\wow64\WowClient64.exe` and confirm
   it reproduces the existing `aa791f98…` entry unchanged.
4. Apply the v0.9.2 update from `D:\Games\wow64\WowClient64-v0.9.2-c5de6c80-Update\` to
   `D:\Games\wow64`, then build and install with
   `python scripts/package_vulkan_layer.py --install D:\Games\wow64`.
5. Launch the updated client and check `northlight\northlight.vulkan.log`. Expect
   `sha256=1e28f195ca9cb95cba04a3e8e822039558bbfb0d4fbe5334f78fcd2fd5ec8693 entry=loaded image=resolved proofs (passed/total): shadow=6/6 frame=5/5 precipitation=6/6 sky=8/8`,
   then `STATICSUN native owned=1` in the world with the game's shadows off.
6. In game, check sun shadows, volumetric clouds, spell fog, and rain or snow on the lens,
   then the table above.
