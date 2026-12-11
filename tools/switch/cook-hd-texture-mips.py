#!/usr/bin/env python3
"""Append Ghostship's prepared RGBA mip levels to HD replacement textures."""

import argparse
from fnmatch import fnmatchcase
import math
from pathlib import Path
import struct
import sys
import warnings
import zipfile
import zlib


OTR_HEADER_SIZE = 64
TEXTURE_BODY = "IIIIffI"
IMAGE_OFFSET = OTR_HEADER_SIZE + struct.calcsize("<" + TEXTURE_BODY)
OTEX = 0x4F544558
RGBA_REPLACEMENT_FLAGS = 0x03  # TEX_FLAG_LOAD_AS_RAW | TEX_FLAG_LOAD_AS_IMG
NONINDEXED_TYPES = {1, 2, 5, 6, 7, 8, 9}
MAX_DIMENSION = 2048
MIN_MIP_SIZE = 16
SIGNATURE = b"GSHDMIP1"
PADDED_SIGNATURE = b"GSHDMIP2"
RESHAPED_SIGNATURE = b"GSHDMIP3"
# Logical dimensions of verified contiguous Fast3D tile imports.
RELOADED_TILE_SHAPES = {
    "alt/textures/outside/castle_grounds_textures.0B000": ((256, 128), (512, 64)),
    "alt/actors/king_bobomb/king_bob-omb_crown_rim": ((128, 256), (64, 512)),
}
STAR_ENTRY = "alt/actors/star/star_surface"
STAR_CRC = 0x1A94162A
STAR_BODY = (2, 1024, 1024, 1, 64.0, 32.0, 1024 * 1024 * 4)
STAR_PADDED_HEIGHT = 2048
ZIP_UTF8 = 1 << 11
COPY_CHUNK_SIZE = 1024 * 1024


def mip_dimensions(width, height):
    while (max(width, height) >> 1) >= MIN_MIP_SIZE:
        width = max(1, width >> 1)
        height = max(1, height >> 1)
        yield width, height


def texture_layout(header, entry_size):
    if len(header) != IMAGE_OFFSET or header[0] not in (0, 1):
        return None
    endian = "<" if header[0] == 0 else ">"
    if struct.unpack_from(endian + "II", header, 4) != (OTEX, 1):
        return None
    texture_type, width, height, flags, h_scale, v_scale, byte_count = struct.unpack_from(
        endian + TEXTURE_BODY, header, OTR_HEADER_SIZE
    )
    if (
        texture_type not in NONINDEXED_TYPES
        or not flags & RGBA_REPLACEMENT_FLAGS
        or not (1 < width <= MAX_DIMENSION and 1 < height <= MAX_DIMENSION)
        or not (math.isfinite(h_scale) and h_scale > 0 and math.isfinite(v_scale) and v_scale > 0)
        or (h_scale == 1 and v_scale == 1)
        or byte_count != width * height * 4
        or entry_size < IMAGE_OFFSET + byte_count
    ):
        return None
    dimensions = list(mip_dimensions(width, height))
    if not dimensions:
        return None
    return width, height, byte_count, dimensions


def sample_slices(size):
    # Odd trailing texels are outside the floor-sized level. A 1px axis repeats.
    stop = 2 * max(1, size >> 1)
    return slice(0, stop, 2), slice(min(1, size - 1), stop, 2)


def downsample(image, np):
    top, bottom = sample_slices(image.shape[0])
    left, right = sample_slices(image.shape[1])
    p00 = image[top, left].astype(np.uint32)
    p01 = image[top, right].astype(np.uint32)
    p10 = image[bottom, left].astype(np.uint32)
    p11 = image[bottom, right].astype(np.uint32)
    a00, a01, a10, a11 = (p[..., 3:] for p in (p00, p01, p10, p11))
    alpha_sum = a00 + a01 + a10 + a11
    color_sum = p00[..., :3] + p01[..., :3] + p10[..., :3] + p11[..., :3]
    weighted = p00[..., :3] * a00 + p01[..., :3] * a01 + p10[..., :3] * a10 + p11[..., :3] * a11

    result = np.empty(p00.shape, dtype=np.uint8)
    result[..., :3] = np.where(
        alpha_sum != 0,
        (weighted + alpha_sum // 2) // np.maximum(alpha_sum, 1),
        (color_sum + 2) >> 2,
    )
    result[..., 3:] = (alpha_sum + 2) >> 2
    return result


def scale_alpha(alpha, base_coverage, np):
    half = np.float32(0.5)
    target = int(base_coverage * np.float32(alpha.size) + half)
    if target == 0:
        return
    histogram = np.bincount(alpha.ravel(), minlength=256)
    counts = histogram[:0:-1].cumsum()  # Accumulate thresholds from 255 through 1.
    threshold = 255 - int(np.searchsorted(counts, target))
    if threshold == 0:
        return
    scale = np.float32(128) / np.float32(threshold)
    # Threshold scaling depends only on the old 8-bit alpha, so use a lookup.
    table = np.minimum(np.arange(256, dtype=np.float32) * scale + half, 255).astype(np.uint8)
    alpha[:] = table[alpha]


def prepare_entry(source, info, np, pad_star=False, reshape_reloaded=False):
    with source.open(info) as entry:
        header = entry.read(IMAGE_OFFSET)
        layout = texture_layout(header, info.file_size)
        is_star = info.filename == STAR_ENTRY
        if is_star and pad_star and layout is None:
            raise ValueError("unexpected Reloaded star texture layout")
        if layout is None:
            return None, False
        width, height, byte_count, dimensions = layout
        known_star = is_star and header[0] == 0 and struct.unpack_from(
            "<" + TEXTURE_BODY, header, OTR_HEADER_SIZE
        ) == STAR_BODY
        if is_star and pad_star and not known_star:
            raise ValueError("unexpected Reloaded star texture header")
        shape = RELOADED_TILE_SHAPES.get(info.filename)
        reshape = reshape_reloaded and shape is not None and shape[0] == (width, height)
        image_bytes = entry.read(byte_count)
        if len(image_bytes) != byte_count:
            raise zipfile.BadZipFile("truncated texture image")
        trailing_bytes = info.file_size - IMAGE_OFFSET - byte_count
        base_crc = info.CRC
        if trailing_bytes:
            # Preserve existing suffixes. Count a recognized trailer separately.
            signature = entry.read(len(SIGNATURE))
            if signature == PADDED_SIGNATURE and known_star:
                dimensions = mip_dimensions(width, STAR_PADDED_HEIGHT)
            elif signature == RESHAPED_SIGNATURE and trailing_bytes >= len(signature) + 4:
                logical_width, logical_height = struct.unpack("<HH", entry.read(4))
                valid_shape = (1 < logical_width <= MAX_DIMENSION and 1 < logical_height <= MAX_DIMENSION and
                               logical_width * logical_height == width * height and
                               (logical_width, logical_height) != (width, height))
                levels = list(mip_dimensions(logical_width, logical_height)) if valid_shape else []
                expected = len(signature) + 4 + sum(w * h * 4 for w, h in levels)
                return None, bool(levels) and trailing_bytes == expected
            elif signature != SIGNATURE:
                return None, False
            expected = len(signature) + sum(w * h * 4 for w, h in dimensions)
            recognized = trailing_bytes == expected
            if not (recognized and signature == SIGNATURE and ((pad_star and known_star) or reshape)):
                return None, recognized
            # Upgrade an earlier cook only when its original resource matches.
            base_crc = zlib.crc32(image_bytes, zlib.crc32(header))

    signature = SIGNATURE
    image = np.frombuffer(image_bytes, dtype=np.uint8).reshape(height, width, 4)
    if reshape:
        # These two stock chains take the fully opaque path. Leave other
        # versions of those assets on the existing mip format.
        if np.all(image[..., 3] == 255):
            logical_width, logical_height = shape[1]
            image = image.reshape(logical_height, logical_width, 4)
            dimensions = mip_dimensions(logical_width, logical_height)
            signature = RESHAPED_SIGNATURE + struct.pack("<HH", logical_width, logical_height)
        elif trailing_bytes:
            return None, True
    if is_star and pad_star:
        if base_crc != STAR_CRC:
            raise ValueError("unexpected Reloaded star texture ZIP CRC")
        padded = np.zeros((STAR_PADDED_HEIGHT, width, 4), dtype=np.uint8)
        padded[:height] = image
        image = padded
        dimensions = mip_dimensions(width, STAR_PADDED_HEIGHT)
        signature = PADDED_SIGNATURE

    opaque = np.count_nonzero(image[..., 3] >= 128)
    texels = image.shape[0] * image.shape[1]
    preserve_coverage = 0 < opaque < texels
    base_coverage = np.float32(opaque) / np.float32(texels)
    result = [header, image_bytes, signature]
    for _ in dimensions:
        image = downsample(image, np)
        if preserve_coverage:
            scale_alpha(image[..., 3], base_coverage, np)
        result.append(image.tobytes())
    return result, False


class PreservedZipInfo(zipfile.ZipInfo):
    """Keep the original ZIP filename encoding even for ASCII/both-encoding names."""

    __slots__ = ("utf8",)

    def _encodeFilenameFlags(self):
        if self.utf8:
            return self.orig_filename.encode("utf-8"), self.flag_bits | ZIP_UTF8
        return self.orig_filename.encode("cp437"), self.flag_bits & ~ZIP_UTF8


def rewrite_info(info):
    result = PreservedZipInfo()
    for field in zipfile.ZipInfo.__slots__:
        if hasattr(info, field):
            setattr(result, field, getattr(info, field))
    result.utf8 = bool(info.flag_bits & ZIP_UTF8)
    return result


def copy_span(source, output, start, end):
    source.seek(start)
    while start < end:
        data = source.read(min(COPY_CHUNK_SIZE, end - start))
        if not data:
            raise zipfile.BadZipFile("truncated ZIP record")
        output.write(data)
        start += len(data)


def cook_archive(source, output, matches, np, pad_star=False, reshape_reloaded=False):
    entries = source.infolist()
    names = {entry.filename for entry in entries}
    # ZIP central-directory order is independent of local-record order. Use the
    # latter for raw spans, then restore the former, including duplicate names.
    order = sorted(range(len(entries)), key=lambda i: entries[i].header_offset)
    first_offset = entries[order[0]].header_offset if order else source.start_dir
    copy_span(source.fp, output.fp, 0, first_offset)
    output.start_dir = output.fp.tell()
    output.comment = source.comment
    rewritten = [None] * len(entries)
    cooked = already_prepared = selected = 0
    for position, index in enumerate(order):
        info = entries[index]
        offset = info.header_offset
        end = entries[order[position + 1]].header_offset if position + 1 < len(order) else source.start_dir
        if not 0 <= offset < end <= source.start_dir:
            raise zipfile.BadZipFile("overlapping ZIP records")
        chunks, has_trailer = None, False
        if (
            info.filename.startswith("alt/")
            and not info.is_dir()
            and not info.filename.endswith(".meta")
            and info.filename + ".meta" not in names
            and (not matches or any(fnmatchcase(info.filename, pattern) for pattern in matches))
        ):
            selected += 1
            chunks, has_trailer = prepare_entry(source, info, np, pad_star, reshape_reloaded)
        result = rewrite_info(info)
        if chunks is None:
            # Preserve the original local header, local-only extra fields,
            # compressed bytes, and data descriptor for untouched members.
            result.header_offset = output.start_dir
            copy_span(source.fp, output.fp, offset, end)
            output.start_dir = output.fp.tell()
            already_prepared += has_trailer
        else:
            result.file_size = sum(map(len, chunks))
            with output.open(result, "w") as member:
                for data in chunks:
                    member.write(data)
            result.external_attr = info.external_attr  # ZipFile supplies defaults for zero.
            cooked += 1
        rewritten[index] = result
    # ZipFile writes the central directory from filelist on close.
    output.filelist = rewritten
    return len(entries), selected, cooked, already_prepared


def main():
    parser = argparse.ArgumentParser(
        description=__doc__,
        epilog="Requires Python 3 and NumPy (install NumPy with python3 -m pip install numpy).",
    )
    parser.add_argument("input", type=Path, help="input ZIP/O2R")
    parser.add_argument("output", type=Path, help="new output ZIP/O2R")
    parser.add_argument(
        "--match",
        action="append",
        metavar="GLOB",
        help="cook matching ZIP member names only, repeatable (default: all eligible entries)",
    )
    parser.add_argument("--pad-star", action="store_true", help="cook the Reloaded star mips for its padded upload")
    parser.add_argument("--reshape-reloaded-tiles", action="store_true",
                        help="prepare the verified Reloaded Castle Grounds and King Bob-omb tile layouts")
    args = parser.parse_args()
    try:
        import numpy as np
    except ImportError:
        parser.error("NumPy is required (install it with python3 -m pip install numpy)")

    try:
        with zipfile.ZipFile(args.input) as source, args.output.open("xb") as raw_output:
            try:
                with zipfile.ZipFile(raw_output, "w") as output:
                    # Duplicate names are intentional. Avoid ZipFile's diagnostic
                    # because archive member names can be private.
                    with warnings.catch_warnings():
                        warnings.filterwarnings("ignore", message="Duplicate name:", category=UserWarning)
                        total, selected, cooked, already_prepared = cook_archive(
                            source, output, args.match, np, args.pad_star, args.reshape_reloaded_tiles
                        )
            except BaseException:
                raw_output.close()
                args.output.unlink()
                raise
    except FileExistsError:
        parser.exit(1, "Output already exists. Choose a new output file.\n")
    except (OSError, RuntimeError, ValueError, zipfile.BadZipFile, zipfile.LargeZipFile) as exc:
        parser.exit(1, f"Could not cook the archive ({type(exc).__name__}).\n")

    print(f"Input entries: {total}  Output entries: {total}  Selected alt entries: {selected}")
    print(f"Cooked: {cooked}  Unchanged: {total - cooked}  Existing trailers: {already_prepared}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
