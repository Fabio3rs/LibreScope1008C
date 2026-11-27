"""Start or validate a manual LibreScope endurance run."""

import argparse
from datetime import datetime, timezone
import json
from pathlib import Path
import shutil
import subprocess
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    actions = parser.add_subparsers(dest="action", required=True)
    capture = actions.add_parser("capture", help="Record into a new directory")
    validate = actions.add_parser("validate", help="Audit a completed run or a checkpoint")
    for action in (capture, validate):
        action.add_argument("daemon", help="Path to librescope_acqd or its executable name")
        action.add_argument("directory", type=Path)
    capture.add_argument("--device", choices=("usb", "sim"), default="usb")
    capture.add_argument("--rate", type=int, help="Acquisition rate index (USB: 10, sim: 3)")
    capture.add_argument("--seconds", type=int, default=28810)
    capture.add_argument("--rotate-seconds", type=int, default=300)
    capture.add_argument("--queue-blocks", type=int, default=64, choices=range(2, 4097),
                         metavar="2..4096")
    validate.add_argument("--min-span-seconds", type=int, default=28800)
    validate.add_argument("--checkpoint", action="store_true")
    args = parser.parse_args()

    daemon = shutil.which(args.daemon)
    if daemon is None:
        parser.error(f"Could not locate executable: {args.daemon}")
    daemon = str(Path(daemon).resolve())
    directory = args.directory.resolve()
    output = directory / "roll.lsrec"
    if args.action == "validate":
        auditor = Path(__file__).with_name("audit_soak_manifest.py")
        command = [sys.executable, str(auditor), daemon, str(output) + ".manifest.json",
                   "--min-span-seconds", str(args.min_span_seconds), "--expected-gaps", "0"]
        if args.checkpoint:
            command.append("--checkpoint")
        return subprocess.run(command).returncode

    rate = args.rate if args.rate is not None else {"usb": 10, "sim": 3}[args.device]
    if args.seconds <= 0 or args.rotate_seconds <= 0 or rate < 0:
        parser.error("Duration and rotation must be positive, and rate must be nonnegative")
    directory.mkdir()
    storage = "raw" if args.device == "usb" else "volts"
    command = [daemon, "--device", args.device, "--mode", "roll", "--rate", str(rate),
               "--channels", "8", "--storage", storage, "--duration", str(args.seconds),
               "--rotate-seconds", str(args.rotate_seconds), "--queue-blocks", str(args.queue_blocks),
               "--sync-on-close", "--output", str(output)]
    metadata = directory / "run.json"
    run = {"started_utc": datetime.now(timezone.utc).isoformat(), "argv": command}
    metadata.write_text(json.dumps(run, indent=2) + "\n", encoding="utf-8")
    log = directory / "capture.log"
    print(f"Recording to {directory}. Progress is recorded in {log}.", flush=True)
    with log.open("xb") as stream:
        returncode = subprocess.run(command, stdout=stream, stderr=subprocess.STDOUT).returncode
    run.update(returncode=returncode, finished_utc=datetime.now(timezone.utc).isoformat())
    metadata.write_text(json.dumps(run, indent=2) + "\n", encoding="utf-8")
    return returncode if returncode >= 0 else 128 - returncode


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        sys.exit(130)
    except OSError as error:
        sys.exit(str(error))
