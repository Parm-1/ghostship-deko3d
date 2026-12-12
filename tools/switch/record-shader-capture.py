"""Record a closed Switch replay as an input to the prepared shader generator."""

import argparse
import hashlib
import json
import os
import re
import struct
from pathlib import Path

PHASE_HEADER = struct.Struct("<8sIIQ")
PHASE_ROW = struct.Struct("<QQIIHHIQ")
SLOT_BEGIN = 18
SLOT_SKIPPED = (19, 20)
BEFORE_RUN = 23
AFTER_RUN = 24
SLOT_END = 27


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def rendered_area_sequence(sd, expected, relative_to):
    receipt = sd / "shader-area-receipt.tsv"
    phase = sd / "render96-current-phase.bin"
    raw = phase.read_bytes()
    if len(raw) < PHASE_HEADER.size:
        raise ValueError("Truncated phase header")
    magic, version, width, frequency = PHASE_HEADER.unpack_from(raw)
    body = raw[PHASE_HEADER.size:]
    if (magic, version, width) != (b"GSPHASE\0", 1, PHASE_ROW.size) or not frequency or len(body) % width:
        raise ValueError("Unsupported or incomplete phase witness")
    slots = {}
    rendered = set()
    for _, value, push, schedule, event, slot, detail, _ in PHASE_ROW.iter_unpack(body):
        key = (push, schedule, slot)
        if event == 0:
            raise ValueError("Phase witness overflow")
        if event == SLOT_BEGIN and slot != 65535 and not (detail or value):
            slots[key] = SLOT_BEGIN
        elif event in SLOT_SKIPPED:
            slots.pop(key, None)
        elif event == BEFORE_RUN and slots.get(key) == SLOT_BEGIN:
            slots[key] = BEFORE_RUN
        elif event == AFTER_RUN and slots.get(key) == BEFORE_RUN:
            slots[key] = AFTER_RUN
        elif event == SLOT_END:
            if detail == 1 and value == 0 and slots.get(key) == AFTER_RUN:
                rendered.add(push)
            slots.pop(key, None)
    rows = [tuple(map(int, line.split())) for line in receipt.read_text().splitlines()]
    if any(len(row) != 3 for row in rows) or any(b[2] <= a[2] for a, b in zip(rows, rows[1:])):
        raise ValueError("Malformed or out-of-order area receipt")
    areas = [(level, area) for level, area, push in rows if push in rendered]
    if not any(areas[i:i + len(expected)] == expected for i in range(len(areas))):
        raise ValueError(f"Rendered area sequence {expected} missing from {areas}")
    return {
        "sequence": expected,
        "phase": os.path.relpath(phase, relative_to),
        "phase_sha256": hashlib.sha256(raw).hexdigest(),
        "receipt": os.path.relpath(receipt, relative_to),
        "receipt_sha256": digest(receipt),
    }


def record(output, run, contract, route, executable, expected_areas=None):
    if not route.strip() or not re.fullmatch(r"[0-9a-f]{64}", executable):
        raise ValueError("Expected a route name and the capture executable SHA-256")
    if (run / "runner-exit").read_text().strip() != "0":
        raise ValueError(f"{run}: replay did not complete")
    if list((run / "display-receipts").glob("runtime.*")):
        raise ValueError(f"{run}: isolated display has not closed")
    app = run / "profile/config/Ryujinx"
    if (app / "system/prod.keys").exists():
        raise ValueError(f"{run}: temporary key has not been removed")
    sd = app / "sdcard"
    nro = sd / "switch/ghostship/Ghostship.nro"
    if digest(nro) != executable:
        raise ValueError(f"{run}: unexpected capture executable")
    trace = sd / "render96-shader-cache-stages.bin"
    cache = sd / "cache/dksh"
    stages = {p.name: digest(p) for p in sorted(cache.glob("*.dksh"))}
    if not stages:
        raise ValueError(f"{run}: no captured stage binaries")
    pin = digest(contract)
    manifest = {"format": 1, "renderer_contract_sha256": pin, "captures": []}
    if output.exists():
        manifest = json.loads(output.read_text())
        if manifest["format"] != 1 or manifest["renderer_contract_sha256"] != pin:
            raise ValueError("Renderer contract changed")
    if any(c["route"] == route for c in manifest["captures"]):
        raise ValueError(f"Route already recorded: {route}")
    capture = {
        "route": route,
        "renderer_contract_sha256": pin,
        "executable_sha256": executable,
        "trace": os.path.relpath(trace, output.parent),
        "sha256": digest(trace),
        "cache": os.path.relpath(cache, output.parent),
        "stages": stages,
    }
    if expected_areas:
        capture["rendered_areas"] = rendered_area_sequence(sd, expected_areas, output.parent)
    manifest["captures"].append(capture)
    temporary = output.with_suffix(output.suffix + ".tmp")
    with temporary.open("x") as stream:
        stream.write(json.dumps(manifest, indent=2, sort_keys=True) + "\n")
    temporary.replace(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("run", type=Path)
    parser.add_argument("--contract", type=Path, required=True)
    parser.add_argument("--route", required=True)
    parser.add_argument("--executable", required=True)
    parser.add_argument("--area", action="append", metavar="LEVEL:AREA",
                        help="Require a rendered area in the supplied order")
    args = parser.parse_args()
    expected_areas = []
    for spec in args.area or []:
        if not re.fullmatch(r"[1-9][0-9]*:[1-7]", spec):
            parser.error("--area requires a numeric LEVEL:AREA pair")
        expected_areas.append(tuple(map(int, spec.split(":"))))
    record(args.manifest, args.run, args.contract, args.route, args.executable, expected_areas)
