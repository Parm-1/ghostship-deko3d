#!/usr/bin/env python3
"""Add an approved deko3d shader cache seed to a Ghostship Switch release ZIP."""

import argparse
from copy import copy
import hashlib
from io import BytesIO
import os
from pathlib import Path
import re
import runpy
import stat
import struct
from tempfile import TemporaryDirectory
from zipfile import BadZipFile, ZIP_DEFLATED, ZipFile, ZipInfo


NAMESPACE = "ghostship-dk2/uam1.1.0-p7"
CHECKSUMS = "SHA256SUMS"
PROVENANCE = "DKSH-SEED.txt"
DKSH_HEADER = struct.Struct("<4s5I")
DKSH_PROGRAM_SIZE = 64


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def digest_arg(value):
    if not re.fullmatch(r"[0-9a-f]{64}", value):
        raise argparse.ArgumentTypeError("expected a lowercase SHA-256 digest")
    return value


def checksums(hashes):
    return "".join(f"{hashes[name]}  {name}\n" for name in sorted(hashes)).encode("ascii")


def compile_stages(trace_path):
    scorer = runpy.run_path(str(Path(__file__).with_name("score-trace.py")))
    trace = scorer["read_records"](
        trace_path, scorer["TRACE_FIELDS"], ("ns", "frame", "tick", "arg0", "arg1", "arg2")
    )
    scorer["validate_trace"](trace)
    start, stop = trace[0], trace[-1]
    if (start["event"] != "trace_start" or start["arg0"] != 1 or start["ns"] >= stop["ns"]
            or sum(row["event"] == "trace_start" for row in trace) != 1):
        raise ValueError("expected a complete version-1 trace")
    intervals, pending = scorer["producer_intervals"](trace, strict=True)
    if pending:
        raise ValueError(f"incomplete trace span: {next(iter(pending))}")
    scorer["validate_shader_workers"](intervals)

    stages = {}
    for _, end in intervals.get("shader_compile", []):
        key, stage, success = end["arg0"], end["arg1"], end["arg2"]
        if stage not in (1, 2) or not success:
            continue
        if key >= 1 << 64:
            raise ValueError("shader cache key exceeds 64 bits")
        name = f"{key:016x}.dksh"
        if stages.setdefault(name, stage) != stage:
            raise ValueError(f"conflicting shader stages for {name}")
    if not stages:
        raise ValueError("trace contains no successful deko3d shader compiles")
    return stages


def validate_dksh(name, blob, stage):
    # UAM WriteDksh emits one 64-byte program header and aligns both sections
    # to 256 bytes. Trace stage 1/2 corresponds to DKSH program type 0/1.
    if len(blob) < DKSH_HEADER.size:
        raise ValueError(f"{name}: truncated DKSH header")
    magic, header, control, code, programs, count = DKSH_HEADER.unpack_from(blob)
    if (magic != b"DKSH" or header != DKSH_HEADER.size or programs != header or count != 1
            or control < programs + DKSH_PROGRAM_SIZE or control % 256
            or not code or code % 256 or control + code != len(blob)):
        raise ValueError(f"{name}: invalid DKSH sections")
    program_type, entry, _, const_offset, const_size = struct.unpack_from("<5I", blob, programs)
    if (program_type != stage - 1 or entry >= code
            or (const_size and not entry < const_offset <= code - const_size)
            or (not const_size and const_offset)):
        raise ValueError(f"{name}: invalid DKSH program or stage")


def validate_paths(names):
    files = set()
    directories = {}
    for name in names:
        parts = name.split("/")
        if any(not re.fullmatch(r"[A-Za-z0-9_.-]+", part) or part.endswith(".") for part in parts):
            raise ValueError(f"unsafe archive path: {name!r}")
        folded = name.lower()
        if folded in files or folded in directories:
            raise ValueError(f"colliding archive path: {name!r}")
        files.add(folded)
        for count in range(1, len(parts)):
            parent = "/".join(parts[:count])
            folded_parent = parent.lower()
            if folded_parent in files or directories.setdefault(folded_parent, parent) != parent:
                raise ValueError(f"colliding archive path: {name!r}")


def package(args):
    if os.path.lexists(args.output):
        raise FileExistsError(f"output already exists: {args.output}")
    base_bytes = args.base.read_bytes()
    if sha256(base_bytes) != args.base_sha256:
        raise ValueError("base ZIP SHA-256 mismatch")
    trace_inputs = [(args.trace, args.trace_sha256), *args.additional_traces]

    with ZipFile(BytesIO(base_bytes)) as base, TemporaryDirectory(dir=args.output.parent) as scratch:
        work = Path(scratch)
        trace_path = work / "trace.csv"
        stages = {}
        for path, expected_digest in trace_inputs:
            trace_bytes = path.read_bytes()
            if sha256(trace_bytes) != expected_digest:
                raise ValueError(f"trace SHA-256 mismatch: {path}")
            trace_path.write_bytes(trace_bytes)
            for name, stage in compile_stages(trace_path).items():
                if stages.setdefault(name, stage) != stage:
                    raise ValueError(f"conflicting shader stages for {name}")
        shaders = {}
        for name, stage in sorted(stages.items()):
            path = args.cache / name
            if not stat.S_ISREG(path.lstat().st_mode):
                raise ValueError(f"cache entry must be a regular file: {path}")
            blob = path.read_bytes()
            validate_dksh(name, blob, stage)
            shaders[name] = blob
        manifest = checksums({name: sha256(blob) for name, blob in shaders.items()})
        if sha256(manifest) != args.seed_manifest_sha256:
            raise ValueError("shader seed manifest SHA-256 mismatch")

        entries = base.infolist()
        names = base.namelist()
        validate_paths(names)
        if any(info.orig_filename != info.filename
               or stat.S_IFMT(info.external_attr >> 16) not in (0, stat.S_IFREG)
               for info in entries):
            raise ValueError("base ZIP contains a non-regular entry or invalid filename")
        nros = [name for name in names if name.lower().endswith(".nro")]
        if len(nros) != 1 or not re.fullmatch(r"switch/[^/]+/[^/]+\.nro", nros[0]):
            raise ValueError("expected one install NRO under switch/<app>/")
        nro = nros[0]
        install = nro.rsplit("/", 1)[0]
        if any(name not in ("INSTALL.txt", CHECKSUMS)
               and not name.startswith(("licenses/", f"{install}/")) for name in names):
            raise ValueError("base ZIP contains a file outside the release layout")
        if any(name.lower().endswith((".o2r", ".otr", ".z64", ".v64", ".n64"))
               and name != f"{install}/ghostship.o2r" for name in names):
            raise ValueError("base ZIP contains a game archive or ROM")
        if CHECKSUMS not in names:
            raise ValueError("base ZIP has no checksum inventory")

        added = {f"{install}/cache/dksh/{name}": blob for name, blob in shaders.items()}
        additional_provenance = "".join(
            f"additional_trace_sha256 {digest}\n" for _, digest in args.additional_traces
        )
        added[PROVENANCE] = (
            f"namespace {NAMESPACE}\n"
            f"trace_sha256 {args.trace_sha256}\n"
            f"{additional_provenance}"
            f"nro_sha256 {args.nro_sha256}\n"
            f"seed_manifest_sha256 {args.seed_manifest_sha256}\n\n"
        ).encode("ascii") + manifest
        validate_paths([*names, *added])

        archive_path = work / "release.zip"
        hashes = {}
        with ZipFile(archive_path, "w") as output:
            output.comment = base.comment
            for info in entries:
                if info.filename != CHECKSUMS:
                    blob = base.read(info)
                    hashes[info.filename] = sha256(blob)
                    output.writestr(copy(info), blob)
            if hashes[nro] != args.nro_sha256:
                raise ValueError("release NRO SHA-256 mismatch")
            if checksums(hashes) != base.read(CHECKSUMS):
                raise ValueError("base ZIP checksum inventory mismatch")
            for name, blob in sorted(added.items()):
                hashes[name] = sha256(blob)
                info = ZipInfo(name)
                info.create_system = 3
                info.external_attr = (stat.S_IFREG | 0o644) << 16
                output.writestr(info, blob, compress_type=ZIP_DEFLATED)
            output.writestr(copy(base.getinfo(CHECKSUMS)), checksums(hashes))
        # Publish the completed ZIP atomically without replacing any existing path.
        os.link(archive_path, args.output)
    print(f"Packaged {len(shaders)} shaders ({sum(map(len, shaders.values()))} bytes) in {args.output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base", type=Path, required=True, help="unseeded release ZIP")
    parser.add_argument("--base-sha256", type=digest_arg, required=True)
    parser.add_argument("--trace", type=Path, required=True, help="complete cold-start trace CSV")
    parser.add_argument("--trace-sha256", type=digest_arg, required=True)
    parser.add_argument("--additional-trace", nargs=2, action="append", default=[],
                        dest="additional_traces", metavar=("CSV", "SHA256"),
                        help="add successful compiles from another complete trace")
    parser.add_argument("--cache", type=Path, required=True, help="compiled cache/dksh directory")
    parser.add_argument("--nro-sha256", type=digest_arg, required=True)
    parser.add_argument("--seed-manifest-sha256", type=digest_arg, required=True,
                        help="digest of the sorted sha256sum-format inventory of seed basenames")
    parser.add_argument("--output", type=Path, required=True, help="new seeded release ZIP")
    args = parser.parse_args()
    try:
        args.additional_traces = [
            (Path(path), digest_arg(digest)) for path, digest in args.additional_traces
        ]
    except argparse.ArgumentTypeError as error:
        parser.error(str(error))
    try:
        package(args)
    except (OSError, ValueError, BadZipFile, RuntimeError) as error:
        parser.exit(1, f"{parser.prog}: {error}\n")


if __name__ == "__main__":
    main()
