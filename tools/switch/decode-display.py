#!/usr/bin/env python3
"""Decode Ghostship's frame marker from an unscaled, externally captured video."""

import argparse
import csv
from decimal import Decimal
import json
import subprocess
import sys


WIDTH = 400
HEIGHT = 24
MARKER_SYNC = 0xD3


def crc8(data):
    result = 0
    for value in data:
        result ^= value
        for _ in range(8):
            result = ((result << 1) ^ (0x07 if result & 0x80 else 0)) & 0xFF
    return result


def decode_marker(pixels):
    packet = bytearray()
    value = 0
    for index in range(48):
        center = 12 + index * 8
        levels = [pixels[y * WIDTH + x] for y in range(10, 14) for x in range(center - 2, center + 2)]
        if max(levels) < 64:
            bit = 0
        elif min(levels) > 192:
            bit = 1
        else:
            raise ValueError(f"ambiguous marker cell {index}")
        value = (value << 1) | bit
        if index % 8 == 7:
            packet.append(value)
            value = 0
    frame = int.from_bytes(packet[1:5], "big")
    if packet[0] != MARKER_SYNC or packet[5] != crc8(packet[1:5]) or not frame:
        raise ValueError("invalid frame marker sync, CRC, or identity")
    return frame


def read_video(args):
    probe = json.loads(subprocess.check_output([
        "ffprobe", "-v", "error", "-select_streams", "v:0", "-show_streams", "-show_frames",
        "-show_entries", "stream=width,height:frame=best_effort_timestamp_time", "-of", "json", args.video,
    ]))
    stream = probe["streams"][0]
    if f'{stream["width"]}x{stream["height"]}' != args.size:
        raise ValueError(f"source is {stream['width']}x{stream['height']}, expected {args.size}")
    frames = probe["frames"]
    if not 1 <= args.first <= args.last <= len(frames):
        raise ValueError("frame range is outside the capture")

    rows = []
    with subprocess.Popen([
        "ffmpeg", "-v", "error", "-i", args.video, "-map", "0:v:0", "-an", "-sn",
        "-vf", f"crop={WIDTH}:{HEIGHT}:0:0,format=gray", "-fps_mode", "passthrough",
        "-f", "rawvideo", "pipe:1",
    ], stdout=subprocess.PIPE) as process:
        try:
            for index in range(1, args.last + 1):
                pixels = process.stdout.read(WIDTH * HEIGHT)
                if len(pixels) != WIDTH * HEIGHT:
                    raise ValueError(f"decoded stream ended at frame {index}")
                if index < args.first:
                    continue
                try:
                    identity = decode_marker(pixels)
                    ns = int(Decimal(frames[index - 1]["best_effort_timestamp_time"]) * 1_000_000_000)
                except (ArithmeticError, KeyError, ValueError) as error:
                    raise ValueError(f"capture frame {index}: {error}") from error
                rows.append((index, ns, identity))
            if args.last == len(frames):
                if process.stdout.read(1) or process.wait():
                    raise ValueError("decoded frame count or FFmpeg status differs from the probe")
        finally:
            if process.poll() is None:
                process.terminate()
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("video")
    parser.add_argument("--size", required=True, choices=["1280x720", "1920x1080"])
    parser.add_argument("--first", required=True, type=int, help="first capture frame, counting from 1")
    parser.add_argument("--last", required=True, type=int, help="last capture frame, inclusive")
    args = parser.parse_args()
    try:
        rows = read_video(args)
    except (IndexError, KeyError, OSError, subprocess.CalledProcessError, ValueError) as error:
        print(f"Inconclusive: {error}", file=sys.stderr)
        return 2
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(("refresh", "ns", "frame"))
    writer.writerows(rows)
    return 0


if __name__ == "__main__":
    sys.exit(main())
