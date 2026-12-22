"""Pair each material renderer with the fixture API shipped alongside it."""
import northlight_paths as fp
from historical_headers import HistoricalHeaders


def material_reference(out, revision, instrument, *, packets=False, rigid=False):
    history = HistoricalHeaders(out, revision)
    for root, source in ((history.root, history.test_source),
                         (out, lambda name: (fp.TESTS / name).read_text(encoding='utf-8'))):
        def prefix(name, marker):
            text, delimiter, _ = source(name).partition(marker)
            assert delimiter, (name, marker)
            return text

        fixture = prefix('displacement_state_reuse.cpp', 'int main(')
        header = 'rigid_range_fixture.h' if rigid else 'material_bindings_reference.h'
        (root / header).write_text(instrument(fixture), encoding='utf-8')
        if rigid:
            continue
        bindings = prefix('test_material_batch_bindings.cpp', 'int main(')
        (root / 'material_packet_bindings.h').write_text(bindings, encoding='utf-8')
        if packets:
            auxiliary = prefix('test_material_packet_auxiliary.cpp', 'void MaterialCaptureStateTestAccess::packetAuxiliary()')
            (root / 'packet_batch_fixture.h').write_text(auxiliary, encoding='utf-8')
    return history
