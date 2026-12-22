# Vulkan depth-state consumer audit

The game pipeline remains the identity for draw classification, shader hashes, weather, menu geometry, and light probes. An effect copy is a separate Vulkan pipeline with the draw's depth and stencil values fixed at creation. Keep the two handles separate when recording a draw for an effect.

| Consumer | Registration and lookup | When an effect copy or variant is unavailable |
| --- | --- | --- |
| Equipment fog sources | Keep the shader identity on the game pipeline. Evaluate the depth-tested, depth-writing requirement and opaque equipment classification on the effect copy in `fogSources`. | Omit the equipment fog source for that draw. |
| Water scene replay | Use the fixed copy in `waterReplayPipelines`. Preserve the original draw and journal its replay state even if a copy is missing. | Forward the complete original secondary command buffer if the split cannot replay every draw. |
| Effect, actor, name and liquid surface masks | Keep draw class on the game handle. Use `createMaskVariant` and `createNameMaskVariant` on the effect copy. Recreate the filtered actor shader used to retain material coverage. | Leave the draw out of the affected mask. |
| Actor directional shadows | Use the copy's effective depth test, write, compare and stencil values in `actorShadowPipeline`, with the original model shader classification and derived shadow shader. | Omit that caster. |
| Receiver marks | Build the stencil-mark variant against the copy in `receivermarks::pipeline`. Keep the original draw identity for selecting eligible receivers. | Skip the mark. |
| Sky textures | Keep topology and blend classification on the original in `skyPipeline`. Create sky replay variants on the copy when its effective depth write state allows them. | Keep the native sky draw and skip its replay. |
| Aurora | Register `auroraPipeline` from the copy where it requires a depth-writing model source. | Omit that source from the aurora geometry capture. |
| Blob decals | `blobPipeline` recognizes modulation from the game pipeline's blend and shader state. Keep its live replacement bound to the game identity and preserve the dynamic declarations. Restore the actual game pipeline after the replacement. | Continue the game draw with its original pipeline. |
| Spell fog | Use the copy in `spellConsumerPipeline` and `spellConsumerAudit` to check depth testing, write and compare along with stencil and blend. | Skip layer fog for the draw and preserve ordinary rendering. |
| Terrain weather, material relief and game shadows | Use fixed depth for the inline `terrainAutoPipeline` variant and its weather admission trace. Keep the terrain-shadow game replacement and material-relief shader substitution on the game pipeline, preserving its dynamic declarations. A terrain copy gets its own no-shadow replacement for the water split. | Skip the inline weather variant or retain the original game pipeline when a replacement is unavailable. |
| Light probes | Keep `lightprobe::pipeline` on the game pipeline. Its admission uses shader hashes, blend and vertex input. | Continue depth-independent probe capture. |
| Rain blend | The creation-time rewrite changes the game pipeline itself and preserves its dynamic declarations. It requires depth testing with writes disabled where those values are fixed. For dynamic values, the rain vertex shader and blend identify the draw. | Preserve the game's blend. |

Effect copies and their variants are registered on first use. Each draw resolves its copy when it is recorded and hands it to the consumers above. The game's pipeline and dynamic state are restored after inline effects.
