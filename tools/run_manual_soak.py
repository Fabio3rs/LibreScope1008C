"""Start or validate a manual LibreScope endurance run."""

import argparse
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys


def file_sha256(path):
    digest = hashlib.sha256()
    with Path(path).open("rb") as binary:
        for block in iter(lambda: binary.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def write_capture_metadata(path, run):
    pending = path.with_suffix(".tmp")
    with pending.open("x", encoding="utf-8") as metadata:
        json.dump(run, metadata, indent=2)
        metadata.write("\n")
    pending.replace(path)


def check_capture_result(directory, device):
    run = json.loads((directory / "run.json").read_text(encoding="utf-8"))
    if not isinstance(run, dict) or type(run.get("returncode")) is not int or run["returncode"] != 0:
        raise SystemExit("Capture has no successful daemon exit in run.json")
    argv = run.get("argv")
    if not isinstance(argv, list) or argv[1:3] != ["--device", device]:
        raise SystemExit(f"Capture was not recorded with --device {device} according to run.json")
    overruns = None
    queue_losses = None
    with (directory / "capture.log").open(encoding="utf-8", errors="replace") as log:
        for line in log:
            if match := re.fullmatch(r"Overruns de Buffer: (\d+)", line.strip()):
                overruns = int(match[1])
            if match := re.fullmatch(
                r"Blocos recusados pela fila: (\d+), abandonados na fila: (\d+)", line.strip()
            ):
                queue_losses = (int(match[1]), int(match[2]))
    if overruns != 0 or queue_losses != (0, 0):
        raise SystemExit(f"Capture summary is missing or reports losses "
                         f"(overruns={overruns}, queue rejected/abandoned={queue_losses})")
    return run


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
    capture.add_argument("--usb-timing", action="store_true",
                         help="Record USB timing and rearm diagnostics in capture.log")
    capture.add_argument("--queue-blocks", type=int, choices=range(2, 4097), metavar="2..4096",
                         help="Queue slots (default: the daemon's, 4096 with a RAM cap)")
    capture.add_argument("--flush-ms", type=int, metavar="1..60000",
                         help="Override the daemon's periodic C buffer flush interval")
    validate.add_argument("--min-span-seconds", type=int, default=28800)
    validate.add_argument("--device", choices=("usb", "sim"), default="usb",
                          help="Required capture backend for final validation (default: usb)")
    validate.add_argument("--checkpoint", action="store_true")
    validate.add_argument("--expected-gaps", type=int, default=0,
                          help="Expected gap count for a checkpoint or recovery run")
    validate.add_argument("--verify-gap-export", metavar="EXPORTER",
                          help="Verify CSV markers on a completed recovery run")
    args = parser.parse_args()

    daemon = shutil.which(args.daemon)
    if daemon is None:
        parser.error(f"Could not locate executable: {args.daemon}")
    daemon = str(Path(daemon).resolve())
    directory = args.directory.resolve()
    output = directory / "roll.lsrec"
    manifest = output.with_suffix(".lsrec.manifest.json")
    if args.action == "validate":
        if args.expected_gaps < 0:
            parser.error("Expected gap count must be nonnegative")
        if args.expected_gaps and not (args.checkpoint or args.verify_gap_export):
            parser.error("A nonzero expected gap count requires --checkpoint or --verify-gap-export")
        if args.verify_gap_export and (args.checkpoint or args.expected_gaps == 0):
            parser.error("--verify-gap-export requires a final run with a positive --expected-gaps")
        auditor = Path(__file__).with_name("audit_soak_manifest.py")
        command = [sys.executable, str(auditor), daemon, str(manifest),
                   "--min-span-seconds", str(args.min_span_seconds),
                   "--expected-gaps", str(args.expected_gaps)]
        if args.checkpoint:
            command.append("--checkpoint")
        else:
            run = check_capture_result(directory, args.device)
            if "manifest_sha256" in run:
                command.extend(["--expected-manifest-sha256", run["manifest_sha256"]])
            command.extend(["--expected-storage", "raw" if args.device == "usb" else "volts"])
            command.extend(["--expected-channel-mask", "255"])
            if args.verify_gap_export:
                command.extend(["--verify-gap-export", args.verify_gap_export])
        return subprocess.run(command).returncode

    rate = args.rate if args.rate is not None else {"usb": 10, "sim": 3}[args.device]
    if args.seconds <= 0 or args.rotate_seconds <= 0 or rate < 0:
        parser.error("Duration and rotation must be positive, and rate must be nonnegative")
    if args.usb_timing and args.device != "usb":
        parser.error("--usb-timing requires --device usb")
    if args.flush_ms is not None and not 1 <= args.flush_ms <= 60_000:
        parser.error("--flush-ms must be between 1 and 60000")
    daemon_hash = file_sha256(daemon)
    directory.mkdir()
    storage = "raw" if args.device == "usb" else "volts"
    command = [daemon, "--device", args.device, "--mode", "roll", "--rate", str(rate),
               "--channels", "8", "--storage", storage, "--duration", str(args.seconds),
               "--rotate-seconds", str(args.rotate_seconds), "--sync-on-close", "--output", str(output)]
    if args.queue_blocks is not None:
        command.extend(["--queue-blocks", str(args.queue_blocks)])
    if args.usb_timing:
        command.append("--usb-timing")
    if args.flush_ms is not None:
        command.extend(["--flush-ms", str(args.flush_ms)])
    metadata = directory / "run.json"
    run = {"started_utc": datetime.now(timezone.utc).isoformat(),
           "daemon_sha256": daemon_hash, "argv": command}
    write_capture_metadata(metadata, run)
    log = directory / "capture.log"
    print(f"Recording to {directory}. Progress is recorded in {log}.", flush=True)
    with log.open("xb") as stream:
        returncode = subprocess.run(command, stdout=stream, stderr=subprocess.STDOUT).returncode
    run.update(returncode=returncode, finished_utc=datetime.now(timezone.utc).isoformat())
    if returncode == 0:
        run["manifest_sha256"] = file_sha256(manifest)
    write_capture_metadata(metadata, run)
    return returncode if returncode >= 0 else 128 - returncode


if __name__ == "__main__":
    sys.stdout.reconfigure(errors="backslashreplace")
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        sys.exit(130)
    except (OSError, json.JSONDecodeError) as error:
        sys.exit(str(error))
