"""Generate the built-in Deko3D table from explicit shader witness captures."""

import argparse
import hashlib
import json
import re
import struct
from pathlib import Path

HEADER = struct.Struct("<8sIIQ")
PROGRAM = struct.Struct("<7QIHBB5QII5QII")
DKSH = struct.Struct("<6I")
DKSH_PROGRAM = struct.Struct("<5I")
IMGUI_PROGRAM = ((1 << 64) - 1,) * 2


def sha(data):
    return hashlib.sha256(data).hexdigest()


def checked_bytes(path, digest):
    data = path.read_bytes()
    if sha(data) != digest:
        raise ValueError(f"{path}: SHA-256 mismatch")
    return data


def paths_alias(left, right):
    return (left.resolve() == right.resolve()
            or (left.exists() and right.exists() and left.samefile(right)))


def repin_inputs(inputs, capture_inputs, include, renderer_digest):
    """Keep every CMake shader dependency pin except the two generated inputs."""
    current = inputs.read_text()
    captured = checked_bytes(capture_inputs, renderer_digest).decode()
    backend_name = "gfx_deko3d.cpp"
    data_name = "deko3d_builtin_ready_data.inc"

    def replace(content, name, pin):
        pattern = rf'(?m)(/fast/backends/{re.escape(name)}\|)[0-9a-f]{{64}}(")$'
        updated, count = re.subn(pattern, lambda match: match[1] + pin + match[2], content)
        if count != 1:
            raise ValueError(f"Expected one CMake input pin for {name}")
        return updated

    data_pin = sha(include.encode())
    current = replace(current, backend_name, sha(inputs.with_name(backend_name).read_bytes()))
    result = replace(current, data_name, data_pin)
    if result != replace(captured, data_name, data_pin):
        raise ValueError("Build and capture dependency pins differ")
    return result


def validate_dksh(data, role, size, name):
    if len(data) < DKSH.size:
        raise ValueError(f"Truncated DKSH {name}")
    magic, header, control, code, program_offset, count = DKSH.unpack_from(data)
    if not (magic == 0x48534B44 and header == DKSH.size and control == 256
            and header <= program_offset <= control - 64 and program_offset % 4 == 0
            and count == 1 and code > 0 and code % 256 == 0
            and code <= 32 * 1024 * 1024 - 256 and len(data) == size == control + code):
        raise ValueError(f"Invalid DKSH header {name}")
    kind, entry, registers, constants, constant_bytes = DKSH_PROGRAM.unpack_from(data, program_offset)
    if not (kind == role and entry % 16 == 0 and entry + 88 <= code
            and 4 <= registers <= 255 and constants % 256 == 0
            and constants + constant_bytes <= code):
        raise ValueError(f"Invalid DKSH program {name}")


def capture(trace, cache):
    tag, version, width, hz = HEADER.unpack_from(trace)
    if (tag, version, width) != (b"GSDSHAD\0", 1, PROGRAM.size) or not hz:
        raise ValueError("Unsupported shader witness")
    if len(trace) <= HEADER.size or (len(trace) - HEADER.size) % width:
        raise ValueError("Empty or incomplete shader witness")
    for row in PROGRAM.iter_unpack(trace[HEADER.size:]):
        id0, id1, *_, slot, case, valid = row[:11]
        if case not in (0, 1) or valid != 1 or (slot == 65535 and (id0, id1) != IMGUI_PROGRAM):
            raise ValueError("Overflow, invalid program or unsupported capture mode")
        if (id1 >> 25) & 0xFFFF != 0xFFFF:
            continue
        stages = []
        for role, start in enumerate((11, 18)):
            key, *_, size, flags = row[start:start + 7]
            name = f"{key:016x}.dksh"
            if name not in cache or size < DKSH.size or flags & ~255 or not flags & (4 | 32 | 128):
                raise ValueError(f"Missing or invalid captured stage {name}")
            data = cache[name]
            validate_dksh(data, role, size, name)
            stages.append((key, role, data))
        yield (id0, id1), stages


def build(manifest_path):
    manifest = json.loads(manifest_path.read_text())
    root = manifest_path.parent
    stages, programs, coverage, rendered_areas = {}, {}, {}, {}
    if manifest.get("format") != 1 or not manifest["captures"]:
        raise ValueError("Expected a nonempty capture manifest with format 1")
    renderer = manifest["renderer_contract_sha256"]
    if not re.fullmatch(r"[0-9a-f]{64}", renderer):
        raise ValueError("Expected a pinned renderer contract digest")
    for run in manifest["captures"]:
        if run["renderer_contract_sha256"] != renderer:
            raise ValueError(f"{run['route']}: incompatible shader renderer contract")
        if any(not re.fullmatch(r"[0-9a-f]{16}\.dksh", name) for name in run["stages"]):
            raise ValueError("Invalid shader cache filename")
        route = run["route"]
        if not route or route in coverage:
            raise ValueError(f"Invalid or duplicate route {route!r}")
        trace = checked_bytes(root / run["trace"], run["sha256"])
        if "rendered_areas" in run:
            areas = run["rendered_areas"]
            checked_bytes(root / areas["phase"], areas["phase_sha256"])
            checked_bytes(root / areas["receipt"], areas["receipt_sha256"])
            rendered_areas[route] = areas["sequence"]
        cache = {name: checked_bytes(root / run["cache"] / name, digest)
                 for name, digest in run["stages"].items()}
        found = set()
        for ids, pair in capture(trace, cache):
            keys = tuple(k for k, _, _ in pair)
            if programs.setdefault(ids, keys) != keys:
                raise ValueError(f"Conflicting program {ids}")
            for key, role, data in pair:
                if stages.setdefault(key, (role, data)) != (role, data):
                    raise ValueError(f"Conflicting stage {key:016x}")
            found.add(f"{ids[0]:016x}:{ids[1]:016x}")
        if "imgui" in run:
            fixed = run["imgui"]
            source = checked_bytes(root / fixed["backend"], fixed["sha256"]).decode()
            tag, = re.findall(r'kShaderCacheTag = "([^"]+)"', source)
            pair = []
            for role, name in enumerate(("kImGuiVs", "kImGuiFs")):
                glsl, = re.findall(r'\b' + name + r' = R"\((.*?)\)";', source, re.S)
                key = 0xCBF29CE484222325
                for byte in tag.encode() + b"vf"[role:role+1] + glsl.encode():
                    key = ((key ^ byte) * 0x100000001B3) & ((1 << 64) - 1)
                data = cache[f"{key:016x}.dksh"]
                validate_dksh(data, role, len(data), f"{key:016x}.dksh")
                if stages.setdefault(key, (role, data)) != (role, data):
                    raise ValueError(f"Conflicting ImGui stage {key:016x}")
                pair.append(key)
            if programs.setdefault(IMGUI_PROGRAM, tuple(pair)) != tuple(pair):
                raise ValueError("Conflicting ImGui program")
        if not found:
            raise ValueError(f"{route}: no built-in programs observed")
        coverage[route] = sorted(found)

    offsets, indices, rows = {}, {}, []
    payload = bytearray()
    for index, (key, (_, data)) in enumerate(sorted(stages.items())):
        if data not in offsets:
            offsets[data] = len(payload)
            payload.extend(data)
        indices[key] = index
        rows.append(f"    {{ 0x{key:016x}ULL, {offsets[data]}, {len(data)} }},")
    if len(stages) > 65536 or len(payload) > 0xFFFFFFFF:
        raise ValueError("Bundle exceeds table ABI limits")
    lines = ["// Generated by generate-prepared-shaders.py.", "constexpr char kPreparedDksh[] ="]
    lines.extend('    "' + "".join(f"\\x{b:02x}" for b in payload[i:i+32]) + '"'
                 for i in range(0, len(payload), 32))
    lines[-1] += ";"
    lines.extend((f"static_assert(sizeof(kPreparedDksh) == {len(payload)+1});", "",
                  "constexpr PreparedShaderStage kPreparedStages[] = {", *rows, "};", "",
                  "constexpr PreparedShaderProgram kPreparedPrograms[] = {"))
    lines.extend(f"    {{ 0x{a:016x}ULL, 0x{b:016x}ULL, {indices[v]}, {indices[f]} }},"
                 for (a, b), (v, f) in sorted(programs.items()))
    lines.extend(("};", ""))
    program_stages = {
        f"{a:016x}:{b:016x}": [{"key": f"{key:016x}", "size": len(stages[key][1])} for key in pair]
        for (a, b), pair in sorted(programs.items())
    }
    report = {"imgui_included": IMGUI_PROGRAM in programs, "program_stages": program_stages, "programs": len(programs), "stages": len(stages), "payload_bytes": len(payload),
              "routes": coverage, "renderer_contract_sha256": renderer,
              "manifest_sha256": sha(manifest_path.read_bytes())}
    if rendered_areas:
        report["rendered_areas"] = rendered_areas
    return "\n".join(lines), json.dumps(report, indent=2, sort_keys=True) + "\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("--include", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--cmake-inputs", type=Path, help="Refresh the prepared renderer's CMake pins")
    parser.add_argument("--capture-contract", type=Path, help="Pinned CMake inputs of the capture renderer")
    args = parser.parse_args()
    if bool(args.cmake_inputs) != bool(args.capture_contract):
        parser.error("--cmake-inputs and --capture-contract must be supplied together")
    outputs = [args.include, args.report]
    protected = [args.manifest]
    if args.cmake_inputs:
        outputs.append(args.cmake_inputs)
        protected.extend((args.capture_contract, args.cmake_inputs.with_name("gfx_deko3d.cpp")))
    for index, output in enumerate(outputs):
        if any(paths_alias(output, other) for other in protected + outputs[:index]):
            parser.error(f"Output path aliases another input or output: {output}")
    include, report = build(args.manifest)
    if args.cmake_inputs:
        if args.include.resolve() != args.cmake_inputs.with_name("deko3d_builtin_ready_data.inc").resolve():
            parser.error("--include must target the prepared include next to --cmake-inputs")
        updated = repin_inputs(args.cmake_inputs, args.capture_contract, include,
                               json.loads(report)["renderer_contract_sha256"])
    args.include.write_text(include)
    args.report.write_text(report)
    if args.cmake_inputs:
        args.cmake_inputs.write_text(updated)
