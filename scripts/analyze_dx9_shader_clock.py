#!/usr/bin/env python3
"""Project complete targeted DX9 draw intervals onto the Windows QPC clock."""

import argparse
from bisect import bisect_right
from collections import Counter
from dataclasses import dataclass
from decimal import Decimal, InvalidOperation
import json
from pathlib import Path


NANOSECONDS = 10**9
MAX_ANCHOR_GAP_NS = 2 * NANOSECONDS
MAX_PROJECTION_BUDGET_NS = 100_000


@dataclass(frozen=True)
class Anchor:
    gpu_ticks: int
    qpc_ticks: int
    deviation_ns: int


class Clock:
    def __init__(self, qpc_hz, anchors):
        self.qpc_hz = qpc_hz
        self.anchors = list(anchors)
        self.gpu_ticks = [anchor.gpu_ticks for anchor in self.anchors]
        if qpc_hz <= 0 or len(self.anchors) < 2:
            raise ValueError('Two calibrated clock anchors are required')
        for first, last in zip(self.anchors, self.anchors[1:]):
            if first.gpu_ticks >= last.gpu_ticks or first.qpc_ticks >= last.qpc_ticks:
                raise ValueError('Calibrated clocks must increase together')

    def project(self, gpu_ticks, gpu_hz):
        if gpu_hz <= 0:
            raise ValueError('Missing GPU frequency')
        index = bisect_right(self.gpu_ticks, gpu_ticks)
        if gpu_ticks == self.gpu_ticks[-1]:
            index -= 1
        if index == 0 or index == len(self.anchors):
            raise ValueError('Draw timestamp is outside the calibration anchors')
        first, last = self.anchors[index - 1:index + 1]
        if (last.qpc_ticks - first.qpc_ticks) * NANOSECONDS > MAX_ANCHOR_GAP_NS * self.qpc_hz:
            raise ValueError('Calibration gap exceeds two seconds')

        def qpc_ns(anchor):
            return (anchor.qpc_ticks * NANOSECONDS // self.qpc_hz
                    + (gpu_ticks - anchor.gpu_ticks) * NANOSECONDS // gpu_hz)

        before, after = qpc_ns(first), qpc_ns(last)
        # This budget screens the observed projections. It makes no claim about
        # discontinuities between calibrations that the driver did not expose.
        qpc_quantum = (NANOSECONDS + self.qpc_hz - 1) // self.qpc_hz
        budget = max(first.deviation_ns, last.deviation_ns) + abs(before - after) + qpc_quantum
        if budget > MAX_PROJECTION_BUDGET_NS:
            raise ValueError('Calibrated anchors disagree with the draw timestamp frequency')
        return (before + after) // 2, budget

    def interval(self, start_ticks, gpu_hz, duration_ns, cpu_ns):
        end_ticks = start_ticks + (duration_ns * gpu_hz + NANOSECONDS // 2) // NANOSECONDS
        start, start_budget = self.project(start_ticks, gpu_hz)
        end, end_budget = self.project(end_ticks, gpu_hz)
        if end < start or start + start_budget < cpu_ns:
            raise ValueError('Draw timestamp is inconsistent with its CPU submission')
        return dict(start_qpc_ns=start, end_qpc_ns=end,
                    start_projection_budget_ns=start_budget, end_projection_budget_ns=end_budget,
                    cpu_to_gpu_ns=start - cpu_ns)


def fields(line):
    return dict(word.split('=', 1) for word in line.split() if '=' in word)


def analyze(lines, first_frame=None, last_frame=None):
    anchors = []
    clocks = set()
    devices = set()
    complete = set()
    submits = []
    for line in lines:
        if line.startswith('SCENE_SHADER_CLOCK ') and 'gpuTicks=' in line:
            row = fields(line)
            clocks.add((int(row['device']), int(row['qpcHz'])))
            anchors.append(Anchor(int(row['gpuTicks']), int(row['qpcTicks']), int(row['maxDeviationNs'])))
        elif line.startswith('DEVICE lifetime event=create '):
            devices.add(int(fields(line)['id']))
        elif line.startswith('SCENE_SHADER_GPU_COVERAGE '):
            row = fields(line)
            if row['complete'] == '1':
                complete.add(int(row['frame']))
        elif line.startswith('SCENE_SHADER_SUBMIT '):
            row = fields(line)
            if row['submits'] == '1':
                frame = int(row['frame'])
                if first_frame is None or first_frame < frame < last_frame:
                    submits.append(row)
    if len(clocks) != 1 or len(devices) > 1:
        raise ValueError('A single renderer device with a calibrated QPC clock is required')
    (device, qpc_hz), = clocks
    if devices and device not in devices:
        raise ValueError('Calibration device differs from the renderer device')
    clock = Clock(qpc_hz, anchors)
    projected = []
    rejected = Counter()
    for row in submits:
        frame = int(row['frame'])
        if frame not in complete:
            rejected['Incomplete shader coverage'] += 1
            continue
        try:
            duration = Decimal(row['physicalMs'])
            if not duration.is_finite() or not 0 <= duration <= 2000:
                raise ValueError('Invalid physical draw duration')
            duration_ns = int(duration * 10**6)
            interval = clock.interval(int(row['gpuSubmitTicks']), int(row['gpuHz']),
                                      duration_ns, int(row['cpuSubmitStartNs']))
        except (InvalidOperation, KeyError):
            rejected['Missing or malformed draw data'] += 1
            continue
        except ValueError as error:
            rejected[str(error)] += 1
            continue
        projected.append(dict(frame=frame, span=int(row['span']), ordinal=int(row['ordinal']),
                              route=row['route'], gpu_duration_ns=duration_ns, **interval))
    return dict(device=device, qpc_hz=qpc_hz, anchors=len(anchors),
                max_driver_deviation_ns=max(anchor.deviation_ns for anchor in anchors),
                rejected=dict(rejected), draws=projected)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--present-range', type=int, nargs=2, metavar=('FIRST', 'LAST'),
                        help='Include frames strictly between two accepted Present IDs')
    args = parser.parse_args(argv)
    first, last = args.present_range or (None, None)
    if first is not None and not 0 <= first < last:
        parser.error('Expected an increasing Present range')
    try:
        with args.log.open(encoding='utf-8', errors='replace') as source:
            report = analyze(source, first, last)
    except (OSError, ValueError, KeyError) as error:
        parser.error(str(error))
    print(json.dumps(report, indent=2))
    return 0 if report['draws'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
