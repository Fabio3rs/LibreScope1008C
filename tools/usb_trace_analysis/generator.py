#!/usr/bin/env python3
"""Report generator packets and compare complete BF/B8 and BA patterns."""

import argparse
import hashlib
import json
import subprocess


COMMAND_LENGTHS = {0xB7: 2, 0xB8: 64, 0xB9: 6, 0xBA: 1, 0xBB: 3, 0xBC: 2, 0xBF: 3}
EDITOR_POSITION_LIMIT = 1440


def analyze(rows):
    pending = None
    upload = None
    readback = None
    last_pattern = None
    selector = None
    output_enabled = None
    upload_output_enabled = None
    for frame, endpoint, payload in rows:
        if endpoint == "0x02":
            if pending:
                yield {"event": "missing_reply", "out_frame": pending[0]}
                if pending[1][0] == 0xBB:
                    output_enabled = None
                if upload:
                    yield {"event": "incomplete_upload", "positions": upload[0],
                           "received": len(upload[1])}
                upload = readback = last_pattern = None
            if payload in (b"\xb0", b"\xf4", b"\xea"):
                upload = readback = last_pattern = selector = None
                if payload != b"\xea":
                    output_enabled = None
            pending = (frame, payload) if COMMAND_LENGTHS.get(payload[0]) == len(payload) else None
            continue
        if pending is None:
            continue
        out_frame, command = pending
        opcode = command[0]
        valid = len(payload) == 64 if opcode == 0xBA else payload == command[:1]
        if opcode == 0xB8 and not valid:
            yield {"event": "unexpected_chunk_reply", "out_frame": out_frame,
                   "in_frame": frame, "reply": payload.hex()}
            continue
        pending = None
        yield {"event": "transaction", "command": command.hex(), "reply": payload.hex(),
               "out_frame": out_frame, "in_frame": frame, "valid_reply": valid}
        if opcode == 0xB7:
            upload = readback = None
            next_selector = command[1] if valid else None
            if selector != next_selector or not valid:
                last_pattern = None
            selector = next_selector
        elif opcode == 0xBB:
            output_enabled = bool(command[2]) if valid and command[2] in (0, 1) else None
        elif opcode == 0xBF:
            count = int.from_bytes(command[1:], "little")
            upload = (count, bytearray(), 1) if valid and count else None
            upload_output_enabled = output_enabled
            readback = last_pattern = None
        elif opcode == 0xB8 and upload:
            count, positions, index = upload
            if command[1] != index:
                yield {"event": "invalid_chunk", "out_frame": out_frame, "expected_index": index}
                upload = None
                continue
            part = command[2:]
            length = min(len(part), count - len(positions))
            positions.extend(part[:length])
            if len(positions) == count:
                last_pattern = bytes(positions)
                yield {"event": "upload", "positions": count, "chunks": index,
                       "output_enabled_at_bf": upload_output_enabled,
                       "payload_sha256": hashlib.sha256(last_pattern).hexdigest(),
                       "final_padding_zero": not any(part[length:]), "out_frame": out_frame}
                upload = None
            else:
                upload = (count, positions, index + 1)
        elif opcode == 0xBA:
            if not valid:
                readback = None
                continue
            if readback is None:
                count = int.from_bytes(payload[:2], "little")
                if not 1 <= count <= EDITOR_POSITION_LIMIT:
                    yield {"event": "readback_length_outside_editor", "positions": count,
                           "in_frame": frame}
                    continue
                readback = (count, bytearray(), frame)
                payload = payload[2:]
            count, positions, first_frame = readback
            positions.extend(payload[:count - len(positions)])
            if len(positions) == count:
                yield {"event": "readback", "positions": count, "first_in_frame": first_frame,
                       "last_in_frame": frame,
                       "matches_upload": bytes(positions) == last_pattern if last_pattern is not None else None}
                readback = None
    if pending:
        yield {"event": "missing_reply", "out_frame": pending[0]}
    for event, state in (("incomplete_upload", upload), ("incomplete_readback", readback)):
        if state:
            yield {"event": event, "positions": state[0], "received": len(state[1])}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture")
    parser.add_argument("--bus", required=True, type=int)
    parser.add_argument("--device", required=True, type=int)
    parser.add_argument("--tshark", default="tshark")
    args = parser.parse_args()
    display_filter = (f"usb.bus_id == {args.bus} && usb.device_address == {args.device} && "
                      "usb.capdata && (usb.endpoint_address == 0x02 || usb.endpoint_address == 0x81)")
    command = [args.tshark, "-r", args.capture, "-Y", display_filter, "-T", "fields",
               "-e", "frame.number", "-e", "usb.endpoint_address", "-e", "usb.capdata"]
    with subprocess.Popen(command, stdout=subprocess.PIPE, text=True) as proc:
        rows = ((int(frame), endpoint, bytes.fromhex(payload))
                for frame, endpoint, payload in (line.split() for line in proc.stdout))
        for event in analyze(rows):
            print(json.dumps(event))
        return proc.wait()


if __name__ == "__main__":
    raise SystemExit(main())
