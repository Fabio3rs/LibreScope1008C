"""Extract A2 transaction phases from a Windows USBPcap trace as CSV (microseconds)."""

import argparse
import csv
from decimal import Decimal
from pathlib import Path
import shutil
import subprocess
import sys


def transactions(lines):
    previous = None
    pending = None
    completed = None
    for line in lines:
        frame, seconds, irp, direction, endpoint, status, payload = line.rstrip("\r\n").split("\t")
        now = int(Decimal(seconds) * 1_000_000)
        if direction == "0x00" and endpoint == "0x02":
            if completed is not None:
                completed["ack_to_next_out_us"] = now - ack_time
                yield completed
                completed = None
            if pending is not None:
                raise ValueError(f"incomplete A2 at frame {pending['frame']} before frame {frame}")
            if payload == "b0":
                previous = None
            if payload.startswith("a2") and len(payload) == 18:
                relation = "first" if previous is None else "same" if previous == payload else "changed"
                pending = dict(frame=frame, payload=payload, relation=relation)
                out_time, out_irp = now, irp
            continue
        if pending is None:
            continue
        if "out_us" not in pending and (direction, endpoint, irp) == ("0x01", "0x02", out_irp):
            if int(status, 16):
                raise ValueError(f"A2 OUT failed at frame {frame}: {status}")
            pending["out_us"] = now - out_time
            out_done = now
        elif "out_us" in pending and "host_submit_us" not in pending and (direction, endpoint) == ("0x00", "0x81"):
            pending["host_submit_us"] = now - out_done
            in_time, in_irp = now, irp
        elif "host_submit_us" in pending and (direction, endpoint, irp) == ("0x01", "0x81", in_irp):
            if int(status, 16) or payload != "a2":
                raise ValueError(f"invalid A2 ACK at frame {frame}: {status}, {payload}")
            pending["in_wait_us"] = now - in_time
            ack_time = now
            previous = pending["payload"]
            completed, pending = pending, None
        else:
            raise ValueError(f"ambiguous transfer at frame {frame} during A2 from {pending['frame']}")
    if pending is not None:
        raise ValueError(f"trace ended during A2 from frame {pending['frame']}")
    if completed is not None:
        yield completed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("--bus", type=int, default=1)
    parser.add_argument("--address", type=int, default=2)
    parser.add_argument("--tshark", default=shutil.which("tshark") or r"C:\Program Files\Wireshark\tshark.exe")
    args = parser.parse_args()
    selection = (f"usb.bus_id == {args.bus} && usb.device_address == {args.address} && "
                 "(usb.endpoint_address == 0x02 || usb.endpoint_address == 0x81)")
    command = [args.tshark, "-r", str(args.capture), "-Y", selection, "-T", "fields"]
    for field in ("frame.number", "frame.time_relative", "usb.irp_id", "usb.irp_info.direction",
                  "usb.endpoint_address", "usb.usbd_status", "usb.capdata"):
        command.extend(("-e", field))
    writer = csv.DictWriter(sys.stdout, ("frame", "payload", "relation", "out_us", "host_submit_us",
                                         "in_wait_us", "ack_to_next_out_us"), lineterminator="\n")
    writer.writeheader()
    with subprocess.Popen(command, stdout=subprocess.PIPE, text=True) as process:
        try:
            writer.writerows(transactions(process.stdout))
        finally:
            process.stdout.close()
        return process.wait()


if __name__ == "__main__":
    sys.exit(main())
