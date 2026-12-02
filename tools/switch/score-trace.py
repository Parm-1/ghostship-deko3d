#!/usr/bin/env python3
"""Profile a Ghostship Switch trace or score a synchronized display-capture window."""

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


def producer_intervals(trace, strict=False):
    pending = {}
    intervals = {}
    for row in trace:
        kind, separator, edge = row["event"].rpartition("_")
        if not separator or edge not in ("begin", "end"):
            continue
        key = (kind, row["frame"], row["tick"])
        if edge == "begin":
            if key in pending:
                raise ValueError(f"overlapping trace span: {key}")
            pending[key] = row
        else:
            if key not in pending:
                raise ValueError(f"trace span ended without a beginning: {key}")
            start = pending.pop(key)
            if strict and start["phase"] != row["phase"]:
                raise ValueError(f"trace span changed phase: {key}")
            if kind == "fence" and (
                (start["arg0"], start["arg1"]) != (row["arg0"], row["arg1"])
                or row["arg1"] not in (0, 1)
            ):
                raise ValueError(f"fence span has inconsistent slot or reason: {key}")
            if strict and kind.startswith("shader_") and (
                (start["arg0"], start["arg1"]) != (row["arg0"], row["arg1"])
                or row["arg1"] not in (0, 1, 2)
            ):
                raise ValueError(f"shader span has inconsistent key or stage: {key}")
            if strict and kind == "shader_compile" and row["arg2"] not in (0, 1):
                raise ValueError(f"shader compile has invalid success flag: {key}")
            intervals.setdefault(kind, []).append((start, row))
    return intervals, pending


def summarize_intervals(intervals, first_ns, last_ns):
    samples = {}
    for kind, pairs in intervals.items():
        durations = [end["ns"] - start["ns"] for start, end in pairs
                     if first_ns <= start["ns"] and end["ns"] <= last_ns]
        if durations:
            samples[kind] = distribution(durations)
    return dict(sorted(samples.items()))


def window_intervals(trace, first_ns, last_ns, strict=False):
    intervals, pending = producer_intervals(trace, strict=strict)
    if any(first_ns <= start["ns"] <= last_ns for start in pending.values()):
        raise ValueError("incomplete trace span in the scored window")
    return intervals, pending


def observe_state(trace, name, first_ns, last_ns, allow_uninitialized=False):
    changes = [row for row in trace if row["event"] == name and row["ns"] <= last_ns]
    earlier = [row for row in changes if row["ns"] <= first_ns]
    if not earlier and not allow_uninitialized:
        return []
    return earlier[-1:] + [row for row in changes if row["ns"] > first_ns]


def validate_trace(trace):
    if any(a["ns"] > b["ns"] for a, b in adjacent(trace)):
        raise ValueError("trace timestamps are out of order")
    if not trace or trace[-1]["event"] != "trace_stop" or sum(r["event"] == "trace_stop" for r in trace) != 1:
        raise ValueError("trace must end with exactly one trace_stop record")
    if trace[-1]["arg0"]:
        raise ValueError("the Switch trace dropped events")


def validate_shader_workers(intervals):
    # The render thread queues just one deko3d compile job at a time, waits,
    # then writes the worker's timestamps into the same shader/frame identity.
    workers = [(start, end) for start, end in intervals.get("shader_compile", []) if start["arg1"] != 0]
    waits = intervals.get("shader_wait", [])
    if len(workers) != len(waits):
        raise ValueError("expected one deko3d shader worker span per render-thread wait")
    if any(a_end["ns"] > b["ns"] for (_, a_end), (b, _) in adjacent(waits)):
        raise ValueError("deko3d shader waits overlap on the render thread")
    identity = ("frame", "tick", "phase", "arg0", "arg1")
    for (worker, worker_end), (wait, wait_end) in zip(workers, waits):
        if (any(worker[field] != wait[field] for field in identity)
                or not wait["ns"] <= worker["ns"] <= worker_end["ns"] <= wait_end["ns"]):
            raise ValueError("deko3d shader worker lacks a containing wait with the same shader and frame identity")


def summarize_fast3d_dispatch(trace, intervals, pending, first_ns, last_ns, mode):
    required_mode = {"weak": 0, "lease": 1}[mode]
    old_events = ("fast3d_weak_lookup_work", "fast3d_weak_clock_pairs")
    if any(row["event"] in old_events for row in trace):
        raise ValueError("the older per-lookup Fast3D probe does not report dispatch modes")

    all_fast3d = intervals.get("fast3d", [])
    fast3d = {start["frame"]: (start, end) for start, end in all_fast3d}
    if len(fast3d) != len(all_fast3d):
        raise ValueError("multiple Fast3D spans share one render frame identity")
    complete_fast3d = {frame for frame, (start, end) in fast3d.items()
                      if first_ns <= start["ns"] and end["ns"] <= last_ns}
    all_render_frames = intervals.get("frame", [])
    # A complete render frame must have its Fast3D records. Also retain a
    # complete Fast3D span when a segmented window cuts the outer render frame.
    scored_frames = complete_fast3d | {
        start["frame"] for start, end in all_render_frames
        if first_ns <= start["ns"] and end["ns"] <= last_ns
    }
    if not scored_frames:
        raise ValueError("the scored window has no complete render or Fast3D spans")
    render_frames = {}
    for start, end in all_render_frames:
        frame = start["frame"]
        if frame in scored_frames:
            if frame in render_frames:
                raise ValueError(f"multiple render frame spans for Fast3D frame {frame}")
            render_frames[frame] = (start, end)

    def enclosed(start, end, span):
        if span is None:
            return False
        outer_start, outer_end = span
        return ((start["frame"], start["tick"], start["phase"]) ==
                (outer_start["frame"], outer_start["tick"], outer_start["phase"])
                and outer_start["ns"] <= start["ns"] <= end["ns"] <= outer_end["ns"])

    selected = {}
    for frame in sorted(scored_frames):
        if frame not in complete_fast3d:
            raise ValueError(f"missing complete Fast3D span for render frame {frame}")
        start, end = fast3d[frame]
        if (not frame or start["phase"] not in ("none", "midpoint", "key")
                or (start["tick"] == 0) != (start["phase"] == "none")):
            raise ValueError(f"invalid Fast3D dispatch render identity or phase: {frame}")
        if not enclosed(start, end, render_frames.get(frame)):
            raise ValueError(f"Fast3D dispatch span lacks an enclosing render frame: {frame}")
        selected[frame] = (start, end)

    dispatch = {}
    for row in trace:
        if row["event"] != "fast3d_dispatch_work":
            continue
        frame = row["frame"]
        if frame not in selected:
            if first_ns <= row["ns"] <= last_ns and not enclosed(row, row, fast3d.get(frame)):
                raise ValueError(f"Fast3D dispatch row lacks an enclosing Fast3D span: {frame}")
            continue
        if frame in dispatch:
            raise ValueError(f"multiple Fast3D dispatch rows for frame {frame}")
        if row["arg2"] != required_mode:
            raise ValueError(f"Fast3D dispatch frame {frame} reports mode {row['arg2']}, expected {mode}")
        if (not row["arg0"] or not row["arg1"] or not enclosed(row, row, selected[frame])
                or row["ns"] - row["arg1"] < selected[frame][0]["ns"]):
            raise ValueError(f"invalid Fast3D dispatch work for frame {frame}")
        dispatch[frame] = row
    if selected.keys() != dispatch.keys():
        missing = next(frame for frame in selected if frame not in dispatch)
        raise ValueError(f"missing Fast3D dispatch work for frame {missing}")

    if any(kind == "fence" and frame in selected and start["arg1"] == 0
           for (kind, frame, _), start in pending.items()):
        raise ValueError("incomplete normal slot fence in a scored Fast3D frame")
    first_fast3d_ns = min(start["ns"] for start, _ in all_fast3d)
    slot_waits = {}
    for start, end in intervals.get("fence", []):
        if start["arg1"] != 0:
            continue
        frame = start["frame"]
        if frame not in selected:
            # RunGuiOnly can retire a slot before the first game frame.
            if (frame, start["tick"], start["phase"]) == (0, 0, "none") and end["ns"] <= first_fast3d_ns:
                continue
            if (start["ns"] <= last_ns and end["ns"] >= first_ns
                    and not enclosed(start, end, fast3d.get(frame))):
                raise ValueError(f"normal slot fence lacks an enclosing Fast3D span: {frame}")
            continue
        row = dispatch[frame]
        if (frame in slot_waits or start["arg0"] not in (0, 1) or start["arg2"] or end["arg2"]
                or not enclosed(start, end, selected[frame])
                or end["ns"] > row["ns"] - row["arg1"]):
            raise ValueError(f"invalid normal slot fence for Fast3D frame {frame}")
        slot_waits[frame] = end["ns"] - start["ns"]

    commands = [row["arg0"] for row in dispatch.values()]
    return {
        "mode": mode,
        "frames": len(selected),
        "commands_per_frame": {"min": min(commands), "max": max(commands)},
        "dispatch_loop": distribution([row["arg1"] for row in dispatch.values()]),
        "frames_with_normal_slot_wait": len(slot_waits),
        "normal_slot_wait": distribution([slot_waits.get(frame, 0) for frame in selected]),
        "fast3d_outside_normal_slot_wait": distribution([
            end["ns"] - start["ns"] - slot_waits.get(frame, 0)
            for frame, (start, end) in selected.items()
        ]),
    }


def profile_trace(args):
    trace = read_records(args.trace, TRACE_FIELDS, ("ns", *COUNTER_FIELDS, "arg0", "arg1", "arg2"))
    validate_trace(trace)
    start = trace[0]
    if (start["event"] != "trace_start" or start["arg0"] != 1
            or sum(row["event"] == "trace_start" for row in trace) != 1):
        raise ValueError("expected exactly one version-1 trace_start at the beginning")
    first_ns = start["ns"] if args.first_ns is None else args.first_ns
    last_ns = trace[-1]["ns"] if args.last_ns is None else args.last_ns
    if not start["ns"] <= first_ns < last_ns <= trace[-1]["ns"]:
        raise ValueError("profile window must have positive duration within the recorded trace")

    intervals, pending = producer_intervals(trace, strict=True)
    if pending:
        raise ValueError(f"incomplete trace span: {next(iter(pending))}")
    validate_shader_workers(intervals)
    if any(row["phase"] not in ("none", "midpoint", "key") for row in trace):
        raise ValueError("unrecognized trace phase")
    frames = intervals.get("frame", [])
    if any(frame["frame"] == 0 or (frame["tick"] == 0) != (frame["phase"] == "none")
           for frame, _ in frames):
        raise ValueError("invalid render frame identity or phase")
    if any(a["frame"] + 1 != b["frame"] or a_end["ns"] > b["ns"] or a["tick"] > b["tick"]
           for (a, a_end), (b, _) in adjacent(frames)):
        raise ValueError("producer render frame identities have a gap or disagree with render order")
    fast3d = {start["frame"]: (start, end) for start, end in intervals.get("fast3d", [])}
    if len(fast3d) != len(frames) or len(fast3d) != len(intervals.get("fast3d", [])):
        raise ValueError("expected one Fast3D span per rendered frame")
    for frame, frame_end in frames:
        fast_start, fast_end = fast3d.get(frame["frame"], (None, None))
        if (fast_start is None
                or (fast_start["tick"], fast_start["phase"]) != (frame["tick"], frame["phase"])
                or not frame["ns"] <= fast_start["ns"] <= fast_end["ns"] <= frame_end["ns"]):
            raise ValueError(f"Fast3D span does not belong to frame {frame['frame']}")

    texture_imports = {}
    for row in trace:
        if row["event"] != "texture_import_work":
            continue
        frame_id = row["frame"]
        span = fast3d.get(frame_id)
        count, total_ns, slowest_ns = row["arg0"], row["arg1"], row["arg2"]
        if (frame_id in texture_imports or not span
                or (row["tick"], row["phase"]) != (span[0]["tick"], span[0]["phase"])
                or not span[0]["ns"] <= row["ns"] <= span[1]["ns"]
                or slowest_ns > total_ns or (not count and total_ns)
                or (count == 1 and slowest_ns != total_ns)):
            raise ValueError(f"invalid texture import work for frame {frame_id}")
        texture_imports[frame_id] = row
    if texture_imports and texture_imports.keys() != fast3d.keys():
        raise ValueError("expected one texture import work row per Fast3D span")

    first_game_ns = min((pairs[0][0]["ns"] for kind in ("logic", "frame")
                         if (pairs := intervals.get(kind))), default=trace[-1]["ns"])
    frame_bounds = {start["frame"]: (start, end) for start, end in frames}
    presented = set()
    for present, present_end in intervals.get("present", []):
        frame_id = present["frame"]
        if present["arg0"] != present_end["arg0"]:
            raise ValueError(f"present span changed swapchain slot: {frame_id}")
        # RunExtract presents its startup UI directly through EndFrame before
        # gameplay starts, without creating a producer render-frame identity.
        if frame_id == present["tick"] == 0 and present["phase"] == "none" and present_end["ns"] <= first_game_ns:
            continue
        if frame_id not in frame_bounds or frame_id in presented:
            raise ValueError(f"present span has a missing or duplicate render frame: {frame_id}")
        frame, frame_end = frame_bounds[frame_id]
        if ((present["tick"], present["phase"]) != (frame["tick"], frame["phase"])
                or not fast3d[frame_id][1]["ns"] <= present["ns"] <= present_end["ns"] <= frame_end["ns"]):
            raise ValueError(f"present span does not belong to frame {frame_id}")
        presented.add(frame_id)

    spans = summarize_intervals(intervals, first_ns, last_ns)
    if not spans:
        raise ValueError("profile window contains no complete timing spans")
    window = [row for row in trace if first_ns <= row["ns"] <= last_ns]
    import_window = [row for frame_id, row in texture_imports.items()
                     if first_ns <= fast3d[frame_id][0]["ns"] and fast3d[frame_id][1]["ns"] <= last_ns]
    clocks = observe_state(trace, "clocks", first_ns, last_ns, allow_uninitialized=True)
    if any((row["frame"], row["tick"], row["phase"]) != (0, 0, "none") for row in clocks):
        raise ValueError("clock sample carries a render frame or game tick identity")

    shader_compiles = {}
    for stage, name in enumerate(("opengl_program", "deko3d_vertex", "deko3d_fragment")):
        pairs = [(a, b) for a, b in intervals.get("shader_compile", [])
                 if a["arg1"] == stage and first_ns <= a["ns"] and b["ns"] <= last_ns]
        if pairs:
            shader_compiles[name] = {
                "timing": distribution([b["ns"] - a["ns"] for a, b in pairs]),
                "failed": sum(b["arg2"] == 0 for _, b in pairs),
            }
    report = {
        "result": "profile_only",
        "timing_limits": [
            "Producer wall-clock spans include nested work and waits. Do not add their durations.",
            "OpenGL shader and program creation is timed on the render thread. Deko3d shader_compile times the "
            "worker inside the render thread's shader_wait.",
            "Submit, acquire, queue, fence and present spans time CPU calls, including waits, "
            "and do not measure GPU execution or physical presentation.",
        ],
        "physical_display_measured": False,
        "calibrated_gpu_time_available": False,
        "window_ns": [first_ns, last_ns],
        "producer_spans": spans,
        "spans_cut_by_window": {
            kind: count for kind, pairs in sorted(intervals.items())
            if (count := sum(a["ns"] <= last_ns and b["ns"] >= first_ns and
                             (a["ns"] < first_ns or b["ns"] > last_ns) for a, b in pairs))
        },
        "producer_frame_skips": {
            "not_ready": sum(row["event"] == "frame_skip" and row["arg0"] == 1 for row in window),
            "hidden": sum(row["event"] == "frame_skip" and row["arg0"] == 2 for row in window),
        },
        "shader_events": {name: sum(row["event"] == name for row in window)
                          for name in ("shader_hit", "shader_miss", "shader_unavailable")},
        "shader_compile_stages": shader_compiles,
        "texture_import_work": {
            "frames": len(import_window),
            "frames_with_imports": sum(row["arg0"] > 0 for row in import_window),
            "imports": sum(row["arg0"] for row in import_window),
            "per_frame_total": distribution([row["arg1"] for row in import_window]),
            "slowest_import_ms": max((row["arg2"] for row in import_window), default=0) / 1e6,
        } if texture_imports else None,
        "observed_dimensions": {
            name: sorted({(row["arg0"], row["arg1"]) for row in
                          observe_state(trace, name, first_ns, last_ns, allow_uninitialized=True)})
            for name in ("internal", "output", "viewport")
        },
        "horizon_service_clock_samples": [
            {"ns": row["ns"], "cpu_hz": row["arg0"], "gpu_hz": row["arg1"], "emc_hz": row["arg2"]}
            for row in clocks
        ],
        "clock_sampler_errors": [row["arg0"] for row in trace
                                 if row["event"] == "clock_sampler_error" and row["ns"] <= last_ns],
        "trace_sha256": hashlib.sha256(args.trace.read_bytes()).hexdigest(),
    }
    if args.fast3d_dispatch_mode is not None:
        report["fast3d_dispatch_work"] = summarize_fast3d_dispatch(
            trace, intervals, pending, first_ns, last_ns, args.fast3d_dispatch_mode
        )
    return report


def score(args):
    trace = read_records(args.trace, TRACE_FIELDS, ("ns", *COUNTER_FIELDS, "arg0", "arg1", "arg2"))
    capture = read_records(args.capture, CAPTURE_FIELDS, CAPTURE_FIELDS)
    validate_trace(trace)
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

    intervals, pending = window_intervals(trace, first_ns, last_ns, strict=args.fast3d_dispatch_mode is not None)
    spans = summarize_intervals(intervals, first_ns, last_ns)
    for name in ("logic", "interp", "fast3d", "frame", "present"):
        if name not in spans:
            issues.append(f"missing complete {name} timing spans")
    minimum_refreshes = math.ceil(args.seconds * args.refresh_hz)
    if len(window) - 1 < minimum_refreshes:
        issues.append(f"capture spans fewer than {minimum_refreshes} declared refresh intervals")
    displayed_updates = [row for i, row in enumerate(window) if i == 0 or row["frame"] != window[i - 1]["frame"]]
    displayed_intervals = [b["ns"] - a["ns"] for a, b in adjacent(displayed_updates)]
    report = {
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
    if args.fast3d_dispatch_mode is not None:
        report["fast3d_dispatch_work"] = summarize_fast3d_dispatch(
            trace, intervals, pending, first_ns, last_ns, args.fast3d_dispatch_mode
        )
    return report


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
    parser.add_argument("capture", type=Path, nargs="?")
    parser.add_argument("--trace-only", action="store_true", help="report device timing without scoring display cadence")
    parser.add_argument("--fast3d-dispatch-mode", choices=("weak", "lease"),
                        help="require this diagnostic dispatch mode throughout the scored producer window")
    parser.add_argument("--first-ns", type=int, help="first timestamp for trace-only profiling (default: trace start)")
    parser.add_argument("--last-ns", type=int, help="last timestamp for trace-only profiling (default: trace stop)")
    parser.add_argument("--first-refresh", type=int)
    parser.add_argument("--last-refresh", type=int)
    parser.add_argument("--size", type=lambda value: integer_tuple(value, "x", 2))
    parser.add_argument("--stock-clocks", action="append",
                        type=lambda value: integer_tuple(value, ",", 3), metavar="CPU,GPU,EMC")
    parser.add_argument("--refresh-hz", type=float)
    parser.add_argument("--seconds", type=float)
    args = parser.parse_args()
    display_required = (args.capture, args.first_refresh, args.last_refresh, args.size, args.stock_clocks)
    if args.trace_only:
        if any(value is not None for value in (*display_required, args.refresh_hz, args.seconds)):
            parser.error("--trace-only does not accept capture or display scoring arguments")
    else:
        if any(value is None for value in display_required):
            parser.error("display scoring requires capture, --first-refresh, --last-refresh, --size and --stock-clocks")
        if args.first_ns is not None or args.last_ns is not None:
            parser.error("--first-ns and --last-ns require --trace-only")
        args.refresh_hz = 60.0 if args.refresh_hz is None else args.refresh_hz
        args.seconds = 30.0 if args.seconds is None else args.seconds
        if not (59.0 <= args.refresh_hz <= 61.0 and math.isfinite(args.seconds) and args.seconds > 0):
            parser.error("supply a refresh rate near 60 Hz and a positive duration")
    try:
        report = profile_trace(args) if args.trace_only else score(args)
    except (OSError, ValueError, csv.Error) as error:
        print(f"Inconclusive: {error}", file=sys.stderr)
        return 2
    print(json.dumps(report, indent=2))
    return 0 if args.trace_only or report["result"] == "pass" else 1


if __name__ == "__main__":
    sys.exit(main())
