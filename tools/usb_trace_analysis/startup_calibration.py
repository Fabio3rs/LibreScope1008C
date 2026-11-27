"""Reproduce the startup calibration comparison for nova_saida.pcapng."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess

from triggered_amplitude import windows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("--tshark", default=shutil.which("tshark") or "tshark")
    args = parser.parse_args()
    with args.capture.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    if digest != "0774a28a3f24d1705a3d7d73275c2efa1ac863e5f7cebd952965426dc95d880b":
        parser.error("capture SHA-256 does not match the documented fixture")

    selection = ("frame.number >= 37 && usb.bus_id == 1 && usb.device_address == 2 && usb.capdata "
                 "&& (usb.endpoint_address == 2 || usb.endpoint_address == 0x81)")
    trace = subprocess.run([
        args.tshark, "-r", str(args.capture), "-c", "1744", "-Y", selection,
        "-T", "fields", "-e", "frame.number", "-e", "usb.endpoint_address", "-e", "usb.capdata",
    ], capture_output=True, text=True, check=True)
    lines = trace.stdout.splitlines()
    replies = {}
    for line in lines:
        frame, endpoint, payload = line.split("\t")
        if endpoint == "0x81":
            replies[int(frame)] = bytes.fromhex(payload)

    offsets = replies[40] + replies[44]
    amplitude = replies[52] + replies[56] + replies[60]
    words = struct.unpack("<64H", offsets)
    captures = list(windows(lines, lanes=1))
    if [frame for frame, _ in captures] != [652, 1188, 1724]:
        raise SystemExit("unexpected startup capture windows")

    results = []
    for group, (frame, samples) in enumerate(captures, start=1):
        if len(samples) != 4000 or max(samples) > 4095:
            raise SystemExit(f"unexpected ADC payload at frame {frame}")
        factory = words[group * 8:group * 8 + 8]
        ground = [sum(samples[channel::8]) // 500 for channel in range(8)]
        results.append({
            "range_code": group,
            "last_frame": frame,
            "factory_zero": factory,
            "inferred_ground_zero": ground,
            "delta_counts": [a - b for a, b in zip(ground, factory)],
        })
    print(json.dumps({
        "offset_sha256": hashlib.sha256(offsets).hexdigest(),
        "amplitude_sha256": hashlib.sha256(amplitude).hexdigest(),
        "amplitude_unchanged": amplitude == replies[1736] + replies[1740] + replies[1744],
        "calibration_temperature_word": int.from_bytes(replies[48], "little"),
        "calibration_temperature_unchanged": replies[48] == replies[1732],
        "ranges": results,
    }, indent=2))


if __name__ == "__main__":
    main()
