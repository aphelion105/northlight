"""Fixed-time GPU regression tests for the Vulkan Tideglass realistic shoreline."""
from vklayer_fixture_files import stage_layer
from vklayer_tideglass_gpu import MAGMA, SLIME, WATER, write_liquids

W, H = 320, 180
SWASH_LOG = 'TIDEGLASS shore swash active'


def _project(x, y, z, cam=(0.0, 0.0, 0.0)):
    """Project a world point through the fixture camera (+X forward, +Y right, +Z up)."""
    dx, dy, dz = x - cam[0], y - cam[1], z - cam[2]
    px = int((dy * 1.1 / dx + 1.0) * (W / 2))
    py = int((-dz * 1.96 / dx + 1.0) * (H / 2))
    return px, py


def _luma(pixel):
    # BGRA byte order.
    b, g, r = pixel[:3]
    return 0.114 * b + 0.587 * g + 0.299 * r


def _diff(a, b):
    return max(abs(x - y) for x, y in zip(a[:3], b[:3]))


def _beach_mesh(z_fn, x0=-20.0, x1=50.0, y0=-20.0, y1=20.0, nx=28, ny=32):
    """Build a triangulated world-cache terrain mesh matching the fixture beach."""
    verts = []
    for ix in range(nx + 1):
        x = x0 + (x1 - x0) * ix / nx
        for iy in range(ny + 1):
            y = y0 + (y1 - y0) * iy / ny
            verts.append((x, y, z_fn(x, y)))
    tris = []
    stride = ny + 1
    for ix in range(nx):
        for iy in range(ny):
            a = ix * stride + iy
            b = a + stride
            c = b + 1
            d = a + 1
            tris.append((a, b, c, 0))
            tris.append((a, c, d, 0))
    return verts, tris


def check_tideglass_shoreline(run_parallel, write_world_geometry, fixture_dir, root):
    """Verify wet/dry shoreline swash, masks, caustics, AO, puddles, and sloping-river guards."""
    clients = {}

    def make_client(name, z_fn, liquids):
        home = root / name
        stage_layer(fixture_dir, home / 'layer')
        if z_fn is not None:
            verts, tris = _beach_mesh(z_fn)
            write_world_geometry(verts, tris, category=0, cache_root=home / 'world-cache')
        if liquids is not None:
            write_liquids(home / 'northlight-liquids-d3d11.bin', liquids)
        else:
            (home / 'northlight-liquids-d3d11.bin').unlink(missing_ok=True)
        clients[name] = home / 'layer'

    make_client('beach', lambda x, y: -1.5 - 0.08 * y, ((WATER, -1.5, -1.5, (-20, 50), (0, 20)),))
    make_client('flat', lambda x, y: -1.45 if y < 0 else -1.5 - 0.08 * y,
                ((WATER, -1.5, -1.5, (-20, 50), (0, 20)),))
    make_client('lava', lambda x, y: -1.5 - 0.08 * y, ((MAGMA, -1.5, -1.5, (-20, 50), (0, 20)),))
    make_client('slime', lambda x, y: -1.5 - 0.08 * y, ((SLIME, -1.5, -1.5, (-20, 50), (0, 20)),))
    make_client('bare', None, None)
    # Sloping river: gentle valid stretch for x in [-20, 14] and conflicting overlapping water at x in [14, 50].
    make_client('river', lambda x, y: -1.5 - 0.08 * y - 0.02 * (x - 10.0), (
        (WATER, -1.5 - 0.02 * (-20.0 - 10.0), -1.5 - 0.02 * (14.0 - 10.0), (-20, 14), (0, 20)),
        (WATER, -1.5, -1.5, (14, 50), (0, 20)),
        (SLIME, -1.5, -1.5, (14, 50), (0, 20)),
    ))

    # Fixed animation times across one 4 s wave cycle at (x=10, y=0): crest, zero-crossing, early trough, late drain.
    t_crest = 1.0
    t_zero_before = 2.0
    t_zero_at = 2.35
    t_zero_after = 2.75
    t_trough_early = 3.25
    t_trough_late = 4.25

    def case(client='beach', *, seconds=t_crest, enabled=True, scene='shore-beach', haze_scene='static-sun',
             ao=0, shadows=0, puddles=0, frames=0, env=None, options=None, **water_settings):
        home = root / f'case-{case.count}'
        case.count += 1
        home.mkdir(parents=True, exist_ok=True)
        cfg = dict(Enable=1, Surface=1, AnimationSeconds=seconds, WaveStrength=1.0, FoamStrength=1.0,
                   Caustics=0, TestRain=0, Ripples=0, ScreenReflections=0) | water_settings
        (home / 'water.ini').write_text('[Water]\n' + ''.join(f'{k} = {v}\n' for k, v in cfg.items()), encoding='ascii')
        test_env = {
            'NORTHLIGHT_TEST_SHORE_SWASH': '1' if enabled else '0',
            'NORTHLIGHT_TEST_TIDEGLASS_GROUND_WAIT': '300' if client == 'bare' else '5000',
            'NORTHLIGHT_TEST_LIQUID_MEDIA_WAIT': '5000',
        } | (env or {})
        kw = dict(directory=clients[client], settings_root=home, water_scene=scene, haze_scene=haze_scene,
                  tideglass_surface=1, tideglass_puddles=puddles, tideglass_wetness=1 if puddles else 0,
                  tideglass_ripples=0, static_shadows=shadows, ao_strength=ao, haze=0, depth_max=1,
                  extra_frames=frames, test_env=test_env) | (options or {})
        return 3, kw
    case.count = 0

    cases = dict(
        # 1. Crest / trough / drain / join continuity + empty beach with rain off
        crest_off=case(seconds=t_crest, enabled=False),
        crest_on=case(seconds=t_crest, enabled=True),
        trough_early_off=case(seconds=t_trough_early, enabled=False),
        trough_early_on=case(seconds=t_trough_early, enabled=True),
        trough_late_on=case(seconds=t_trough_late, enabled=True),
        zero_before=case(seconds=t_zero_before, enabled=True),
        zero_at=case(seconds=t_zero_at, enabled=True),
        zero_after=case(seconds=t_zero_after, enabled=True),
        # 2. 0.1 yd low dock across static line
        dock_off=case(seconds=t_crest, enabled=False, env={'NORTHLIGHT_TEST_SHORE_DOCK': '1'}),
        dock_on=case(seconds=t_crest, enabled=True, env={'NORTHLIGHT_TEST_SHORE_DOCK': '1'}),
        dock_trough_off=case(seconds=t_trough_late, enabled=False, env={'NORTHLIGHT_TEST_SHORE_DOCK': '1'}),
        dock_trough_on=case(seconds=t_trough_late, enabled=True, env={'NORTHLIGHT_TEST_SHORE_DOCK': '1'}),
        # 3. Both caustic paths (shadows off = direct refracted += gathered, shadows on = causticWater)
        caustics_noshadow_off=case(seconds=t_trough_late, enabled=True, shadows=0, Caustics=0),
        caustics_noshadow_on=case(seconds=t_trough_late, enabled=True, shadows=0, Caustics=3),
        caustics_shadow_off=case(seconds=t_trough_late, enabled=True, shadows=125, Caustics=0),
        caustics_shadow_on=case(seconds=t_trough_late, enabled=True, shadows=125, Caustics=3),
        # 4. Protected actors / shallow feet on both wet and dry sides
        actor_crest_off=case(seconds=t_crest, enabled=False, env={'NORTHLIGHT_TEST_SHORE_ACTOR': '1'}),
        actor_crest_on=case(seconds=t_crest, enabled=True, env={'NORTHLIGHT_TEST_SHORE_ACTOR': '1'}),
        actor_trough_off=case(seconds=t_trough_late, enabled=False, env={'NORTHLIGHT_TEST_SHORE_ACTOR': '1'}),
        actor_trough_on=case(seconds=t_trough_late, enabled=True, env={'NORTHLIGHT_TEST_SHORE_ACTOR': '1'}),
        # 5. Non-water liquids (lava & slime)
        lava_off=case(client='lava', seconds=t_crest, enabled=False),
        lava_on=case(client='lava', seconds=t_crest, enabled=True),
        slime_off=case(client='slime', seconds=t_crest, enabled=False),
        slime_on=case(client='slime', seconds=t_crest, enabled=True),
        # 6. Flat inland shelf (near dry cells within 3 yd cap vs same-elevation far cells beyond cap)
        flat_off=case(client='flat', seconds=t_crest, enabled=False, env={'NORTHLIGHT_TEST_SHORE_FLAT': '1'}),
        flat_on=case(client='flat', seconds=t_crest, enabled=True, env={'NORTHLIGHT_TEST_SHORE_FLAT': '1'}),
        # 7. Invalid ground / masks, underwater view, failed surface setup, missing replay
        bare_off=case(client='bare', seconds=t_crest, enabled=False),
        bare_on=case(client='bare', seconds=t_crest, enabled=True),
        no_masks_off=case(seconds=t_crest, enabled=False, options=dict(masks=0)),
        no_masks_on=case(seconds=t_crest, enabled=True, options=dict(masks=0)),
        underwater_off=case(seconds=t_crest, enabled=False, options=dict(underwater_medium='water')),
        underwater_on=case(seconds=t_crest, enabled=True, options=dict(underwater_medium='water')),
        failed_surface_off=case(seconds=t_crest, enabled=False, scene='shore-beach-no-resume'),
        failed_surface_on=case(seconds=t_crest, enabled=True, scene='shore-beach-no-resume'),
        missing_replay_off=case(seconds=t_crest, enabled=False, env={'NORTHLIGHT_TEST_SHORE_MISSING_REPLAY': '1'}),
        missing_replay_on=case(seconds=t_crest, enabled=True, env={'NORTHLIGHT_TEST_SHORE_MISSING_REPLAY': '1'}),
        # 8. AO contact shadow across the static line at trough
        ao_off=case(seconds=t_trough_late, enabled=True, ao=0, env={'NORTHLIGHT_TEST_SHORE_AO_POST': '1'}),
        ao_on=case(seconds=t_trough_late, enabled=True, ao=1.5, env={'NORTHLIGHT_TEST_SHORE_AO_POST': '1'}),
        # 9. Rain + puddles toggle at fixed time
        puddles_off=case(seconds=t_crest, enabled=True, puddles=0, frames=6, TestRain=1, PuddleFillSeconds=4, PuddleDrySeconds=8,
                         env={'NORTHLIGHT_TEST_GROUND_WETNESS_MS': '1000'}),
        puddles_on=case(seconds=t_crest, enabled=True, puddles=1, frames=6, TestRain=1, PuddleFillSeconds=4, PuddleDrySeconds=8,
                        env={'NORTHLIGHT_TEST_GROUND_WETNESS_MS': '1000'}),
        # 10. Sloping river: valid stretch vs invalid conflicting stretch
        river_valid_off=case(client='river', seconds=t_crest, enabled=False,
                             env={'NORTHLIGHT_TEST_SHORE_TERRAIN_SLOPE_X': '-0.02', 'NORTHLIGHT_TEST_SHORE_WATER_SLOPE_X': '-0.02'}),
        river_valid_on=case(client='river', seconds=t_crest, enabled=True,
                            env={'NORTHLIGHT_TEST_SHORE_TERRAIN_SLOPE_X': '-0.02', 'NORTHLIGHT_TEST_SHORE_WATER_SLOPE_X': '-0.02'}),
        river_invalid_off=case(client='river', seconds=t_crest, enabled=False,
                               env={'NORTHLIGHT_TEST_CAMERA_POSITION': '12,0,0'}),
        river_invalid_on=case(client='river', seconds=t_crest, enabled=True,
                              env={'NORTHLIGHT_TEST_CAMERA_POSITION': '12,0,0'}),
    )

    seen = dict(zip(cases, run_parallel(list(cases.values()))))
    img = {k: v[0] for k, v in seen.items()}
    log = {k: v[1] for k, v in seen.items()}

    # Named beach pixels at x = 10.0 yd.
    px_dry_near = _project(10.0, -0.5, -1.5 + 0.04)     # heightAbove = +0.04 yd (inside swash crest)
    px_dry_mid = _project(10.0, -1.0, -1.5 + 0.08)      # heightAbove = +0.08 yd (former crest / wet sand)
    px_wet_shallow = _project(10.0, 0.4, -1.5 - 0.032)  # heightAbove = -0.032 yd (exposed at trough)
    px_wet_deep = _project(10.0, 3.5, -1.5)             # deep water (always covered)

    # 1. Crest / trough / drain / join continuity + empty beach with rain off
    assert SWASH_LOG in log['crest_on'], log['crest_on'][-2400:]
    assert SWASH_LOG not in log['crest_off'], 'disabled control must not run shore swash'
    assert _diff(img['crest_on'][px_dry_near[1]][px_dry_near[0]],
                 img['crest_off'][px_dry_near[1]][px_dry_near[0]]) > 8, \
        f'crest did not reach dry sand at {px_dry_near}'
    assert _diff(img['trough_early_on'][px_wet_shallow[1]][px_wet_shallow[0]],
                 img['trough_early_off'][px_wet_shallow[1]][px_wet_shallow[0]]) > 8, \
        f'trough did not expose shallow submerged strip at {px_wet_shallow}'
    # Former crest stays darker than dry control at early trough, then lightens as it drains at late trough.
    dry_ctrl_luma = _luma(img['trough_early_off'][px_dry_mid[1]][px_dry_mid[0]])
    early_luma = _luma(img['trough_early_on'][px_dry_mid[1]][px_dry_mid[0]])
    late_luma = _luma(img['trough_late_on'][px_dry_mid[1]][px_dry_mid[0]])
    assert early_luma < dry_ctrl_luma - 4, (early_luma, dry_ctrl_luma)
    assert late_luma > early_luma + 1, (early_luma, late_luma, dry_ctrl_luma)
    # Continuous join across static line (y = -0.05 dry vs y = +0.05 wet) before, at, and after zero offset.
    for tag in ('zero_before', 'zero_at', 'zero_after'):
        p_dry = _project(10.0, -0.04, -1.5 + 0.0032)
        p_wet = _project(10.0, 0.04, -1.5)
        seam_jump = _diff(img[tag][p_dry[1]][p_dry[0]], img[tag][p_wet[1]][p_wet[0]])
        assert seam_jump < 45, f'{tag}: discontinuity across static waterline ({seam_jump})'
    print('Tideglass shoreline: crest run-up, trough retreat, wet-sand drain, and continuous join verified')

    # 2. 0.1 yd low dock across the static line
    dock_dry = _project(6.5, -0.6, -1.5 + 0.048 + 0.10)
    dock_wet = _project(6.5, 1.5, -1.5 - 0.12 + 0.10)
    assert img['dock_on'][dock_dry[1]][dock_dry[0]] == img['dock_off'][dock_dry[1]][dock_dry[0]], 'dock dry pixel changed'
    assert img['dock_trough_on'][dock_wet[1]][dock_wet[0]] == img['dock_trough_off'][dock_wet[1]][dock_wet[0]], 'dock wet pixel changed'
    assert _diff(img['dock_on'][px_dry_near[1]][px_dry_near[0]], img['dock_off'][px_dry_near[1]][px_dry_near[0]]) > 8
    print('Tideglass shoreline: 0.1 yd low dock matches disabled control on both sides while adjacent sand changes')

    # 3. Both caustic paths (shadows off & shadows on): exposed sand gets no caustics, deep water gets caustics
    for mode in ('noshadow', 'shadow'):
        exposed_delta = _diff(img[f'caustics_{mode}_on'][px_wet_shallow[1]][px_wet_shallow[0]],
                              img[f'caustics_{mode}_off'][px_wet_shallow[1]][px_wet_shallow[0]])
        deep_delta = max(_diff(img[f'caustics_{mode}_on'][px_wet_deep[1]][x],
                               img[f'caustics_{mode}_off'][px_wet_deep[1]][x])
                         for x in range(px_wet_deep[0] - 8, px_wet_deep[0] + 9))
        assert exposed_delta <= 2, f'caustics ({mode}) leaked onto exposed sand: delta={exposed_delta}'
        assert deep_delta > 6, f'caustics ({mode}) missing on covered deep water: delta={deep_delta}'
    print('Tideglass shoreline: both caustic paths (shadows off/on) fade on exposed sand and keep covered water')

    # 4. Protected actors / shallow feet on both sides
    feet_dry = _project(6.5, -0.6, -1.5 + 0.048 + 0.10)
    feet_wet = _project(6.5, 1.5, -1.5 - 0.12 + 0.10)
    assert img['actor_crest_on'][feet_dry[1]][feet_dry[0]] == img['actor_crest_off'][feet_dry[1]][feet_dry[0]], 'dry actor changed'
    assert img['actor_trough_on'][feet_wet[1]][feet_wet[0]] == img['actor_trough_off'][feet_wet[1]][feet_wet[0]], 'submerged feet changed'
    assert _diff(img['actor_crest_on'][px_dry_near[1]][px_dry_near[0]],
                 img['actor_crest_off'][px_dry_near[1]][px_dry_near[0]]) > 8
    print('Tideglass shoreline: shallow feet and actors stay protected on both wet and dry sides')

    # 5. Non-water liquids (lava & slime)
    for kind in ('lava', 'slime'):
        assert img[f'{kind}_on'][px_dry_near[1]][px_dry_near[0]] == img[f'{kind}_off'][px_dry_near[1]][px_dry_near[0]], \
            f'{kind}: dry sand changed beside non-water liquid'
    print('Tideglass shoreline: non-water liquids (lava, slime) leave dry sand unchanged')

    # 6. Flat inland terrain beyond 3 yd cap
    flat_near = _project(10.0, -1.0, -1.45)
    flat_far = _project(10.0, -5.0, -1.45)
    assert _diff(img['flat_on'][flat_near[1]][flat_near[0]], img['flat_off'][flat_near[1]][flat_near[0]]) > 6, \
        'flat beach within 3 yd cap did not change'
    assert img['flat_on'][flat_far[1]][flat_far[0]] == img['flat_off'][flat_far[1]][flat_far[0]], \
        'flat inland shelf beyond 3 yd cap changed'
    print('Tideglass shoreline: flat inland shelf beyond 3 yd cap stays unchanged while near cells respond')

    # 7. Invalid masks/ground, underwater view, failed surface setup, missing replay
    for name in ('bare', 'no_masks', 'underwater', 'failed_surface', 'missing_replay'):
        assert SWASH_LOG not in log[f'{name}_on'], f'{name}: shore swash ran despite missing/invalid prerequisite'
        assert img[f'{name}_on'] == img[f'{name}_off'], f'{name}: output differed from disabled control'
    print('Tideglass shoreline: invalid ground/masks, underwater, failed surface, and missing replay skip cleanly')

    # 8. AO contact shadow across the static line at trough
    ao_dry = _project(7.6, -0.25, -1.5 + 0.02)
    ao_wet = _project(7.6, 0.25, -1.5 - 0.02)
    ao_dry_drop = _luma(img['ao_off'][ao_dry[1]][ao_dry[0]]) - _luma(img['ao_on'][ao_dry[1]][ao_dry[0]])
    ao_wet_drop = _luma(img['ao_off'][ao_wet[1]][ao_wet[0]]) - _luma(img['ao_on'][ao_wet[1]][ao_wet[0]])
    ao_deep_delta = _diff(img['ao_off'][px_wet_deep[1]][px_wet_deep[0]], img['ao_on'][px_wet_deep[1]][px_wet_deep[0]])
    assert ao_dry_drop > 3 and ao_wet_drop > 3, f'AO contact shadow did not cross static line: dry={ao_dry_drop:.1f} wet={ao_wet_drop:.1f}'
    assert ao_deep_delta <= 1, f'AO modified fully covered water: delta={ao_deep_delta}'
    print(f'Tideglass shoreline: AO contact shadow crosses static line (dry -{ao_dry_drop:.1f}, wet -{ao_wet_drop:.1f}) and leaves covered water untouched')

    # 9. Rain + puddles toggle: shore band matches puddles-off while inland puddle changes
    inland_changed = sum(
        _diff(img['puddles_on'][y][x], img['puddles_off'][y][x]) > 4
        for y in range(110, 165) for x in range(10, 85)
    )
    assert img['puddles_on'][px_dry_near[1]][px_dry_near[0]] == img['puddles_off'][px_dry_near[1]][px_dry_near[0]], \
        'rain puddles altered overlapping shoreline swash/wet sand'
    assert inland_changed > 50, f'inland puddles did not appear ({inland_changed} changed pixels)'
    print(f'Tideglass shoreline: rain puddles preserve overlapping shore band while changing {inland_changed} inland pixels')

    # 10. Sloping river: valid stretch has continuous join; invalid conflicting stretch matches disabled control
    r_dry = _project(10.0, -0.5, -1.5 + 0.04)
    assert _diff(img['river_valid_on'][r_dry[1]][r_dry[0]], img['river_valid_off'][r_dry[1]][r_dry[0]]) > 6, \
        'valid sloping river stretch did not produce shoreline swash'
    r_inv_dry = _project(22.0, -0.5, -1.5 + 0.04, cam=(12.0, 0.0, 0.0))
    r_inv_wet = _project(22.0, 0.4, -1.5 - 0.032, cam=(12.0, 0.0, 0.0))
    assert img['river_invalid_on'][r_inv_dry[1]][r_inv_dry[0]] == img['river_invalid_off'][r_inv_dry[1]][r_inv_dry[0]]
    assert img['river_invalid_on'][r_inv_wet[1]][r_inv_wet[0]] == img['river_invalid_off'][r_inv_wet[1]][r_inv_wet[0]]
    print('Tideglass shoreline: sloping river valid stretch animates cleanly and invalid stretch matches disabled control')
