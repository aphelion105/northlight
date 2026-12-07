# Blob shadow decal filter: known limits (task 7.1)

Code: `src/vklayer/blob_shadow.h`, `src/vklayer/blob_shadow.inl`, hooks in `src/vklayer/vk_layer_northlight.cpp`.
Verified in the client: hide (`BlobShadows=0`, strength 0) and fade (strength 25). GPU fixture covers both detection paths.

## Detection

- **Indirect draws, decal only in a per-draw record.** Counted (`decals=`), not split per command; the layer cannot hide one command of an indirect call. A decal bound through set 0 acts on the whole call.
- **Set-0 decals need a modulate-blend pipeline.** Set 0 is shared by many draws; matching on "set holds the decal" alone hid every object. A decal drawn on a non-modulate pipeline from set 0 is not filtered. Not covered by a test.
- **Push descriptors and descriptor-update templates.** Template updates are tracked; the other push variants are only counted (`pushother=`). A decal reaching a draw only that way is missed.
- **Decal recognition.** Judged from the upload recorded on the host: BC1/2/3, RGBA8 and BGRA8, 32x32 level 0, compared with the reference in `shadow_blob_model.h`. Other formats or a decal re-uploaded elsewhere are not recognised.
- **Filter state timing.** Set while the world pass records, after secondaries, so the first frame is unfiltered.

## Fade

- **Strength is fixed at pipeline creation.** The faint fragment variant is built with the strength at that time; changing `BlobShadowStrength` needs a client restart.
- **Faint on indirect calls** binds the faint pipeline for the whole call.
- **Refused shaders are hidden, not faded.** A modulate pipeline whose fragment output is written through an access chain (log: `faint unavailable ... reason=access-chain`), or is not a single vec4 float at location 0, gets no faint variant. At strength 1..99 its decal draws are hidden instead. Likely cause of occasional `hidden>0` in fade windows.
- **No `spirv-val` run** on the faded fragment.

## Tests

- GPU fixture has no terrain shadow pass; the terrain-shadow condition is forced by `NORTHLIGHT_TEST_BLOB_TERRAIN_SHADOW` (fixture build only).
- No `ShadowProvider=0` GPU variant yet (AC-9, AC-10 stay unticked until it and the in-client check are done).
- Fail-first was not seen for the set-0 inline detection, nor for a non-modulate set-0 case.
