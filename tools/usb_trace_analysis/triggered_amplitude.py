"""Compare CH1 plateau and extrema estimates in complete Triggered USB windows."""
import argparse
import shutil
import statistics
import struct
import subprocess


def windows(lines, lanes):
    command = b""
    data = None
    remaining = {}
    for line in lines:
        frame, endpoint, payload = line.rstrip().split("\t")
        reply = bytes.fromhex(payload)
        if endpoint == "0x02":
            command = reply
            continue
        if command == b"\xc6\x02" and len(reply) == 2:
            data = bytearray()
            remaining = {}
        if data is None or len(command) != 2 or command[1] not in (2, 3):
            continue
        bank = command[1]
        if command[0] == 0xc6 and len(reply) == 2:
            remaining[bank] = int.from_bytes(reply, "big")
        elif command[0] == 0xa6 and remaining.get(bank, 0):
            size = min(remaining[bank], 64)
            if len(reply) < size or len(reply) > 64:
                data = None
                continue
            data.extend(reply[:size])
            remaining[bank] -= size
        if remaining == {2: 0, 3: 0}:
            if len(data) == 8000:
                yield int(frame), struct.unpack("<4000H", data)[::lanes]
            data = None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture")
    parser.add_argument("first_frame", type=int)
    parser.add_argument("last_frame", type=int)
    parser.add_argument("--bus", type=int, default=1)
    parser.add_argument("--address", type=int, default=2)
    parser.add_argument("--lanes", type=int, choices=range(1, 9), required=True)
    parser.add_argument("--points", type=int, required=True)
    parser.add_argument("--zero", type=int, required=True)
    parser.add_argument("--gain", type=float, required=True)
    parser.add_argument("--volts-per-count", type=float, required=True)
    parser.add_argument("--tshark", default=shutil.which("tshark") or r"C:\Program Files\Wireshark\tshark.exe")
    args = parser.parse_args()
    if args.first_frame < 1 or args.last_frame < args.first_frame or args.points < 1:
        parser.error("provide an ordered frame interval and a positive sample count")
    selection = (f"frame.number >= {args.first_frame} && usb.bus_id == {args.bus} "
                 f"&& usb.device_address == {args.address} && usb.capdata "
                 "&& (usb.endpoint_address == 2 || usb.endpoint_address == 0x81)")
    command = [args.tshark, "-r", args.capture, "-c", str(args.last_frame), "-Y", selection,
               "-T", "fields", "-e", "frame.number", "-e", "usb.endpoint_address", "-e", "usb.capdata"]
    trace = subprocess.run(command, capture_output=True, text=True, check=True)
    captures = list(windows(trace.stdout.splitlines(), args.lanes))
    if not captures:
        parser.exit(1, "No complete Triggered windows in the selected frames.\n")
    print("frame,plateau_vpp,extrema_vpp")
    for frame, samples in captures:
        samples = samples[:args.points]
        corrected = [int((sample - args.zero) * args.gain) for sample in samples]
        low, high = min(corrected), max(corrected)
        if low == high:
            print(f"{frame},0,0")
            continue
        middle = (low + high) / 2
        bottom = statistics.median(x for x in corrected if x < middle)
        top = statistics.median(x for x in corrected if x >= middle)
        scale = args.volts_per_count
        print(f"{frame},{(top-bottom)*scale:.9f},{(high-low)*scale:.9f}")


if __name__ == "__main__":
    main()
