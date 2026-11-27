"""Inspect the SET prefix and channel records established in legacy-formats.md."""

import argparse
import json
from pathlib import Path
import struct


def inspect(path):
    with path.open("rb") as source:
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
                channel["vertical_scale_index"] = channel["fields"][0]
                channel["probe_index"] = channel["fields"][2]
            channels.append(channel)
        return dict(channel_reference=struct.unpack_from("<H", prefix, 0x22)[0],
                    channels=channels, next_offset=source.tell())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("file", type=Path)
    args = parser.parse_args()
    try:
        result = inspect(args.file)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{args.file}: {error}\n")
    print(json.dumps(result))


if __name__ == "__main__":
    main()
