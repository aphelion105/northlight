"""Lights-gi step 9 Part B on the GPU fixture: the receiver marks (src/vklayer/receiver_marks.inl).

The fixture's model draw (firstInstance 1, set-3 rows 27/28 from NORTHLIGHT_TEST_RECEIVER_MARKS) is classified as a WMO by renaming its
vertex shader MapObj*. The fixture renders twice because the layer reads the frame's ambient only after the first world pass."""
ORDINARY = '.25,.35,.7'    # the frame ambient the fixture publishes: the bank equals it, so the draw is a stock WMO
OVERRIDE = '.8,.2,.2'      # a room's own ambient: the baked light must survive the composite
# RoomSharedTint is level 5. The log prints the level bit set in hex, distinct from stencil 0x60.
ROOM_COMPOSITE = 'RECEIVERMARK composite rooms=20 unlit=0 ok=1'


from vklayer_gpu_harness import manifest_shaders, run_parallel


def check_receiver_marks(run, manifest, original, options, W, H):
    wmo = original.replace(b'name Diffuse_T1:0', b'name MapObjFixture:0')
    assert wmo != original, 'the model vertex record changed'
    wmo_shaders = manifest_shaders('receiver-wmo', wmo)

    def kwargs_for(bank, fixture=None, as_wmo=True, keep_marks=None, stencil_out=None, **extra):
        extras = dict(receiver_fixture=fixture) if fixture else {}
        if keep_marks:
            extras['receiver_keep_marks'] = 1
        if as_wmo:
            extras['shaders_dir'] = wmo_shaders
        if stencil_out is not None:
            extras['stencil_out'] = stencil_out
        return dict(catalogue_lamps=1, receiver_marks=bank, **extras, **dict(options, **extra))

    def marks(log):
        return [line.split('] ', 1)[-1] for line in log.splitlines() if 'RECEIVERMARK' in line]

    def differing(a, b):
        return [(x, y) for y, (ra, rb) in enumerate(zip(a, b)) for x, (pa, pb) in enumerate(zip(ra, rb)) if pa != pb]

    s_ov_keep, s_ord_keep, s_ov_reset = {}, {}, {}
    refused_specs = (('store-dont-care', 'stencil-store-op-not-store'),
                     ('load-dont-care', 'stencil-load-op-dont-care'),
                     ('writer', 'client-pipeline-writes-0x70'))
    results = run_parallel([
        (3, kwargs_for(ORDINARY)),
        (3, kwargs_for(OVERRIDE, stencil_out=s_ov_reset)),
        (3, kwargs_for(OVERRIDE, keep_marks=True, stencil_out=s_ov_keep)),
        (3, kwargs_for(ORDINARY, keep_marks=True, stencil_out=s_ord_keep)),
        (3, kwargs_for(OVERRIDE, as_wmo=False)),
        *((3, kwargs_for(OVERRIDE, fixture)) for fixture, _ in refused_specs),
    ])
    (ordinary, ordinary_log), (marked, marked_log), _, _, (model, model_log), *refused_results = results

    assert any('twins active' in m for m in marks(ordinary_log)), marks(ordinary_log)
    assert not any('composite' in m or 'fallback' in m for m in marks(ordinary_log)), 'an ordinary WMO was marked'
    assert any(ROOM_COMPOSITE in m for m in marks(marked_log)), marks(marked_log)
    assert not any('fallback' in m for m in marks(marked_log)), marks(marked_log)
    # The marks themselves: with the layer's reset skipped (NORTHLIGHT_TEST_RECEIVER_KEEP_MARKS) the stencil still holds them, so the
    # override WMO's quad reads 0x60 (shared room tint, level 5, write mask 0x70) and nothing else is touched; an ordinary WMO marks nothing.
    kept = s_ov_keep.get('data')
    assert kept is not None and len(kept) == W * H, 'the fixture wrote no stencil readback'
    marked_texels = [i for i, s in enumerate(kept) if s & 0x70]
    assert marked_texels and all(kept[i] & 0x70 == 0x60 for i in marked_texels), set(kept[i] for i in marked_texels)
    xs, ys = [i % W for i in marked_texels], [i // W for i in marked_texels]
    assert 142 <= min(xs) and max(xs) <= 178 and 106 <= min(ys) and max(ys) <= 164, (min(xs), max(xs), min(ys), max(ys))
    print(f'receiver marks: {len(marked_texels)} stencil texels hold 0x60 in x {min(xs)}-{max(xs)} y {min(ys)}-{max(ys)}')
    assert not any(s & 0x70 for s in s_ord_keep['data']), 'an ordinary WMO wrote marks'
    assert not any(s & 0x70 for s in s_ov_reset['data']), 'the layer left marks in the stencil after the world pass'
    # The room passes redraw only the marked pixels: nothing outside the draw's quad may differ from the ordinary frame. The fixture's
    # lamps do not light that quad (lamps on and off give the same pixels inside it), so the baked colour under a lamp is not observable.
    changed = differing(ordinary, marked)
    outside = [(x, y) for x, y in changed if not (142 <= x <= 178 and 106 <= y <= 164)]
    assert not outside, outside[:8]
    print(f'receiver marks: override WMO frame differs from the ordinary one in {len(changed)} pixels (all inside its quad)')
    # Rigid M2 marking stays inactive: the same override bank on a model-class draw is an ordinary receiver.
    assert model == ordinary and not any('composite' in m for m in marks(model_log)), 'a model-class draw was marked'
    # Pipelines the marks cannot rely on: logged once, every receiver ordinary, the frame equals the ordinary one.
    for (fixture, reason), (refused, log) in zip(refused_specs, refused_results):
        refused_marks = marks(log)
        assert sum(f'fallback={reason}' in m for m in refused_marks) == 1, (fixture, refused_marks)
        assert not any('composite' in m for m in refused_marks), (fixture, refused_marks)
