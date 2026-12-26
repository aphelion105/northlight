"""Check that harmless recordings in a world pass keep the pre-water snapshot."""

CAPTURED = 'WATERSCENE captured prefix='


def check_water_split(run, *, dynamic_depth=False):
    depth = {'NORTHLIGHT_TEST_DYNAMIC_DEPTH': str(int(dynamic_depth))}

    def pair(scene, env=None, **options):
        options.update(water_scene=scene, ao_strength=0, haze=0, test_env=depth | (env or {}))
        stock, _ = run(3, water_snapshot=0, **options)
        split, log = run(3, water_snapshot=1, **options)
        assert split == stock, f'{scene} {env} {options}: the split changed the native world'
        return stock, log

    failures = []

    def expect(label, log, prefix):
        if f'{CAPTURED}{prefix}' not in log:
            failures.append(label)

    # Sky draws may share the pass with water, in another recording or in the replayed one.
    for scene, band, prefix in (('ready', 'dome,cloud', 'secondary-boundary'), ('mixed', 'dome,cloud', 'mixed-secondary'),
                                ('mixed', 'dome,cloud,with-water', 'mixed-secondary')):
        plain, _ = run(3, water_scene=scene, water_snapshot=0, ao_strength=0, haze=0, test_env=depth)
        frame, log = pair(scene, sky_band=band)
        assert frame != plain, f'{band}: the sky draw did not reach the frame'
        expect(f'{scene} {band}', log, prefix)

    # The replay has to bind the replacement too, or the native world changes.
    live = {'NORTHLIGHT_TEST_LIVE_VARIANT': '1'}
    for scene, prefix in (('ready', 'secondary-boundary'), ('mixed', 'mixed-secondary')):
        plain, _ = run(3, water_scene=scene, water_snapshot=0, ao_strength=0, haze=0, test_env=depth)
        try:
            frame, log = pair(scene, live)
        except AssertionError as error:
            failures.append(str(error))
            continue
        assert frame != plain, f'{scene}: the live variant was never bound'
        expect(f'{scene} live variant', log, prefix)

    for scene, prefix in (('ready', 'secondary-boundary'), ('mixed', 'mixed-secondary')):
        _, log = pair(scene, {'NORTHLIGHT_TEST_INHERIT_LOAD_PASS': '1'})
        expect(f'{scene} recorded against a compatible pass', log, prefix)
        # Indoors the client can draw the learned world with only a few lists.
        _, log = pair(scene, reuse_world='submitted', world_secondaries=3)
        expect(f'{scene} with three lists', log, prefix)
    for scene in ('ready', 'mixed'):
        frame, log = pair(scene, {'NORTHLIGHT_TEST_WORLD_DIRECT': '1'}, reuse_world='submitted')
        expect(f'{scene} drawn into the primary', log, 'direct-draws')
    assert not failures, failures
    print(f'Water split keeps its snapshot beside sky draws and replaced pipelines, dynamic depth={int(dynamic_depth)}')
