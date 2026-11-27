"""Inspect raw DRC frames without assuming a sample rate or a calibration."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import struct
import tempfile


FRAME_CHANNEL_HEADER = struct.Struct("<IHH")
TRIGGER_PAYLOAD_BYTES = (2, 6, 6)
GLOBAL_TRIGGER_TAIL_BYTES = 22
CHANNEL_TRIGGER_TAIL_BYTES = 14
FFT_OPTIONS_BYTES = 28
METADATA_TAIL_BYTES = 2934


def trigger_mode(source):
    field = source.read(2)
    if len(field) != 2:
        raise ValueError("truncated trigger metadata")
    return struct.unpack("<H", field)[0]


def skip_trigger_payload(source, mode, tail_bytes):
    if mode >= len(TRIGGER_PAYLOAD_BYTES):
        raise ValueError(f"unsupported trigger mode {mode}; supply --waveform-offset")
    source.seek(TRIGGER_PAYLOAD_BYTES[mode] + tail_bytes, 1)


def metadata_end(source):
    mode = trigger_mode(source)
    source.seek(4, 1)
    if mode == 3:
        source.seek(2, 1)
        for _ in range(8):
            skip_trigger_payload(source, trigger_mode(source), CHANNEL_TRIGGER_TAIL_BYTES)
    else:
        skip_trigger_payload(source, mode, GLOBAL_TRIGGER_TAIL_BYTES)
    fft_marker = source.read(4)
    if len(fft_marker) != 4:
        raise ValueError("truncated FFT marker")
    fft_enabled, = struct.unpack("<I", fft_marker)
    return source.tell() + (FFT_OPTIONS_BYTES if fft_enabled else 0) + METADATA_TAIL_BYTES


def inspect(source, waveform_offset=None, *, raw_channel=None, raw_sink=None):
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
    if raw_channel is not None and raw_channel not in enabled_channels:
        raise ValueError(f"CH{raw_channel} is disabled in the segment")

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
                if raw_sink is not None and number == raw_channel:
                    raw_sink.write(chunk)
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


def export_raw(source, waveform_offset, channel, destination):
    # Publish the complete file without overwriting an existing destination.
    temp_path = None
    try:
        with tempfile.NamedTemporaryFile(mode="wb", dir=destination.parent,
                                         prefix=".drc-", delete=False) as temporary:
            temp_path = Path(temporary.name)
            summary = inspect(source, waveform_offset, raw_channel=channel, raw_sink=temporary)
        os.link(temp_path, destination)
        return summary
    finally:
        if temp_path is not None:
            temp_path.unlink()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("file", type=Path)
    parser.add_argument("--waveform-offset", type=lambda arg: int(arg, 0),
                        help="override the first waveform byte, in decimal or hexadecimal")
    parser.add_argument("--raw-channel", type=int, choices=range(1, 9),
                        help="channel to extract as signed 16-bit little-endian samples")
    parser.add_argument("--raw-output", type=Path, help="new raw sample file")
    args = parser.parse_args()
    if (args.raw_channel is None) != (args.raw_output is None):
        parser.error("--raw-channel and --raw-output must be used together")
    try:
        with args.file.open("rb") as source:
            if args.raw_output is None:
                summary = inspect(source, args.waveform_offset)
            else:
                summary = export_raw(source, args.waveform_offset, args.raw_channel, args.raw_output)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{parser.prog}: {error}\n")
    print(json.dumps(summary, indent=2))


if __name__ == "__main__":
    main()
