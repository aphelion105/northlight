# D3D9 x64 client signature checks

Tested on Windows on 22 December 2026. The [64-Releases feed](https://github.com/suprepupre/64-Releases/releases)
listed five public v0.9.1 updates. Each ZIP matched the SHA-256 digest published by GitHub.
Six distinct local EXEs supplied additional controls, including a copy of the installed
client. None of the eleven EXE hashes was in the build catalog.

All 32 initial compatibility runs passed. Twenty-two covered the eleven EXEs on two backends,
six covered additional scenes and settings, and four used the packaged files.

The fifth update, `661b2f4c`, appeared after the renderer had been built and
packaged. It was checked with the same DLLs and no additional signature changes.

## What changed

On the initial reference client (`3c0203c5`), the original proxy entered the world and
tracked the camera. The weather reader fell back to texture detection, the native
shadow provider stayed unverified, and the Tideglass input mask was zero. A successful
login alone missed all three problems.

The proxy now resolves the following data once from the loaded AMD64 image.

- Scene origin, view and projection come from the camera update. The resolver checks
  the Gx view stack and either the matrix copy function or the inlined row stores.
- Weather uses the matching sky and wind references. The type checks and the storm
  update must agree on the emitter array. The intensity store must agree with the
  reset path. Both standalone and inlined type checks are covered.
- `extShadowQuality` and `farclip` lead to their callbacks through the named CVar
  registrations. The numeric cache fields come from the integer and float stores.
  Native shadow writes require matching fields in the setter and the rendering
  path that consumes the dirty flag and checks quality. Far clip also requires
  a matching world initializer and the verified native clamp.
- Tideglass checks the liquid database and material lookups, transport lists,
  type information, movement methods and the object manager's TLS index.

The signatures still describe specific instruction shapes and object layouts.
A future compiler change can invalidate a match. Missing or conflicting evidence
leaves the affected optional capability unavailable. The weather reader can fall
back to draw detection. The D3D9 shadow controller leaves native shadows alone
if the code or frame values cannot be verified. The Vulkan layer retains its
separate catalog checks.

System D3D9 also exposed an independent startup failure. The first menu boundary
could request a depth copy before the first scene. A failed draw disabled the
renderer for the rest of the session. The proxy now defers that draw until a scene
is open, while preserving the dedicated HDR presentation scene. See the
[Direct3D 9 scene contract](https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9-beginscene).
The x64 gameplay benchmark rejects a renderer disable message when effects
are explicitly enabled.

## Client matrix

All eleven EXEs passed both the offline checks and the moving camera scene on
both backends. The last two columns give the weather used for each passing run.
The two example RVAs are measured hexadecimal values relative to each module.
They differ across all eleven images and are never inputs to the resolver.
The camera pointer occupied three different positions in the world frame.
Each of the sixteen measured image addresses, including the sky, weather,
shadow state and far-clip controls, had eleven distinct RVAs.

| Client | EXE SHA-256 prefix | PE timestamp | Weather RVA | Shadow quality RVA | DXVK 3.2 | System D3D9 |
| --- | --- | --- | --- | --- | --- | --- |
| [v0.9.1-40d8a634](https://github.com/suprepupre/64-Releases/releases/tag/v0.9.1-40d8a634) | `a3a501284de8` | `0x1a1e1d8f` | `1d0d4a0` | `1ac1684` | snow | rain |
| [v0.9.1-d39e49a2](https://github.com/suprepupre/64-Releases/releases/tag/v0.9.1-d39e49a2) | `4d8fc5088782` | `0xf099c3b2` | `1d104e0` | `1ac4684` | rain | snow |
| [v0.9.1-24446b2c](https://github.com/suprepupre/64-Releases/releases/tag/v0.9.1-24446b2c) | `114134eeb91c` | `0xd53464b0` | `1d13530` | `1ac6684` | snow | sand |
| [v0.9.1-3c0203c5](https://github.com/suprepupre/64-Releases/releases/tag/v0.9.1-3c0203c5) | `9fe9c8d3be93` | `0x38848066` | `1d1d160` | `1ad0224` | sand | rain |
| [v0.9.1-661b2f4c](https://github.com/suprepupre/64-Releases/releases/tag/v0.9.1-661b2f4c) | `1ec1e5da45d7` | `0x834161d4` | `1d202e0` | `1ad3324` | sand | snow |
| Installed EXE copy | `da1acf00a296` | `0x6b0dd6ba` | `1e4f510` | `1c0d764` | rain | snow |
| Local control | `2eb985873a2b` | `0x6b0da3a4` | `14a52a0` | `11dcbd4` | snow | rain |
| Local control | `c93f8bbf32ef` | `0x6b05ba65` | `1b6a740` | `1926bcc` | snow | rain |
| Local control | `d2d45cdac982` | `0x6b089622` | `1bf2db0` | `19af12c` | rain | snow |
| Local control | `eb9e7cc49e74` | `0x6af49265` | `16a2890` | `14dfd24` | rain | snow |
| Local control | `2f1861f65f9f` | `0x6b09eaca` | `14a82a0` | `11dfbd4` | rain | sand |

The two controls with a camera field at `0x8000` (`2eb985873a2b` and `2f1861f65f9f`)
ran with a clean enGB data set. The former had timed out before login with
the modified data set and reported a GlueXML warning. Retesting with clean
data succeeded. The public releases all ran against the modified data set.

## Verification

Run the offline check from the repository root on Windows. The EXE arguments
are optional. Without them the test runs the synthetic cases.

```powershell
python tests/test_x64_client_signatures.py path/to/first/WowClient64.exe path/to/second/WowClient64.exe
```

The test maps each client as a resource and uses the same C++ resolvers as the
proxy. It corrupts individual reads in private buffers and checks isolation of
the weather, scene matrix, shadow, distance, liquid and ship results. It also
moves weather fields and CVar cache fields in synthetic fixtures. An independent
Capstone pass located the common CVar registration function by its two names
and decoded the handlers and stores. All six addresses for native shadows and
far clip agreed with the proxy on all eleven builds. The catalog generator
`scripts/find_client_build_fields.py` has separate Vulkan checks.

The private gameplay runs used the loopback benchmark, enGB, 1280 × 720, SDR,
`-d3d9` and a separate stage per run. Twenty-eight runs used the selected EXE, the verified
renderer and matching assets without `northlight-client-builds.json`. DXVK 3.2
used the regular x64 DLL. System D3D9 used the same sources built with
`--x64 --offscreen` for the hidden HAL host. The regular DLL was also tested
on a system D3D9 device with Present and Reset.

The Ratchet pan ran with weather memory, world shadows, GI and diagnostics
enabled and a requested native far clip of 1,500 yards. Each result had to
show all of the following in the renderer log.

- A validated map and camera, terrain agreement, a changing normalized view
  direction and a changing normalized sun direction. The 22 matrix runs logged
  41 or 42 distinct camera directions each.
- Active GI solutions, enabled ambient occlusion, a valid sky clock and
  replacement sun artwork. The PE32 texture identity check is specific to x86.
- The requested weather kind and intensity 0.800 with zero particle draws,
  followed by a full blend. The fixture sends storm intensity 0.85.
- A readable, verified shadow provider with runtime quality 0, configured
  quality 5, no pending change and ownership by Northlight. Shadow phases
  had to submit draws.
- A horizon projection near 1,500 yards, Tideglass input mask `0x6f` and
  a shaded water surface.
- The expected EXE, DLL and bundle digests, the correct active backend,
  successful gameplay and no renderer or world disable message.

## Package and component checks

Four unrelated or wrong-architecture images were also tested under the name
`WowClient64.exe`. The offline check rejected them and returned no weather,
shadow, distance or water fields.

The x64 ZIP was checked with the packaged installer. All payload files passed
the native, DXVK 3.2 and DXVK 2.7.1 checks. Client preflight accepted copies
of all eleven EXEs in separate x64 folders with enGB archive name fixtures.
A folder containing both client architectures and the existing x86 proxy
was refused as expected. Keep x86 and x64 installations separate. This was
a preflight check, with no installation or cache generation.

Separate x64 GPU fixtures ran against system D3D9 and both packaged DXVK
versions. These checks cover the shadow rendering paths after client discovery.

- The terrain check recognized 392 shadow consumers and left the two
  non-sampling generators unchanged.
- All 8,640 alpha coverage cases matched the native reference and restored
  device state. Local light receivers passed 5,832 cases across three modes.
- On a cached world scene, point shadow visibility matched 1,704 reference
  faces and 6,816 recovery faces per backend.

The initial package SHA-256 was
`864d57dc2282309b2008e46e7fb5294f94be45ae48ac22cd8a81d2880d05e54e`.

## Additional scenes and limits

- The harbour shaded water in rain, the underwater camera rendered a submerged
  view, and the lava scene reported a magma surface.
- With a stationary type 11 ferry in the harbour on `3c0203c5`, both backends
  found display 7446. Tideglass reported the supplied position
  `(-965, -3802, 0)` and 52 model draws for its reflection. The empty harbour
  had no transport model draws. This check covers a stationary object and
  leaves wake behaviour on a moving route untested.
- The regular proxy also passed on the Quality preset without per-effect or
  far-clip overrides. A separate check used the Windows x64 package payload,
  including its usual catalog, on DXVK 3.2 and DXVK 2.7.1.
- The native far-clip check covers clients whose setter already supports the
  10,000-yard limit. The x64 proxy leaves an unrecognized clamp unchanged.

These were local gameplay and renderer checks. They do not establish online
server compatibility, HDR behaviour, performance or support for future builds.
All launched clients were disposable copies. The harness closed only their
processes and left the installed game and settings unchanged.

Renderer source identity for the initial signature checks was
`0a49cd8f059e343a1200c5804290e5b94fa87210323eab768978e4445991986a`.
The regular DLL and matching resource bundle had SHA-256 prefixes
`b0987eef3900199a` and `fea88ed699d14dee`.

## Profile and startup checks

A review of 58 repeatable failures found two profile bugs in the D3D9 x64 build.
Both reproduced on the unchanged revision `67a2c5a4`. The two fixes are in
shared settings and file-loading code.

- Windows now converts the UTF-8 celestial profile path before opening the file.
  A non-ASCII path could previously select neutral lighting without stopping the game.
- The factory profile generator now reads the shipped sky, regional shadow and
  both water profiles. The old reset changed 17 of 254 explicit sky values across
  12 zones. For example, the moon disc gain for Tanaris changed from 0.95 to 1.19.
  The new regression test removes the shipped overrides in memory and checks
  that factory reset restores each value.

The profile build (`c4a63468c6e929d9`) passed all 32 gameplay cases again.
Each run checked the actual profile counts (30 sky zones and 20 shadow zones)
and the SHA-256 of all four INIs. The 22 moving-camera runs recorded 40 to 42
directions each.
The two ferry runs recorded 52 reflection draws apiece.

A separate test found that the Windows C runtime could drop startup log lines
containing wide paths. The proxy now converts those paths to UTF-8 before logging.
It preserves the installer marker and leaves the process locale unchanged.

Three sessions with `661b2f4c` and DXVK 3.2 used a folder with Cyrillic letters.
Only `d3d9.dll` changed among 32 runtime files. All three reached the world and
completed the local benchmark. The first two failed the backend log check.

| Build | Sky zones | Shadow zones | Expected startup messages | Benchmark |
| --- | ---: | ---: | ---: | --- |
| Initial signatures | 0 | 20 | 0 of 5 | Failed |
| Profile fixes | 30 | 20 | 0 of 5 | Failed |
| Profile and log fixes | 30 | 20 | 5 of 5 | Passed |

In another folder with characters outside the system code page, the profile
fix restored all 30 sky zones at startup. The client never connected to the
local server there, even when running DXVK without Northlight. The same EXE
and DXVK reached the world in an ASCII folder. Full gameplay in arbitrary
Unicode folders remains unverified.

## Failure analysis

All 58 original failures also occurred on revision `67a2c5a4`. The two profile
issues above affected the running renderer. The separate log issue was found
during follow-up testing.

| Primary cause of the original failure | Tests |
| --- | ---: |
| Profile loading or factory reset | 2 |
| Checks tied to older source text or function boundaries | 21 |
| Incomplete mocks, mismatched APIs or fixtures from different revisions | 15 |
| Outdated lighting inputs, shader selection or preset expectations | 9 |
| Old state, data format or baseline assumptions | 6 |
| Experimental common shadow cascades outside the shipping path | 2 |
| Vulkan validation environment or image comparison | 2 |
| Missing native aurora capture | 1 |

A control with a repaired fixture helps explain a failure. It does not turn the
original test into a pass. No production shader tolerances or golden images
were adjusted. The prototype cascade difference, Vulkan comparison and missing
aurora capture remain separate from the D3D9 x64 compatibility result.

## Updated local package

The profile and logging build supersedes the package above. Its source identity is
`d8e59a3f69ca88dcccf28845a964b878cba6b71d978ed3f0caf8e71e3426cb69`.
The regular DLL and its resource bundle have SHA-256 prefixes
`cf72a3cb669490d5` and `fea88ed699d14dee`. The Windows x64 ZIP has SHA-256
`a6a4bc62f74f81e0638e5c4de58d2816f4046a9736a7cb83b4ba15e63e66c016`.

The updated package passed verification of all 15 payload files, installer
preflight on the eleven EXE copies and device tests with the packaged DLL.
The latter covered system D3D9, direct mode, both packaged DXVK versions
and the DXVK engine workaround. Valid, missing and damaged resource bundles
and a non-ASCII path were exercised in each mode.
