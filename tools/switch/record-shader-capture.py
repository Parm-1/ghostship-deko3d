"""Record a closed Switch replay as an input to the prepared shader generator."""

import argparse
import hashlib
import json
import os
import re
from pathlib import Path


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def record(output, run, contract, route, executable):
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
    manifest["captures"].append({
        "route": route,
        "renderer_contract_sha256": pin,
        "executable_sha256": executable,
        "trace": os.path.relpath(trace, output.parent),
        "sha256": digest(trace),
        "cache": os.path.relpath(cache, output.parent),
        "stages": stages,
    })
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
    args = parser.parse_args()
    record(args.manifest, args.run, args.contract, args.route, args.executable)
