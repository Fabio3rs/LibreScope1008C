"""Inspect raw DRC frames starting at a verified waveform offset."""

import argparse
import hashlib
import json
from pathlib import Path
import struct


FRAME_CHANNEL_HEADER = struct.Struct("<IHH")


def inspect(source, waveform_offset):
    source.seek(0, 2)
    file_size = source.tell()
    source.seek(0x14)
    enabled_channels = []
    for channel in range(1, 9):
        marker = source.read(4)
        if len(marker) != 4:
            raise ValueError(f"truncated channel marker for CH{channel}")
        if struct.unpack("<I", marker)[0]:
            if len(source.read(26)) != 26:
                raise ValueError(f"truncated channel metadata for CH{channel}")
            enabled_channels.append(channel)

    if not source.tell() <= waveform_offset < file_size:
        raise ValueError("waveform offset is outside the data following the channel table")
    if not enabled_channels:
        raise ValueError("no enabled channels in the segment")

    channels = {
        number: {"samples": 0, "first_samples": [], "first_aux_words": None}
        for number in enabled_channels
    }
    hashes = {number: hashlib.sha256() for number in enabled_channels}
    source.seek(waveform_offset)
    frames = 0
    while source.tell() < file_size:
        for number in enabled_channels:
            offset = source.tell()
            header = source.read(FRAME_CHANNEL_HEADER.size)
            if len(header) != FRAME_CHANNEL_HEADER.size:
                raise ValueError(f"missing or truncated CH{number} record at {offset:#x}")
            count, word1, word2 = FRAME_CHANNEL_HEADER.unpack(header)
            remaining = count * 2
            if remaining > file_size - source.tell():
                raise ValueError(f"truncated CH{number} payload at {offset:#x}")
            channel = channels[number]
            if frames == 0:
                channel["first_aux_words"] = [word1, word2]
                channel["first_vertical_scale_index"] = word1
                channel["first_timebase_index"] = word2
            while remaining:
                chunk_size = min(remaining, 64 * 1024)
                chunk = source.read(chunk_size)
                if len(chunk) != chunk_size:
                    raise ValueError(f"truncated CH{number} payload at {offset:#x}")
                hashes[number].update(chunk)
                preview_count = min(8 - len(channel["first_samples"]), chunk_size // 2)
                if preview_count:
                    channel["first_samples"].extend(struct.unpack_from(f"<{preview_count}h", chunk))
                remaining -= chunk_size
            channel["samples"] += count
        frames += 1
    for number, channel in channels.items():
        channel["raw_sha256"] = hashes[number].hexdigest()
    return {"file_size": file_size, "waveform_offset": waveform_offset, "frames": frames,
            "channels": channels}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("file", type=Path)
    parser.add_argument("--waveform-offset", required=True, type=lambda arg: int(arg, 0),
                        help="verified first waveform byte, in decimal or hexadecimal")
    args = parser.parse_args()
    try:
        with args.file.open("rb") as source:
            summary = inspect(source, args.waveform_offset)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{parser.prog}: {error}\n")
    print(json.dumps(summary, indent=2))


if __name__ == "__main__":
    main()
