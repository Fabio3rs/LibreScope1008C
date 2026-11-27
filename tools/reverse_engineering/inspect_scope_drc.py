"""Inspect raw DRC frames without assuming a sample rate or a calibration."""

import argparse
import hashlib
import json
from pathlib import Path
import struct


FRAME_CHANNEL_HEADER = struct.Struct("<IHH")
CURSOR_PAYLOAD_BYTES = (2, 6, 6)
CURSOR_COMMON_BYTES = 26  # Four-byte field before options and 22 bytes after them.
FFT_OPTIONS_BYTES = 28
METADATA_TAIL_BYTES = 2934


def metadata_end(source):
    cursor_type = source.read(2)
    if len(cursor_type) != 2:
        raise ValueError("truncated cursor metadata")
    mode, = struct.unpack("<H", cursor_type)
    if mode >= len(CURSOR_PAYLOAD_BYTES):
        raise ValueError(f"unsupported cursor mode {mode}; supply --waveform-offset")
    source.seek(CURSOR_PAYLOAD_BYTES[mode] + CURSOR_COMMON_BYTES, 1)
    fft_marker = source.read(4)
    if len(fft_marker) != 4:
        raise ValueError("truncated FFT marker")
    fft_enabled, = struct.unpack("<I", fft_marker)
    return source.tell() + (FFT_OPTIONS_BYTES if fft_enabled else 0) + METADATA_TAIL_BYTES


def inspect(source, waveform_offset=None):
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

    channel_table_end = source.tell()
    if waveform_offset is None:
        waveform_offset = metadata_end(source)
    if not channel_table_end <= waveform_offset < file_size:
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
    parser.add_argument("--waveform-offset", type=lambda arg: int(arg, 0),
                        help="override the first waveform byte, in decimal or hexadecimal")
    args = parser.parse_args()
    try:
        with args.file.open("rb") as source:
            summary = inspect(source, args.waveform_offset)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{parser.prog}: {error}\n")
    print(json.dumps(summary, indent=2))


if __name__ == "__main__":
    main()
