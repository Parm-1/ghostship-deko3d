#!/usr/bin/env python3
"""Join a sampled GPU report to its frame-slot wait and expose raw counter order."""

import argparse
from bisect import bisect_right
from collections import Counter
from hashlib import sha256
import json
from pathlib import Path
import runpy
import sys


trace_tools = runpy.run_path(str(Path(__file__).with_name("score-trace.py")))
SENTINEL = (1 << 64) - 1
TERMINAL = {
    "gpu_probe_report", "gpu_probe_split", "gpu_probe_fence_failure",
    "gpu_probe_abandoned", "gpu_probe_bad_reuse",
}


def require(condition, message, index):
    if not condition:
        raise ValueError(f"GPU probe {index}: {message}")


def identity(row):
    return row["frame"], row["tick"], row["phase"]


def validate_frame(row, spans):
    frame, tick, phase = identity(row)
    index = row["arg0"]
    require(phase in ("none", "midpoint", "key") and (frame or phase == "none"),
            "invalid frame phase", index)
    if frame:
        span = spans.get((frame, tick, phase))
        require(span is not None and span[0] <= row["ns"] <= span[1],
                "sample is outside its captured render frame", index)


def classify(sample, probe, last):
    if sample["retire_reason"] == 1:
        return "immediate_readback"
    begin, end = sample["raw_start"], sample["raw_end"]
    if not 0 < begin < end < SENTINEL:
        return "invalid_gpu_report"
    if begin <= last[0] or end <= last[1]:
        return "nonmonotonic_gpu_report"
    last[0], last[1] = begin, end
    if probe is None:
        return "no_pre_wait_clock"
    raw = probe["arg1"]
    if not last[2] < raw < SENTINEL:
        return "invalid_pre_wait_clock"
    last[2] = raw
    sample["raw_pre_wait_clock"] = raw
    sample["pre_wait_query_ns"] = probe["arg2"]
    sample["raw_clock_minus_report_end"] = raw - end
    if (not sample["issuing_frame"] or not sample["collector_frame"]
            or "none" in (sample["issuing_phase"], sample["collector_phase"])):
        return "unmarked_frame"
    if end < raw:
        return "report_end_preceded_clock_read_raw"
    return "raw_order_inconclusive"


def join_wait(row, start, end, issue, probe, acquire_gap):
    index = row["arg0"]
    slot, reason = end["arg0"], end["arg1"]
    require((start["event"], end["event"]) == ("fence_begin", "fence_end"),
            "terminal event lacks its fence", index)
    require(identity(start) == identity(end) == identity(row),
            "fence and collector identities differ", index)
    require(slot == issue["arg1"] and (start["arg0"], start["arg1"]) == (slot, reason),
            "fence slot or reason disagrees with the issue", index)
    require(issue["ns"] <= start["ns"] <= end["ns"] <= row["ns"],
            "fence is outside the issue/collection interval", index)
    if reason == 0:
        require(acquire_gap == 1, "sample did not retire on the next reuse of its slot", index)
    if probe is not None:
        require(reason == 0 and identity(probe) == identity(row),
                "pre-wait clock has the wrong retirement identity", index)
        require(issue["ns"] <= probe["ns"] <= probe["ns"] + probe["arg2"] <= start["ns"],
                "pre-wait clock bracket overlaps or follows the fence", index)
    return {"retire_reason": reason, "fence_wait_ns": end["ns"] - start["ns"]}


def score(rows, first_ns, last_ns):
    trace_tools["validate_trace"](rows)
    intervals, _ = trace_tools["producer_intervals"](rows, strict=True)
    frame_intervals = intervals.get("frame", ())
    frames = {identity(a): (a["ns"], b["ns"]) for a, b in frame_intervals}
    if len(frames) != len(frame_intervals):
        raise ValueError("duplicate render frame interval")
    render = [row for row in rows if row["event"] not in ("clocks", "clock_sampler_error")]
    config = {}
    discontinuities = []
    for row in rows:
        name = row["event"]
        if name == "queue_idle_begin" and row["arg0"] == 1:
            discontinuities.append(row["ns"])
        if name in ("internal", "output", "viewport", "clocks"):
            value = row["arg0"], row["arg1"], row["arg2"]
            if name in config and config[name] != value:
                discontinuities.append(row["ns"])
            config[name] = value

    issued, clocks, retired = {}, {}, {}
    acquires = 0
    previous = {}
    last = [0, 0, 0]
    pre_wait_present = any(row["event"] == "gpu_probe_before_wait" for row in render)
    failed = False
    for i, row in enumerate(render):
        name, index = row["event"], row["arg0"]
        if name == "acquire_end":
            acquires += 1
        if name == "fence_end":
            previous = row
        if name == "gpu_probe_issue":
            validate_frame(row, frames)
            require(not failed or not pre_wait_present, "issued after a failed fence", index)
            require(index % 31 == 0 and row["arg1"] == index % 2 and row["arg2"] == 0,
                    "issue has invalid stride, slot or reserved data", index)
            preceding = i - 1
            if preceding >= 0 and render[preceding]["event"] == "output":
                preceding -= 1
            require(index not in issued and preceding >= 0 and render[preceding]["event"] == "acquire_end"
                    and identity(render[preceding]) == identity(row), "duplicate or misaligned issue", index)
            issued[index] = row, acquires
        if name == "gpu_probe_before_wait":
            validate_frame(row, frames)
            require(index in issued and index not in retired and index not in clocks,
                    "pre-wait clock has no unique pending issue", index)
            clocks[index] = i, row
        if name not in TERMINAL:
            continue

        validate_frame(row, frames)
        require(index in issued and index not in retired, "duplicate retirement or missing issue", index)
        issue, acquired = issued[index]
        require(issue["ns"] <= row["ns"], "retirement precedes issue", index)
        clock_index, clock = clocks.get(index, (-1, None))
        sample = {"renderer_index": index, "issuing_frame": issue["frame"],
                  "issuing_tick": issue["tick"], "issuing_phase": issue["phase"],
                  "collector_frame": row["frame"], "collector_tick": row["tick"],
                  "collector_phase": row["phase"], "slot": issue["arg1"],
                  "issue_ns": issue["ns"], "collector_ns": row["ns"]}
        classification = name.removeprefix("gpu_probe_")
        if name in ("gpu_probe_report", "gpu_probe_fence_failure"):
            require(i >= 2, "missing fence endpoints", index)
            require(clock is None or clock_index == i - 3,
                    "pre-wait clock is outside the retirement sequence", index)
            sample.update(join_wait(row, render[i - 2], render[i - 1], issue, clock, acquires - acquired))
            require(clock is not None or sample["retire_reason"] == 1 or not pre_wait_present,
                    "missing pre-wait read in probe-enabled trace", index)
            if name == "gpu_probe_report":
                sample["raw_start"], sample["raw_end"] = row["arg1"], row["arg2"]
                classification = classify(sample, clock, last)
            else:
                require(row["arg1"] != 0 and row["arg2"] == 0, "contradictory failure fields", index)
                failed = True
        else:
            require(clock is None, "pre-wait read has no matching normal retirement", index)
            if name == "gpu_probe_split":
                require(identity(issue) == identity(row) and row["arg1"] == row["arg2"] == 0,
                        "split does not match its issuing frame", index)
            elif name == "gpu_probe_bad_reuse":
                require(row["arg2"] == issue["arg1"] and row["arg1"] != index + 2,
                        "bad-reuse fields describe normal reuse", index)
                require(i + 1 < len(render) and render[i + 1]["event"] == "fence_begin"
                        and identity(render[i + 1]) == identity(row)
                        and (render[i + 1]["arg0"], render[i + 1]["arg1"]) == (issue["arg1"], 0),
                        "bad reuse is outside the normal slot wait", index)
            else:
                require(previous and previous["arg0"] != issue["arg1"]
                        and identity(previous) == identity(row)
                        and row["arg1"] == issue["arg1"] and row["arg2"] != 0,
                        "abandonment does not match a different slot wait", index)
                failed = True
        next_change = bisect_right(discontinuities, issue["ns"])
        if (classification == "report_end_preceded_clock_read_raw"
                and next_change < len(discontinuities)
                and discontinuities[next_change] <= row["ns"]):
            classification = "configuration_changed"
        sample["classification"] = classification
        retired[index] = sample

    tails = sorted(issued.keys() - retired.keys())
    last_frame = max(row["frame"] for row in rows)
    for index in tails:
        require(index not in clocks and issued[index][0]["frame"] >= last_frame - 2,
                "sample disappeared before final trace frames", index)
    samples = [sample for sample in retired.values()
               if first_ns <= sample["issue_ns"] and sample["collector_ns"] <= last_ns]
    return {
        "scope": "Raw ordered counters. Physical conclusions require same-clock qualification on the V1.",
        "issues_in_trace": len(issued), "unfinished_tail_indices": tails,
        "complete_samples_in_window": len(samples),
        "classifications": dict(sorted(Counter(row["classification"] for row in samples).items())),
        "samples": samples,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--first-ns", type=int, default=0)
    parser.add_argument("--last-ns", type=int, default=SENTINEL)
    args = parser.parse_args()
    if not 0 <= args.first_ns <= args.last_ns:
        parser.error("expected an ordered nonnegative window")
    try:
        fields = trace_tools["TRACE_FIELDS"]
        rows = trace_tools["read_records"](args.trace, fields, ("ns", "frame", "tick", "arg0", "arg1", "arg2"))
        result = score(rows, args.first_ns, args.last_ns)
        result["trace_sha256"] = sha256(args.trace.read_bytes()).hexdigest()
    except (OSError, ValueError) as error:
        print(f"Inconclusive: {error}", file=sys.stderr)
        return 2
    print(json.dumps(result, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
