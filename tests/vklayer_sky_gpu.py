"""Offscreen Vulkan GPU checks for the Sky, haze, celestial and colour parity slice."""
from shutil import copy2
import struct


def _write_forever_atmosphere(path, sun_rgb, ambient_rgb=(0.25, 0.35, 0.70), sky_rgb=None):
    """Write a minimal valid v2 forever-atmosphere.bin covering Kalimdor (map 1)."""
    header = struct.pack('<6I', 0x3141464E, 2, 1, 1, 0, 0)
    light = struct.pack('<2I5f8I', 1, 1, 0.0, 0.0, 0.0, 0.0, 0.0, 1, 0, 0, 0, 0, 0, 0, 0)
    key = struct.pack('<4I6f', 1, 1440, 1, 0, 0.8, 0.75, 0.65, *ambient_rgb) + b'\x00' * (160 * 3)
    bands = b''.join(struct.pack('<3f', *sky_rgb) for _ in range(6)) if sky_rgb else b'\x00' * (6 * 12)
    sky = bands + struct.pack('<3f', *sun_rgb) + b'\x00' * 12
    path.write_bytes(header + light + key + sky)


def _fnv1a64(data):
    h = 14695981039346656037
    for b in data:
        h = ((h ^ b) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def check_sky_gpu(out, fixture_dir, run, width, height, sky_rows):
    sky_layer = out / 'sky-parity' / 'northlight'
    sky_layer.mkdir(parents=True, exist_ok=True)
    for name in ('northlight.vulkan.dll', 'northlight.vulkan.manifest.json'):
        copy2(fixture_dir / name, sky_layer / name)
    sky_root = sky_layer.parent
    profiles_ini = sky_root / 'celestial-profiles.ini'
    forever_bin = sky_root / 'forever-atmosphere.bin'
    forever_bin.unlink(missing_ok=True)

    # Step 3a: sun_horizon_haze (day) and moon_horizon_haze (night) scale Horizon Haze optical depth.
    def sky_haze(ini_text, pose='haze-solar', haze=50, **options):
        profiles_ini.write_text(ini_text, encoding='ascii')
        return run(3, directory=sky_layer, haze_scene=pose, ao_strength=0, haze=haze, worldfog=0,
                   celestialstyle=options.pop('celestialstyle', 0), **options)

    sample_y, sample_x = height - 10, width // 2
    low_sun, _ = sky_haze('[default]\nsun_horizon_haze = 0.25\n', pose='level', day_fraction='0.5')
    high_sun, _ = sky_haze('[default]\nsun_horizon_haze = 2.0\n', pose='level', day_fraction='0.5')
    assert high_sun[sample_y][sample_x][2] < low_sun[sample_y][sample_x][2] - 10, (
        low_sun[sample_y][sample_x], high_sun[sample_y][sample_x])

    low_moon, _ = sky_haze('[default]\nmoon_horizon_haze = 0.25\n', pose='level', day_fraction='0.0')
    high_moon, _ = sky_haze('[default]\nmoon_horizon_haze = 2.0\n', pose='level', day_fraction='0.0')
    assert high_moon[sample_y][sample_x][2] < low_moon[sample_y][sample_x][2] - 10, (
        low_moon[sample_y][sample_x], high_moon[sample_y][sample_x])

    # Step 3b: HorizonHaze lift colour shifts with Forever sky sun hue (sky.hazeLift).
    _write_forever_atmosphere(forever_bin, sun_rgb=(0.05, 1.0, 0.05))
    green_lift, _ = sky_haze('[default]\n', pose='haze-solar', haze=100, celestialstyle=1, celestialeffects=1)
    _write_forever_atmosphere(forever_bin, sun_rgb=(1.0, 0.05, 0.05))
    red_lift, _ = sky_haze('[default]\n', pose='haze-solar', haze=100, celestialstyle=1, celestialeffects=1)
    forever_bin.unlink(missing_ok=True)
    # BGRA: index 1 is green, index 2 is red; sunward right edge receives the solar lift lobe.
    sunward_x = width - 8
    assert green_lift[sample_y][sunward_x][1] > red_lift[sample_y][sunward_x][1] + 2, (
        green_lift[sample_y][sunward_x], red_lift[sample_y][sunward_x])
    assert red_lift[sample_y][sunward_x][2] > green_lift[sample_y][sunward_x][2], (
        green_lift[sample_y][sunward_x], red_lift[sample_y][sunward_x])

    # Step 3c: NightBrightness uses the Forever schedule while keeping water and transparent effects masked.
    # At day_fraction=0.835, native sun is above +4 deg (NightBrightness off) while Forever sun is below 0 deg (on).
    # CelestialStyle=Forever requires CelestialEffects=1 (NorthlightQuality::foreverCelestial).
    profiles_ini.write_text('[default]\n', encoding='ascii')
    night_base, _ = run(3, directory=sky_layer, haze_scene='night-midnight', day_fraction='0.835', ao_strength=0, haze=0,
                        worldfog=0, night_brightness=0, celestialeffects=1, celestialstyle=1)
    night_native_base, _ = run(3, directory=sky_layer, haze_scene='night-midnight', day_fraction='0.835', ao_strength=0, haze=0,
                               worldfog=0, night_brightness=0, celestialeffects=1, celestialstyle=0)
    night_native, native_log = run(3, directory=sky_layer, haze_scene='night-midnight', day_fraction='0.835', ao_strength=0, haze=0,
                                   worldfog=0, night_brightness=100, celestialeffects=1, celestialstyle=0)
    night_forever, forever_log = run(3, directory=sky_layer, haze_scene='night-midnight', day_fraction='0.835', ao_strength=0, haze=0,
                                     worldfog=0, night_brightness=100, celestialeffects=1, celestialstyle=1)
    assert 'NIGHTBRIGHTNESS active' not in native_log and night_native == night_native_base
    assert 'NIGHTBRIGHTNESS active' in forever_log
    assert night_forever[90][130][2] > night_base[90][130][2]
    assert night_forever[10] == night_base[10], 'Forever NightBrightness changed the sky'
    assert all(a[3] == b[3] == 96 for row, other in zip(night_forever, night_base) for a, b in zip(row, other))

    masked_off, _ = run(3, directory=sky_layer, haze_scene='night-midnight', day_fraction='0.835', quads=True, ao_strength=0,
                        haze=0, worldfog=0, night_brightness=0, celestialeffects=1, celestialstyle=1)
    masked_on, masked_log = run(3, directory=sky_layer, haze_scene='night-midnight', day_fraction='0.835', quads=True, ao_strength=0,
                                haze=0, worldfog=0, night_brightness=100, celestialeffects=1, celestialstyle=1)
    assert 'NIGHTBRIGHTNESS active' in masked_log
    for x in (width // 8, 7 * width // 8):
        assert masked_on[sample_y][x] == masked_off[sample_y][x], f'Forever NightBrightness changed masked pixel at x={x}'

    # Step 3d: WorldLighting/WorldGI c18.w adds twilight fill and rain ambient lift into composited lighting.
    # Reuse fixture_dir's Kalimdor world-cache with local-probe-gi so probes are resident and faded in;
    # keep CelestialEffects=0 so probeDirectScale is identical across noon and twilight.
    lighting_opts = dict(directory=fixture_dir, haze_scene='local-probe-gi', ao_strength=0, haze=0, worldfog=0,
                         static_shadows=0, catalogue_lamps=0, probe_gi=1,
                         celestialeffects=0, celestialstyle=0, rainfog=2)
    noon_dry, _ = run(3, day_fraction='0.5', **lighting_opts)
    twilight_dry, _ = run(3, day_fraction='0.88', **lighting_opts)
    noon_rain, _ = run(3, day_fraction='0.5', rain=1, **lighting_opts)
    assert twilight_dry[90][130][1] > noon_dry[90][130][1] + 3, (noon_dry[90][130], twilight_dry[90][130])
    assert noon_rain[90][130][1] > noon_dry[90][130][1] + 10, (noon_dry[90][130], noon_rain[90][130])
    print('Sky parity GPU (Step 3): Horizon Haze profile/lift, Forever NightBrightness masking, and c18.w twilight/rain fill verified')

    # Step 4: 2D cloud shadows in WorldLighting via SurfaceMoonCloudAtlas, bit-identical at coverage=0,
    # and 3D volumetric clouds kept as default when stock cloud bands are readable.
    cloud_light_opts = dict(directory=fixture_dir, haze_scene='static-sun', ao_strength=0, haze=0, worldfog=0,
                            static_shadows=0, catalogue_lamps=1, probe_gi=0,
                            celestialeffects=0, celestialstyle=0, rainfog=0)
    unclouded, _ = run(3, day_fraction='0.5', skyclouds=0, skycloudcoverage=0, **cloud_light_opts)
    zero_cov, _ = run(3, day_fraction='0.5', skyclouds=1, skycloudcoverage=0, **cloud_light_opts)
    assert zero_cov == unclouded, 'SkyCloudCoverage=0 changed WorldLighting output'
    clouded, _ = run(3, day_fraction='0.5', skyclouds=1, skycloudcoverage=100, **cloud_light_opts)
    terrain_unclouded = sum(unclouded[y][x][1] for y in range(sky_rows + 8, height - 4) for x in range(8, width - 8))
    terrain_clouded = sum(clouded[y][x][1] for y in range(sky_rows + 8, height - 4) for x in range(8, width - 8))
    assert terrain_clouded < terrain_unclouded - 500, (terrain_unclouded, terrain_clouded)
    _, default_vol_log = run(3, directory=fixture_dir, haze_scene='sky-clouds', ao_strength=0, haze=0, worldfog=0,
                             skyclouds=1, skycloudcoverage=50, skycloudvolume=1)
    assert 'SKYCLOUDS volumetric active' in default_vol_log
    print('Sky parity GPU (Step 4): WorldLighting 2D cloud shadows and 3D volumetric sky clouds verified')

    # Step 5: Moon directional shadows, dual-source WorldLighting, shadow_contrast, rain softening, and twilight overlap.
    def terrain_luma(img):
        return sum(img[y][x][0] + img[y][x][1] + img[y][x][2]
                   for y in range(sky_rows + 8, height - 4) for x in range(8, width - 8))

    # 5a: Nighttime moon shadows (day_fraction=0.05 -> moon active, sun inactive) darken occluded terrain.
    moon_opts = dict(directory=fixture_dir, haze_scene='static-sun', ao_strength=0, haze=0, worldfog=0,
                     catalogue_lamps=1, probe_gi=0, celestialeffects=1, celestialstyle=0, day_fraction='0.05')
    moon_unshadowed, moon_unsh_log = run(3, static_shadows=0, **moon_opts)
    moon_shadowed, moon_sh_log = run(3, static_shadows=125, **moon_opts)
    assert 'WORLDLIGHTING entry=WorldLightingSoft sun=0 moon=1 sources=1' in moon_sh_log, moon_sh_log[-1200:]
    assert terrain_luma(moon_shadowed) < terrain_luma(moon_unshadowed) - 1000, (
        terrain_luma(moon_unshadowed), terrain_luma(moon_shadowed))

    # 5b: Per-zone shadow_contrast deepens directional shadows, and rain softens shadow contrast.
    # Use settings_root=sky_root so celestial-profiles.ini is read while reusing fixture_dir's static shadow world-cache.
    day_shadow_opts = dict(directory=fixture_dir, settings_root=sky_root, haze_scene='static-sun',
                           ao_strength=0, haze=0, worldfog=0, catalogue_lamps=1, probe_gi=0,
                           celestialeffects=1, celestialstyle=0, day_fraction='0.5', static_shadows=60)
    profiles_ini.write_text('[default]\nshadow_contrast = 0.0\n', encoding='ascii')
    low_contrast, _ = run(3, **day_shadow_opts)
    profiles_ini.write_text('[default]\nshadow_contrast = 1.0\n', encoding='ascii')
    high_contrast, _ = run(3, **day_shadow_opts)
    assert terrain_luma(high_contrast) < terrain_luma(low_contrast) - 200, (
        terrain_luma(low_contrast), terrain_luma(high_contrast))
    profiles_ini.write_text('[default]\nshadow_contrast = 0.0\n', encoding='ascii')
    # The storm attenuates sunlight even before the first sky readback.
    # Hold the storm fixed while varying only the rain shadow softening.
    rain_normal, _ = run(3, rain=1, rainfog=1, **day_shadow_opts)
    rain_softened, _ = run(3, rain=1, rainfog=2, **day_shadow_opts)
    assert terrain_luma(rain_softened) < terrain_luma(low_contrast) - 500, (
        terrain_luma(low_contrast), terrain_luma(rain_softened))
    assert terrain_luma(rain_softened) > terrain_luma(rain_normal) + 500, (
        terrain_luma(rain_normal), terrain_luma(rain_softened))

    # 5c: Twilight overlap runs 2 sources (sun + moon) using VK_ATTACHMENT_UNUSED on baseline so baseline is never doubled.
    twilight_opts = dict(directory=fixture_dir, haze_scene='static-sun', ao_strength=0, haze=0, worldfog=0,
                         catalogue_lamps=1, probe_gi=0, celestialeffects=1, celestialstyle=0,
                         day_fraction='0.5', static_shadows=125)
    single_day, _ = run(3, **twilight_opts)
    twilight_dual, twilight_log = run(3, sky_twilight_overlap=1, **twilight_opts)
    assert 'WORLDLIGHTING entry=WorldLightingSoft sun=1 moon=1 sources=2' in twilight_log, twilight_log[-1200:]
    # Composited terrain brightness stays within reasonable bounds (not blown out by a doubled baseline).
    assert abs(terrain_luma(twilight_dual) - terrain_luma(single_day)) < terrain_luma(single_day) * 0.5, (
        terrain_luma(single_day), terrain_luma(twilight_dual))
    print('Sky parity GPU (Step 5): Moon shadows, shadow_contrast, rain softening, and dual-source twilight verified')

    # Step 6: Sky-band texture classification, 1-frame warm-up billboard suppression, occlusion-query preservation,
    # Forever sky dome replacement (CelestialSkyPS), and skyLayers cloud transmission capture + readback.
    profiles_ini.write_text('[default]\n', encoding='ascii')
    _write_forever_atmosphere(forever_bin, sun_rgb=(1.0, 0.9, 0.7), sky_rgb=(0.10, 0.80, 0.20))

    # 6a: Forever sky dome replacement & skyLayers cloud transmission attenuation.
    # Left sky (x=40, y=16) has clear background (transmission=1.0 -> replaced by green Forever sky);
    # Right sky (x=width-40, y=16) has alpha=0.5 foreground cloud (transmission=0.5 -> blended with cloud).
    dome_opts = dict(directory=sky_layer, haze_scene='level', day_fraction='0.5', ao_strength=0, haze=0,
                     worldfog=0, celestialeffects=1, sky_band='dome,cloud', extra_frames=1)
    default_sky, default_log = run(3, celestialstyle=0, **dome_opts)
    forever_sky, forever_log = run(3, celestialstyle=1, **dome_opts)
    assert 'SKYDOME forever active' not in default_log
    assert 'SKYDOME forever active' in forever_log, forever_log[-1200:]
    # BGRA: green channel is index 1, blue is index 0, red is index 2.
    left_default = default_sky[16][40]
    left_forever = forever_sky[16][40]
    right_forever = forever_sky[16][width - 40]
    assert left_forever[1] > left_default[1] + 80, (left_default, left_forever)
    # Cloud-covered right half has lower pure-Forever green dominance and higher red/blue cloud contribution than clear left half.
    assert right_forever[2] > left_forever[2] + 40, (left_forever, right_forever)

    # 6b: 1-frame warm-up stock billboard suppression vs occlusion-query preservation.
    # The fixture uploads a 4x4 BGRA texture with bytes (k*13+7)&0xff; tag it as a sun billboard via NORTHLIGHT_TEST_SUN_HASH.
    sun_hash = f'{_fnv1a64(bytes((k * 13 + 7) & 0xFF for k in range(64))):x}'
    # Billboard quad sits at x in [-0.6, -0.2] -> pixel x ~ 76, y in [-0.95, -0.6] -> pixel y ~ 20 (bright yellow: B=0, G=255, R=255).
    bill_x, bill_y = int(width * 0.30), int(height * 0.12)
    bill_opts = dict(directory=sky_layer, haze_scene='level', day_fraction='0.5', ao_strength=0, haze=0,
                     worldfog=0, celestialeffects=1, celestialstyle=0, sun_hash=sun_hash)
    frame1_bill, frame1_log = run(3, sky_band='billboard', **bill_opts)
    frame2_bill, frame2_log = run(3, sky_band='billboard', extra_frames=1, **bill_opts)
    frame2_query, query_log = run(3, sky_band='query', extra_frames=1, **bill_opts)
    # Frame 1 warm-up: billboard is NOT suppressed (bright yellow pixel: high R and G, low B).
    assert 'SKYLAYERS clock artwork replaced index=0' not in frame1_log
    assert frame1_bill[bill_y][bill_x][2] > 200 and frame1_bill[bill_y][bill_x][1] > 200, frame1_bill[bill_y][bill_x]
    # Frame 2 after warm-up: billboard IS suppressed (falls back to blue sky background).
    assert 'SKYLAYERS clock artwork replaced index=0' in frame2_log, frame2_log[-1200:]
    assert frame2_bill[bill_y][bill_x][2] < 100, frame2_bill[bill_y][bill_x]
    # Occlusion-query bracketed draw: NEVER suppressed even on Frame 2!
    assert 'SKYLAYERS clock artwork replaced index=0' not in query_log
    assert frame2_query[bill_y][bill_x][2] > 200 and frame2_query[bill_y][bill_x][1] > 200, frame2_query[bill_y][bill_x]

    # 6c: Async nativeSkyVisibility readback (MoonSkyboxTransmissionPS -> staging buffer -> GetEventStatus).
    import re
    vis_opts = dict(directory=sky_layer, haze_scene='solar-clear', day_fraction='0.5', ao_strength=0, haze=0,
                    worldfog=0, celestialeffects=1, celestialstyle=0, extra_frames=1)
    _, clear_vis_log = run(3, sky_band='dome', **vis_opts)
    _, cloud_vis_log = run(3, sky_band='dome,cloud', **vis_opts)
    clear_m = re.search(r'SKYLAYERS vis body=0 sample=([0-9.]+)', clear_vis_log)
    cloud_m = re.search(r'SKYLAYERS vis body=0 sample=([0-9.]+)', cloud_vis_log)
    assert clear_m and cloud_m, (clear_vis_log[-800:], cloud_vis_log[-800:])
    clear_vis, cloud_vis = float(clear_m.group(1)), float(cloud_m.group(1))
    assert clear_vis >= 0.95 and cloud_vis < clear_vis - 0.10, (clear_vis, cloud_vis)

    forever_bin.unlink(missing_ok=True)
    print(f'Sky parity GPU (Step 6): Forever sky dome, skyLayers cloud transmission, 1-frame billboard suppression, query preservation, and visibility readback ({clear_vis:.2f} -> {cloud_vis:.2f}) verified')

    # Step 7: Mipmapped sun.fct/moon.fct discs, profile-tuned glare, skyLayers cloud occlusion, and post-haze fallback veil.
    cel_dir = sky_root / 'world-cache' / 'celestial'
    cel_dir.mkdir(parents=True, exist_ok=True)
    sun_fct = cel_dir / 'sun.fct'
    moon_fct = cel_dir / 'moon.fct'
    sun_fct.unlink(missing_ok=True)
    moon_fct.unlink(missing_ok=True)

    # 7a: Missing .fct files skip cleanly without crashing.
    profiles_ini.write_text('[default]\n', encoding='ascii')
    miss_off, _ = run(3, directory=sky_layer, haze_scene='solar-clear', ao_strength=0, haze=0, worldfog=0, celestialeffects=0)
    miss_on, miss_log = run(3, directory=sky_layer, haze_scene='solar-clear', ao_strength=0, haze=0, worldfog=0, celestialeffects=1)
    assert miss_on == miss_off and 'CELESTIAL artwork unavailable body=sun' in miss_log, miss_log[-800:]

    # Stage synthetic 32x32 sun.fct and moon.fct.
    disc_rgba = bytes(v for y in range(32) for x in range(32) for v in
                      (240, 240, 240, 255 if (2*x + 1 - 32)**2 + (2*y + 1 - 32)**2 <= 28**2 else 0))
    fct_bytes = struct.pack('<4sIII', b'FCT1', 1, 32, 32) + disc_rgba
    sun_fct.write_bytes(fct_bytes)
    moon_fct.write_bytes(fct_bytes)

    # 7b: sun_disc*, sun_glow*, moon_disc*, moon_glow* modulate discs & glare, and fallback solar veil runs post-haze.
    sun_opts = dict(directory=sky_layer, haze_scene='solar-clear', ao_strength=0, haze=0, worldfog=0, celestialeffects=1)
    sun_y, sun_x = round(0.226 * height), width // 2
    profiles_ini.write_text('[default]\nsun_disc = 1.0, 0.2, 0.2\nsun_disc_gain = 1.0\nsun_glow_strength = 0.2\n', encoding='ascii')
    sun_red, _ = run(3, **sun_opts)
    profiles_ini.write_text('[default]\nsun_disc = 0.2, 1.0, 0.2\nsun_disc_gain = 1.0\nsun_glow_strength = 0.2\n', encoding='ascii')
    sun_green, _ = run(3, **sun_opts)
    profiles_ini.write_text('[default]\nsun_disc = 0.2, 1.0, 0.2\nsun_disc_gain = 1.0\nsun_glow_strength = 2.0\n', encoding='ascii')
    sun_green_glow, _ = run(3, **sun_opts)
    assert sun_red[sun_y][sun_x][2] > sun_green[sun_y][sun_x][2] + 15, (sun_red[sun_y][sun_x], sun_green[sun_y][sun_x])
    assert sun_green[sun_y][sun_x][1] > sun_red[sun_y][sun_x][1] + 15, (sun_red[sun_y][sun_x], sun_green[sun_y][sun_x])
    assert sun_green_glow[sky_rows - 3][sun_x + 12][1] > sun_green[sky_rows - 3][sun_x + 12][1] + 15, (
        sun_green[sky_rows - 3][sun_x + 12], sun_green_glow[sky_rows - 3][sun_x + 12])

    moon_opts = dict(directory=sky_layer, haze_scene='lunar-clear', ao_strength=0, haze=0, worldfog=0, celestialeffects=1)
    moon_y, moon_x = round(0.17 * height), width // 2
    profiles_ini.write_text('[default]\nmoon_disc = 1.0, 0.2, 0.2\nmoon_disc_gain = 1.0\nmoon_glow_strength = 0.2\n', encoding='ascii')
    moon_red, _ = run(3, **moon_opts)
    profiles_ini.write_text('[default]\nmoon_disc = 0.2, 0.4, 1.0\nmoon_disc_gain = 1.5\nmoon_glow_strength = 0.2\n', encoding='ascii')
    moon_blue, _ = run(3, **moon_opts)
    profiles_ini.write_text('[default]\nmoon_disc = 0.2, 0.4, 1.0\nmoon_disc_gain = 1.5\nmoon_glow_strength = 2.0\n', encoding='ascii')
    moon_blue_glow, _ = run(3, **moon_opts)
    assert moon_red[moon_y][moon_x][2] > moon_blue[moon_y][moon_x][2] + 15
    assert moon_blue_glow[moon_y][moon_x + 14][0] > moon_blue[moon_y][moon_x + 14][0] + 10

    # The fallback post-haze veil shares the current solar measurement.
    profiles_ini.write_text('[default]\n', encoding='ascii')
    occ_off, _ = run(3, directory=sky_layer, haze_scene='solar-occluded', ao_strength=0, haze=0, worldfog=0, celestialeffects=0)
    occ_on, occ_log = run(3, directory=sky_layer, haze_scene='solar-occluded', ao_strength=0, haze=0, worldfog=0, celestialeffects=1)
    assert 'solar visibility' in occ_log and 'solar veil' in occ_log and occ_on == occ_off

    # 7c: skyLayers cloud transmission attenuates the sun disc/glare behind clouds (x >= width/2) and skips separate veil.
    clear_sky_off, _ = run(3, directory=sky_layer, haze_scene='solar-clear', ao_strength=0, haze=0, worldfog=0,
                           celestialeffects=0, sky_band='dome')
    cloud_sky_off, _ = run(3, directory=sky_layer, haze_scene='solar-clear', ao_strength=0, haze=0, worldfog=0,
                           celestialeffects=0, sky_band='dome,cloud')
    clear_sky_disc, clear_disc_log = run(3, sky_band='dome', **sun_opts)
    cloud_sky_disc, cloud_disc_log = run(3, sky_band='dome,cloud', **sun_opts)
    assert 'solar veil' not in clear_disc_log and 'solar veil' not in cloud_disc_log
    assert cloud_sky_disc[sun_y][sun_x + 1][2] < clear_sky_disc[sun_y][sun_x + 1][2] - 10, (
        clear_sky_disc[sun_y][sun_x + 1], cloud_sky_disc[sun_y][sun_x + 1])
    clear_delta = clear_sky_disc[sky_rows - 3][sun_x + 8][2] - clear_sky_off[sky_rows - 3][sun_x + 8][2]
    cloud_delta = cloud_sky_disc[sky_rows - 3][sun_x + 8][2] - cloud_sky_off[sky_rows - 3][sun_x + 8][2]
    assert cloud_delta < clear_delta - 30, (clear_delta, cloud_delta)

    sun_fct.unlink(missing_ok=True)
    moon_fct.unlink(missing_ok=True)
    print('Sky parity GPU (Step 7): Mipmapped sun/moon discs, profile glare, skyLayers occlusion, fallback veil, and missing-.fct skip verified')

    # Step 8: Sky lightning capture into LocalFlash + safe fail-closed when northlight-emission.bin is absent.
    emission_bin = sky_layer.parent / 'northlight-emission.bin'
    emission_bin.unlink(missing_ok=True)
    flash_base_opts = dict(directory=sky_layer, haze_scene='lunar-clear', ao_strength=0, haze=0, worldfog=0,
                           celestialeffects=0, catalogue_lamps=1, equipment_lights=1, extra_frames=2,
                           quality={'LocalLights': 1, 'EquipmentLights': 1, 'SkyClouds': 0, 'HorizonHaze': 0, 'NightBrightness': 0})
    flash_missing_px, flash_missing_log = run(3, sky_band='dome,flash', **flash_base_opts)
    assert 'SKYFLASH emission catalog missing' in flash_missing_log, flash_missing_log[-1200:]
    assert 'SKYFLASH active' not in flash_missing_log, flash_missing_log[-1200:]
    assert 'flash=1' not in flash_missing_log, flash_missing_log[-1200:]

    flash_on_px, flash_on_log = run(3, sky_band='dome,flash', sky_flash_hash=sun_hash, **flash_base_opts)
    assert 'SKYFLASH active' in flash_on_log, flash_on_log[-1600:]
    assert 'LOCALLIGHTS active' in flash_on_log and 'flash=1' in flash_on_log, flash_on_log[-1600:]
    # World terrain below the sky must brighten when the sky lightning LocalFlash runs.
    base_luma = terrain_luma(flash_missing_px)
    flash_luma = terrain_luma(flash_on_px)
    assert flash_luma > base_luma + 500, (base_luma, flash_luma)
    print('Sky parity GPU (Step 8): Sky lightning capture -> LocalFlash and missing-emission-catalog fail-closed verified')

    # Step 9: Moon GI bounce at night, 2D cloud-shadow GI attenuation, and Aurora snapshot GI bounce.
    gi_base_opts = dict(directory=fixture_dir, settings_root=sky_root, haze_scene='local-probe-gi',
                        ao_strength=0, haze=0, worldfog=0, static_shadows=0, catalogue_lamps=0, probe_gi=1,
                        celestialeffects=1, celestialstyle=0, rainfog=0)
    # 9a: Night moon irradiance contributes to probe GI bounce (moon_light_strength=0 vs 2.0 at day_fraction=0.05).
    profiles_ini.write_text('[default]\nmoon_light_strength = 0.0\n', encoding='ascii')
    moon_gi_off, _ = run(3, day_fraction='0.05', skyclouds=0, skycloudcoverage=0, **gi_base_opts)
    profiles_ini.write_text('[default]\nmoon_light_strength = 2.0\n', encoding='ascii')
    moon_gi_on, _ = run(3, day_fraction='0.05', skyclouds=0, skycloudcoverage=0, **gi_base_opts)
    assert terrain_luma(moon_gi_on) > terrain_luma(moon_gi_off) + 150, (
        terrain_luma(moon_gi_off), terrain_luma(moon_gi_on))

    # 9b: 2D cloud shadows attenuate probe GI and world lighting at SkyCloudCoverage=100 vs 0.
    profiles_ini.write_text('[default]\n', encoding='ascii')
    gi_clear, _ = run(3, day_fraction='0.5', skyclouds=0, skycloudcoverage=0, **gi_base_opts)
    gi_cloudy, _ = run(3, day_fraction='0.5', skyclouds=1, skycloudcoverage=100, **gi_base_opts)
    assert terrain_luma(gi_cloudy) < terrain_luma(gi_clear) - 200, (
        terrain_luma(gi_clear), terrain_luma(gi_cloudy))

    # 9c: Aurora angular snapshot feeds probe GI bounce and logs AURORAGI snapshot active.
    aurora_gi_off, _ = run(3, day_fraction='0.05', skyclouds=0, skycloudcoverage=0,
                           aurora_gi='0.0,6.0,1.0', quality={'AuroraStrength': 0}, **gi_base_opts)
    aurora_gi_on, aurora_gi_log = run(3, day_fraction='0.05', skyclouds=0, skycloudcoverage=0,
                                      aurora_gi='0.0,6.0,1.0', quality={'AuroraStrength': 100}, **gi_base_opts)
    assert 'AURORAGI snapshot active' in aurora_gi_log, aurora_gi_log[-1200:]
    green_off = sum(aurora_gi_off[y][x][1] for y in range(sky_rows + 8, height - 4) for x in range(8, width - 8))
    green_on = sum(aurora_gi_on[y][x][1] for y in range(sky_rows + 8, height - 4) for x in range(8, width - 8))
    assert green_on > green_off + 300, (green_off, green_on)
    print('Sky parity GPU (Step 9): Moon GI bounce, cloud-shadow GI attenuation, and Aurora GI bounce verified')

    # Step 10: Effects=0 disables every Sky feature cleanly.
    _, off_log = run(3, directory=sky_layer, haze_scene='solar-clear', ao_strength=0, haze=100, worldfog=1,
                     night_brightness=100, skyclouds=1, skycloudcoverage=100, celestialeffects=1, celestialstyle=1,
                     sky_band='dome,cloud', quality={'Effects': 0, 'AuroraStrength': 100})
    assert 'VULKAN world effects disabled' in off_log, off_log[-1200:]
    for token in ('HORIZONHAZE active', 'NIGHTBRIGHTNESS active', 'SKYCLOUDS active', 'SKYDOME ',
                  'SKYLAYERS ', 'SKYFLASH active', 'AURORAGI snapshot active', 'REGIONALAPPEARANCE active'):
        assert token not in off_log, (token, off_log[-1200:])
    print('Sky parity GPU (Step 10): Effects=0 disables every Sky feature cleanly')
