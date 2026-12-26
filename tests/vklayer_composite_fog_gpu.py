"""The world composite lights the surface behind the game's fog, never the fog itself."""

FOG = (.2, .4, .65)   # the fixture's fog colour


def check_composite_fog(run_parallel, options):
    """`options` place the cached caster of the static sun checks in front of the camera, over white ground."""
    # Close enough that every surface is all fog.
    thick = dict(test_env={'NORTHLIGHT_TEST_FOG_END': '.5'})
    (shadowed, log), (clear, _), (fogged, _), (fogged_clear, _) = run_parallel([
        (3, dict(static_shadows=shadows, probe_gi=1, **extra, **options)) for extra in ({}, thick) for shadows in (125, 0)])
    assert 'WORLDCOMPOSITE active' in log, log[-1600:]

    def removed(shade, base, channel):
        return sum(base[y][x][channel] - shade[y][x][channel] for x, y in dark) / len(dark)

    dark = [(x, y) for y, (row, base) in enumerate(zip(shadowed, clear)) for x, (pixel, control) in enumerate(zip(row, base))
            if control[:3] == (255, 255, 255) and pixel[2] < 230]
    assert len(dark) > 20, f'{len(dark)} pixels in shadow'
    # The shadow takes light from the part of the colour that is not fog.
    for channel, fog in enumerate(FOG):
        plain, behind = removed(shadowed, clear, channel), removed(fogged, fogged_clear, channel)
        assert behind <= plain * (1 - fog) + 1.5, f'channel {channel}: {behind:.1f} removed in fog, {plain:.1f} without it'
    print(f'World composite: the shadow over {len(dark)} pixels leaves the fog in front of them alone')
