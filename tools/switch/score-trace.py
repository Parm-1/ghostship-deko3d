#!/usr/bin/env python3
"""Compare one declared display-capture window with a Ghostship Switch trace."""

import argparse
import csv
import hashlib
import json
import math
from pathlib import Path
import sys


TRACE_FIELDS = ("event", "ns", "frame", "tick", "phase", "arg0", "arg1", "arg2")
CAPTURE_FIELDS = ("refresh", "ns", "frame")
COUNTER_FIELDS = ("frame", "tick")
ENDPOINT_TOLERANCE_NS = 100_000_000


def read_records(path, columns, number_fields):
    with path.open(newline="", encoding="utf-8") as stream:
        reader = csv.DictReader(stream)
        if tuple(reader.fieldnames or ()) != columns:
            raise ValueError(f"{path}: expected columns {', '.join(columns)}")
        records = []
        for row in reader:
            if None in row or None in row.values():
                raise ValueError(f"{path}:{reader.line_num}: wrong column count")
            try:
                row.update({field: int(row[field]) for field in number_fields})
            except ValueError as error:
                raise ValueError(f"{path}:{reader.line_num}: invalid integer") from error
            if any(row[field] < 0 for field in number_fields):
                raise ValueError(f"{path}:{reader.line_num}: negative timestamp or counter")
            records.append(row)
        return records


def adjacent(records):
    return zip(records, records[1:])


def distribution(samples_ns):
    if not samples_ns:
        return None
    ordered = sorted(samples_ns)
    result = {"count": len(ordered), "max_ms": ordered[-1] / 1e6}
    for percentile in (50, 95, 99):
        result[f"p{percentile}_ms"] = ordered[math.ceil(len(ordered) * percentile / 100) - 1] / 1e6
    return result


def producer_spans(trace, first_ns, last_ns):
    pending = {}
    samples = {}
    for row in trace:
        kind, separator, edge = row["event"].rpartition("_")
        if not separator or edge not in ("begin", "end"):
            continue
        key = (kind, row["frame"], row["tick"])
        if edge == "begin":
            if key in pending:
                raise ValueError(f"overlapping trace span: {key}")
            pending[key] = row["ns"]
        else:
            if key not in pending:
                raise ValueError(f"trace span ended without a beginning: {key}")
            start = pending.pop(key)
            if start >= first_ns and row["ns"] <= last_ns:
                samples.setdefault(kind, []).append(row["ns"] - start)
    if any(first_ns <= start <= last_ns for start in pending.values()):
        raise ValueError("incomplete trace span in the scored window")
    return {kind: distribution(values) for kind, values in sorted(samples.items())}


def observe_state(trace, name, first_ns, last_ns):
    changes = [row for row in trace if row["event"] == name and row["ns"] <= last_ns]
    earlier = [row for row in changes if row["ns"] <= first_ns]
    if not earlier:
        return []
    return earlier[-1:] + [row for row in changes if row["ns"] > first_ns]


def score(args):
    trace = read_records(args.trace, TRACE_FIELDS, ("ns", *COUNTER_FIELDS, "arg0", "arg1", "arg2"))
    capture = read_records(args.capture, CAPTURE_FIELDS, CAPTURE_FIELDS)
    if any(a["ns"] > b["ns"] for a, b in adjacent(trace)):
        raise ValueError("trace timestamps are out of order")
    if not trace or trace[-1]["event"] != "trace_stop" or sum(r["event"] == "trace_stop" for r in trace) != 1:
        raise ValueError("trace must end with exactly one trace_stop record")
    if trace[-1]["arg0"]:
        raise ValueError("the Switch trace dropped events")
    if any(a["refresh"] >= b["refresh"] or a["ns"] >= b["ns"] for a, b in adjacent(capture)):
        raise ValueError("capture refresh indices and timestamps must increase")
    window = [row for row in capture if args.first_refresh <= row["refresh"] <= args.last_refresh]
    if len(window) < 2 or (window[0]["refresh"], window[-1]["refresh"]) != (
        args.first_refresh, args.last_refresh
    ):
        raise ValueError("capture must include both declared window boundaries")

    capture_intervals = [b["ns"] - a["ns"] for a, b in adjacent(window)]
    nominal_ns = 1e9 / args.refresh_hz
    capture_index_gaps = sum(b["refresh"] - a["refresh"] - 1 for a, b in adjacent(window))
    capture_timing_gaps = sum(abs(delta - nominal_ns) > nominal_ns * 0.25 for delta in capture_intervals)
    if capture_index_gaps or capture_timing_gaps:
        raise ValueError(
            f"inconclusive capture: {capture_index_gaps} missing refresh indices, "
            f"{capture_timing_gaps} irregular capture intervals"
        )

    displayed = [row["frame"] for row in window]
    repeats = sum(b == a for a, b in zip(displayed, displayed[1:]))
    jumps = sum(max(0, b - a - 1) for a, b in zip(displayed, displayed[1:]))
    if displayed[0] == 0 or any(a > b for a, b in zip(displayed, displayed[1:])):
        raise ValueError("the capture contains an uninitialized or backward frame identity")

    selected = set(displayed)
    event_order = ("frame_begin", "fast3d_begin", "fast3d_end", "present_begin", "present_end", "frame_end")
    observed_events = {frame: {} for frame in selected}
    for row in trace:
        frame = row["frame"]
        event = row["event"]
        if frame in selected and event in event_order:
            if event in observed_events[frame]:
                raise ValueError(f"frame {frame} has multiple {event} records")
            observed_events[frame][event] = row
    for frame, events in observed_events.items():
        if tuple(events) != event_order:
            raise ValueError(f"frame {frame} lacks ordered render, Fast3D or present boundaries")
        identity = (events["frame_begin"]["tick"], events["frame_begin"]["phase"])
        if any((row["tick"], row["phase"]) != identity for row in events.values()):
            raise ValueError(f"frame {frame} changes tick or phase within its render boundaries")

    issues = []
    observed_hz = (len(window) - 1) * 1e9 / (window[-1]["ns"] - window[0]["ns"])
    if abs(observed_hz - args.refresh_hz) > 0.25:
        issues.append("capture duration does not match the declared refresh rate")
    distinct = [observed_events[frame]["frame_begin"] for frame in dict.fromkeys(displayed)]
    if any(observed_events[a["frame"]]["frame_end"]["ns"] > b["ns"] for a, b in adjacent(distinct)):
        raise ValueError("captured identities disagree with device render order")
    present_times = [observed_events[frame]["present_end"]["ns"] for frame in (displayed[0], displayed[-1])]
    capture_span = window[-1]["ns"] - window[0]["ns"]
    if abs((present_times[1] - present_times[0]) - capture_span) > ENDPOINT_TOLERANCE_NS:
        issues.append("device and display elapsed times disagree by more than 100 ms")
    phase_errors = sum(row["tick"] == 0 or row["phase"] not in ("midpoint", "key") for row in distinct)
    for a, b in adjacent(distinct):
        if a["frame"] + 1 != b["frame"]:
            continue
        expected = ("key", a["tick"]) if a["phase"] == "midpoint" else ("midpoint", a["tick"] + 1)
        phase_errors += (b["phase"], b["tick"]) != expected
    before_first = distinct[0]["ns"]
    last_ns = observed_events[displayed[-1]]["frame_end"]["ns"]
    tick_order = ("logic_begin", "logic_end", "interp_begin", "interp_end")
    tick_times = {}
    for row in distinct:
        tick_times.setdefault(row["tick"], row["ns"])
    tick_events = {tick: [] for tick in tick_times}
    for row in trace:
        if row["tick"] in tick_events and row["event"] in tick_order:
            tick_events[row["tick"]].append(row)
    for tick, events in tick_events.items():
        if (tuple(row["event"] for row in events) != tick_order or
                any(row["frame"] != 0 or row["phase"] != "none" for row in events) or
                events[-1]["ns"] > tick_times[tick]):
            raise ValueError(f"game tick {tick} lacks the expected logic and midpoint timing records")
        if any((row["arg0"], row["arg1"]) != (30, 60) for row in events[2:]):
            raise ValueError(f"game tick {tick} did not interpolate at the expected 30/60 midpoint")
    for a, b in adjacent(distinct):
        if a["tick"] != b["tick"] and (
            tick_events[b["tick"]][0]["ns"] < observed_events[a["frame"]]["frame_end"]["ns"]
        ):
            raise ValueError("a later logic tick began before the previous tick finished rendering")
    first_ns = tick_events[distinct[0]["tick"]][0]["ns"]

    sizes = {}
    for name in ("internal", "output", "viewport"):
        rows = observe_state(trace, name, before_first, last_ns)
        values = sorted({(row["arg0"], row["arg1"]) for row in rows})
        sizes[name] = values
        if values != [args.size]:
            issues.append(f"{name} dimensions did not remain at {args.size[0]}x{args.size[1]}")

    clocks = observe_state(trace, "clocks", before_first, last_ns)
    clock_values = sorted({(row["arg0"], row["arg1"], row["arg2"]) for row in clocks})
    if not clocks or any(value not in args.stock_clocks for value in clock_values):
        issues.append("clock samples do not establish the declared stock profiles")
    else:
        times = [clocks[0]["ns"], before_first]
        times.extend(row["ns"] for row in clocks[1:])
        times.append(last_ns)
        if max(b - a for a, b in zip(times, times[1:])) > 1_500_000_000:
            issues.append("clock samples leave a gap longer than 1.5 seconds")

    if repeats or jumps:
        issues.append("displayed frame sequence lost refreshes or skipped render identities")
    if phase_errors:
        issues.append("displayed frames do not alternate midpoint and key at one pair per game tick")

    spans = producer_spans(trace, first_ns, last_ns)
    for name in ("logic", "interp", "fast3d", "frame", "present"):
        if name not in spans:
            issues.append(f"missing complete {name} timing spans")
    minimum_refreshes = math.ceil(args.seconds * args.refresh_hz)
    if len(window) - 1 < minimum_refreshes:
        issues.append(f"capture spans fewer than {minimum_refreshes} declared refresh intervals")
    displayed_updates = [row for i, row in enumerate(window) if i == 0 or row["frame"] != window[i - 1]["frame"]]
    displayed_intervals = [b["ns"] - a["ns"] for a, b in adjacent(displayed_updates)]
    return {
        "result": "pass" if not issues else "fail",
        "issues": issues,
        "refresh_hz_declared": args.refresh_hz,
        "refresh_hz_observed": observed_hz,
        "refreshes": len(window),
        "refresh_window": [args.first_refresh, args.last_refresh],
        "frame_range": [displayed[0], displayed[-1]],
        "repeated_display_refreshes": repeats,
        "skipped_render_identities": jumps,
        "phase_errors": phase_errors,
        "observed_dimensions": sizes,
        "observed_clocks_hz": clock_values,
        "capture_intervals": distribution(capture_intervals),
        "displayed_frame_intervals": distribution(displayed_intervals),
        "producer_spans": spans,
        "shader_events": {
            name: sum(row["event"] == name and first_ns <= row["ns"] <= last_ns for row in trace)
            for name in ("shader_hit", "shader_miss", "shader_unavailable")
        },
        "trace_sha256": hashlib.sha256(args.trace.read_bytes()).hexdigest(),
        "capture_sha256": hashlib.sha256(args.capture.read_bytes()).hexdigest(),
    }


def integer_tuple(text, separator, count):
    try:
        values = tuple(int(value) for value in text.split(separator))
    except ValueError as error:
        raise argparse.ArgumentTypeError("expected positive integers") from error
    if len(values) != count or any(value <= 0 for value in values):
        raise argparse.ArgumentTypeError(f"expected {count} positive integers separated by {separator}")
    return values


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("capture", type=Path)
    parser.add_argument("--first-refresh", required=True, type=int)
    parser.add_argument("--last-refresh", required=True, type=int)
    parser.add_argument("--size", required=True, type=lambda value: integer_tuple(value, "x", 2))
    parser.add_argument("--stock-clocks", required=True, action="append",
                        type=lambda value: integer_tuple(value, ",", 3), metavar="CPU,GPU,EMC")
    parser.add_argument("--refresh-hz", type=float, default=60.0)
    parser.add_argument("--seconds", type=float, default=30.0)
    args = parser.parse_args()
    if not (59.0 <= args.refresh_hz <= 61.0 and math.isfinite(args.seconds) and args.seconds > 0):
        parser.error("supply a refresh rate near 60 Hz and a positive duration")
    try:
        report = score(args)
    except (OSError, ValueError, csv.Error) as error:
        print(f"Inconclusive: {error}", file=sys.stderr)
        return 2
    print(json.dumps(report, indent=2))
    return 0 if report["result"] == "pass" else 1


if __name__ == "__main__":
    sys.exit(main())
