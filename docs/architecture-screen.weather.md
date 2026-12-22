The stock x64 D3D9, D3D11 and Vulkan integrations share the weather object
reader in [weather_x64.h](../src/world/weather_x64.h). The layout resolver
checks two references to the same global, the precipitation fields and the
storm intensity conversion. An unknown layout or inconsistent sample leaves
native draw detection in charge. A verified clear sample overrides stale draws.
D3D9 records these reads with the camera and sky for command stream playback.
D3D11 samples once with the world scene. The Vulkan layer uses the sample for
the lens only, keeping its separate recording checks for terrain and clouds.
The source-linked client supplies precipitation directly from the engine.

[Weather motion](../src/sky/weather_motion.h) projects consecutive camera
poses into screen heights per second for rain, snow and sand. Rotation moves
the image opposite the turn. Translation uses an eight-yard reference plane,
including radial motion on forward travel. Camera cuts, invalid views and
long gaps restart the history. `WeatherCameraMotion=0` leaves wind and
ordinary settling active.

Loose crystals, running drops and grit follow the projected velocity with
drag. Pinned drops flex around their contact point. Dried trails, edge frost
and the deposited dust pattern stay on the glass. The airborne veil follows
both wind and camera displacement. The [lens frame](../src/sky/weather_lens_frame.h)
defines the particle attributes and the two shader constant rows shared by
D3D9, D3D11 and both Vulkan hosts.