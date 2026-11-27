"""Inspect SET channel records and optionally edit scale and probe indices in a copy."""

import argparse
import json
from pathlib import Path
import struct


INPUT_VOLTS_PER_DIVISION = (0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0)
PROBE_FACTORS = (1, 10, 100, 1000, 10000, 20, 10, 100, 100, 1000, 100, 1000)


def inspect(source):
    prefix = source.read(0x24)
    if len(prefix) < 0x24 or prefix[:14] != "HTK-DSO".encode("utf-16le"):
        raise ValueError("missing SET header or channel table")
    channels = []
    for number in range(1, 9):
        offset = source.tell()
        marker = source.read(4)
        if len(marker) != 4:
            raise ValueError(f"truncated channel marker at {offset:#x}")
        flag, = struct.unpack("<I", marker)
        channel = dict(channel=number, offset=offset, flag=flag)
        if flag:
            fields = source.read(26)
            if len(fields) != 26:
                raise ValueError(f"truncated channel record at {offset:#x}")
            channel["fields"] = struct.unpack("<HHHIIHHII", fields)
            scale_index, probe_index = channel["fields"][0], channel["fields"][2]
            channel["vertical_scale_index"] = scale_index
            channel["probe_index"] = probe_index
            if scale_index < len(INPUT_VOLTS_PER_DIVISION):
                channel["input_volts_per_division"] = INPUT_VOLTS_PER_DIVISION[scale_index]
            if probe_index < len(PROBE_FACTORS):
                channel["probe_factor"] = PROBE_FACTORS[probe_index]
            if "input_volts_per_division" in channel and "probe_factor" in channel:
                channel["display_volts_per_division"] = (
                    channel["input_volts_per_division"] * channel["probe_factor"]
                )
        channels.append(channel)
    return dict(channel_reference=struct.unpack_from("<H", prefix, 0x22)[0],
                channels=channels, next_offset=source.tell())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("file", type=Path)
    parser.add_argument("--output", type=Path, help="write edited SET to a new file")
    parser.add_argument("--channel", type=int, choices=range(1, 9))
    parser.add_argument("--vertical-scale-index", type=int, choices=range(len(INPUT_VOLTS_PER_DIVISION)))
    parser.add_argument("--probe-index", type=int, choices=range(len(PROBE_FACTORS)))
    args = parser.parse_args()
    edits = ((args.vertical_scale_index, 4), (args.probe_index, 8))
    has_edits = any(value is not None for value, _ in edits)
    if has_edits != (args.output is not None) or has_edits != (args.channel is not None):
        parser.error("editing requires --output, --channel and at least one index")
    try:
        with args.file.open("rb") as source:
            result = inspect(source)
            if has_edits:
                channel = result["channels"][args.channel - 1]
                if not channel["flag"]:
                    raise ValueError("selected channel has no scale and probe fields")
                if len(source.read(6)) != 6:
                    raise ValueError("missing configuration after the channel table")
                source.seek(0)
                data = bytearray(source.read())
                for value, field_offset in edits:
                    if value is not None:
                        struct.pack_into("<H", data, channel["offset"] + field_offset, value)
        if has_edits:
            with args.output.open("xb") as output:
                output.write(data)
        else:
            print(json.dumps(result))
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
