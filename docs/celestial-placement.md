# Celestial placement and size

Open **World & weather → Sun & moon → Sky style** in the Northlight settings.
The options are **Default** and **Forever**. They correspond to
`[Quality] CelestialStyle=0` and `CelestialStyle=1` in `northlight-quality.ini`.
Default uses the client's sky palette, visible billboard positions and animated sizes.
Forever reads regional sky and daylight colors from `forever-atmosphere.bin` on
Azeroth and Kalimdor. In Outland and Northrend it approximates the sky gradient
from the local biome, game time and weather using the installed regional fog
cache. The expansions keep the client's light budget. Uncovered regions use the
client's palette.
Both styles can be previewed live with **Enhanced sun, moon & sky** enabled.
Standalone AMD64 D3D9 clients that provide only the world clock use the native
orbit in both styles. With a valid world view and sky capture, the renderer
recognizes the stock sun and moon billboard textures and draws the regional disc
tint, disc brightness and glow settings through the world depth and cloud masks.
Unrecognized textures retain their native draws.
On standalone AMD64 Direct3D 9 clients that provide only a world clock, both
styles use the native orbit. **Forever** still applies its regional sky palette.

Forever also uses the locally recovered daily orbit and enlargement tables, with
Northlight's solar calibration and the client's unreduced lunar base:

| Body | Base angular radius | Imported enlargement |
|---|---|---|
| Sun | `atan(0.506736 / 24)` | 1–2 × linear size |
| Moon | `atan(1.75 / 24)` | 1–1.5 × linear size |

Native skybox foreground layers with alpha can attenuate sunlight and moonlight.
The renderer samples their transmission across each projected disc independently
of terrain and geometry depth. The result scales direct illumination and each
source's bounce. `SkyCloudCoverage` controls the procedural cloud layer for both
sources. Its transmission is evaluated at each GI probe. Older profiles with
`MoonCloudCoverage` continue to load. Diffuse sky irradiance remains driven by the environment. A recent
sample is held for 1.5 seconds when the disc leaves the view or the capture
is unavailable. Opaque background art provides no cloud transmission data.

**Sun & moon → Show procedural sky clouds** draws the procedural layer in the
D3D9 sky. It is off by default. Native skybox clouds and light attenuation from
both cloud layers remain active with the checkbox off.

The original lunar calibration multiplied the base by `0.46176318`, making
the disc about half as wide. Forever placement now omits that historical
reduction. Native base-size and animated-size fields do not multiply it again.
The earlier orbit's horizon constants and Outland planet scale remain separate.

The absolute diameter is a Northlight artistic choice, not a recovered Forever
constant. The provenance and limitations of
the imported orbit/scale tables are recorded in the
[import investigation](../renderer/docs/expansion-atmosphere-and-celestial-20261112.md).
Discs, halos, lighting and fog use the same resolved size and position. HDR
lunar surface radiance uses a linear gain of 8 instead of 2 before atmospheric
extinction, retaining texture contrast and energy above the bloom threshold.
The early, late and native-sky residual paths share this gain. World lighting,
fog intensity and global exposure are independent.

`test_expansion_atmosphere.py` checks both trajectories and discs across Azeroth,
Kalimdor and Northrend at every minute with a shared appearance profile. It also
checks both body sizes at four time keys with nine
different combinations of native size/base size, repeated resolution without
compounding, and preservation of Default mode. Existing native celestial and
orbit tests cover the unchanged default and the shared horizon calculations.

## Expansion celestial bodies

Northrend shares Azeroth and Kalimdor's Forever sun and moon orbits, angular
radii, daily size curves and disc renderer. All three maps load the same
`world-cache/celestial/sun.fct` and `moon.fct`. Local appearance profiles can tint
the discs and change their gain. Clouds, weather and skybox artwork affect their
visibility. Early sky drawing and late world/light resolution receive the current map.
In Vulkan the late discs for a fully covering skybox use the pixel scissor
recorded by the main sky draw, including the active portal bounds. World
depth still masks silhouettes inside that rectangle.
The native client reads the same reviewed material roles as the D3D9 proxy
using the texture path and triangle count. After the main sky submits the
authored death-sky bowl, the Vulkan compositor keeps the game's own discs
and glare for that frame.

Outland (`Expansion01`) uses the native solar trajectory, size and opacity in
both modes. A full skybox or a skipped native solar draw keeps the solar disc
and halo hidden. The ordinary lunar disc and halo stay hidden. Authored planet
meshes retain their textures, positions, rotation, rings and native material
emission.

In **Forever**, reviewed planet meshes scale by `0.46176318` about their original
centers, reusing Northlight's existing lunar linear-size calibration. Both ring
halves scale about their parent planet's center. These are extrapolated Outland
sizes, not recovered Forever continent data. Planets do not follow the lunar
orbit or lunar size animation. **Default** submits the original planet geometry.

The material catalog records exact planet input geometry from all available
LightSkybox models/skins. Runtime accepts only matching 4/8-vertex indexed meshes
in the main Outland sky band, with a single stream and shared bone weights. It
copies at most eight vertices and twelve indices, changes position only, and
uses the same submission for the native, transmission and HDR passes. Unknown
geometry/read failures keep the original draw. The client's buffers/assets are
never modified; UP submission restores stream 0 and the index binding.

The source-linked client applies the same scale in Vulkan, D3D9 and D3D9Ex.
Its skybox draw recognizes the reviewed unlit sections whose vertices share
one bone. It temporarily composes the model-space scale into that bone's
vertex constants, then restores the original rows. All three backends reuse
the resident vertex and index buffers for the planet, ring and neighboring
sky draws.

Checks: `test_sky_planets.py` covers catalog geometry, ring anchors, unchanged
attributes and map/style transitions; `test_sky_planets_gpu.py` compares actual
production submissions with independently scaled references and verifies native
bindings/buffer contents. `test_sky_material_catalog.py` rebuilds the catalog
against the configured client.

Native emission audit: the six reviewed planetary skybox models contain zero
M2 light records. Their planet materials are unlit (flag bit 1), usually alpha
blended; Netherstorm's ring uses additive blend mode 4. Scaling retains those
materials, shader constants and blend modes, including HDR emission. It changes
neither native light records nor environmental lighting data. The GPU oracle
also checks additive blending and radiance above 1 on a float target.
