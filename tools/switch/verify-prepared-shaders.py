"""Report built-in shader coverage from a cold replay of an embedded bundle."""

import argparse
import json
import runpy
from pathlib import Path

FORMAT = runpy.run_path(str(Path(__file__).with_name("generate-prepared-shaders.py")))
RECORDER = runpy.run_path(str(Path(__file__).with_name("record-shader-capture.py")))
HEADER = FORMAT["HEADER"]
PROGRAM = FORMAT["PROGRAM"]
IMGUI_PROGRAM = FORMAT["IMGUI_PROGRAM"]


def verify(trace, required, program_stages):
    raw = trace.read_bytes()
    magic, version, record_bytes, frequency = HEADER.unpack_from(raw)
    if (magic, version, record_bytes) != (b"GSDSHAD\0", 1, PROGRAM.size) or not frequency:
        raise ValueError("Unsupported shader witness")
    body = raw[HEADER.size:]
    if not body or len(body) % record_bytes:
        raise ValueError("Empty or incomplete shader witness")
    expected = set(required)
    seen, missed = set(), []
    custom = 0
    fixed = 0
    for row in PROGRAM.iter_unpack(body):
        id0, id1, _, _, build_vs, build_fs, _, _, slot, case, valid = row[:11]
        if case not in (0, 1) or valid != 1 or (slot == 65535 and (id0, id1) != IMGUI_PROGRAM):
            raise ValueError("Overflow, invalid program, or unsupported capture mode")
        if (id1 >> 25) & 0xFFFF != 0xFFFF:
            custom += 1
            continue
        fixed += (id0, id1) == IMGUI_PROGRAM
        program = f"{id0:016x}:{id1:016x}"
        seen.add(program)
        for role, (stage, start) in enumerate((("vertex", 11), ("fragment", 18))):
            key, _, path_ticks, disk_ticks, compile_ticks, size, flags = row[start:start + 7]
            if not size or flags & ~255:
                raise ValueError(f"Invalid stage receipt for {program}")
            if flags == (64 | 128):
                if any((path_ticks, disk_ticks, compile_ticks, build_vs, build_fs)):
                    raise ValueError(f"Contradictory embedded stage receipt for {program}")
                if program not in program_stages or program_stages[program][role] != {
                        "key": f"{key:016x}", "size": size}:
                    raise ValueError(f"Embedded stage does not match the generated table for {program}")
            else:
                missed.append({"program": program, "stage": stage, "key": f"{key:016x}", "flags": flags})
    return {"observed_builtin_programs": len(seen), "imgui_program_creations": fixed, "custom_program_creations": custom,
            "unobserved_expected_programs": sorted(expected - seen),
            "unexpected_programs": sorted(seen - expected), "unprepared_stages": missed}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("bundle_report", type=Path)
    parser.add_argument("--route", required=True)
    args = parser.parse_args()
    report = json.loads(args.bundle_report.read_text())
    expected = set(report["routes"][args.route])
    areas = report.get("rendered_areas", {}).get(args.route)
    if areas:
        RECORDER["rendered_area_sequence"](args.trace.parent, [tuple(pair) for pair in areas], args.trace.parent)
    if report.get("imgui_included", False):
        expected.add("ffffffffffffffff:ffffffffffffffff")
    result = verify(args.trace, expected, report["program_stages"])
    print(json.dumps(result, indent=2))
    if not result["observed_builtin_programs"] or any(result[k] for k in
            ("unobserved_expected_programs", "unexpected_programs", "unprepared_stages")):
        raise SystemExit(1)
