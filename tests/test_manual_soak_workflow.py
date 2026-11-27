"""Exercise the operator's capture and acceptance commands without USB hardware."""

import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile


script, daemon = map(Path, sys.argv[1:])
with tempfile.TemporaryDirectory() as directory:
    capture_dir = Path(directory) / "new capture"
    capture = [sys.executable, script, "capture", daemon, capture_dir,
               "--device", "sim", "--seconds", "4", "--rotate-seconds", "1"]
    invalid_flush = subprocess.run([*capture, "--flush-ms", "0"], capture_output=True, text=True)
    assert invalid_flush.returncode == 2 and "--flush-ms must be between" in invalid_flush.stderr
    unsupported_timing = subprocess.run([*capture, "--usb-timing"], capture_output=True, text=True)
    assert unsupported_timing.returncode == 2 and "--usb-timing requires" in unsupported_timing.stderr
    assert not capture_dir.exists()
    subprocess.run([*capture, "--flush-ms", "2000"], check=True)
    validate_usb = [sys.executable, script, "validate", daemon, capture_dir]
    wrong_device = subprocess.run([*validate_usb, "--min-span-seconds", "3"], capture_output=True, text=True)
    assert wrong_device.returncode == 1 and "not recorded with --device usb" in wrong_device.stderr
    validate = [*validate_usb, "--device", "sim"]
    report = json.loads(subprocess.check_output([*validate, "--min-span-seconds", "3"]))
    assert report["final"] is True and report["segments"] >= 2 and report["gaps"] == 0

    short = subprocess.run(validate, capture_output=True, text=True)
    assert short.returncode == 1 and "Verified span too short" in short.stderr
    invalid_acceptance = subprocess.run([*validate, "--expected-gaps", "1"], capture_output=True, text=True)
    assert invalid_acceptance.returncode == 2 and "requires --checkpoint" in invalid_acceptance.stderr
    recovery = subprocess.run(
        [*validate, "--min-span-seconds", "3", "--expected-gaps", "1", "--verify-gap-export", "unused"],
        capture_output=True, text=True)
    assert recovery.returncode == 1 and "Expected 1 gaps, found 0" in recovery.stderr
    wrong_gap_count = subprocess.run(
        [*validate, "--checkpoint", "--min-span-seconds", "3", "--expected-gaps", "1"],
        capture_output=True, text=True)
    assert wrong_gap_count.returncode == 1 and "Expected 1 gaps, found 0" in wrong_gap_count.stderr

    metadata = capture_dir / "run.json"
    original = metadata.read_bytes()
    run = json.loads(original)
    assert run["returncode"] == 0 and run["finished_utc"]
    assert run["daemon_sha256"] == hashlib.sha256(daemon.read_bytes()).hexdigest()
    assert run["argv"][-2:] == ["--flush-ms", "2000"]
    manifest = capture_dir / "roll.lsrec.manifest.json"
    manifest_bytes = manifest.read_bytes()
    assert run["manifest_sha256"] == report["manifest_sha256"] == hashlib.sha256(manifest_bytes).hexdigest()
    manifest.write_bytes(manifest_bytes + b"\n")
    wrong_manifest = subprocess.run([*validate, "--min-span-seconds", "3"], capture_output=True, text=True)
    assert wrong_manifest.returncode == 1 and "Manifest SHA-256 differs" in wrong_manifest.stderr
    manifest.write_bytes(manifest_bytes)
    assert not metadata.with_suffix(".tmp").exists()
    run["argv"][2] = "usb"
    metadata.write_text(json.dumps(run), encoding="utf-8")
    wrong_storage = subprocess.run([*validate_usb, "--min-span-seconds", "3"], capture_output=True, text=True)
    assert wrong_storage.returncode == 1 and "Expected raw storage, found volts" in wrong_storage.stderr
    metadata.write_bytes(original)
    duplicate = subprocess.run(capture, capture_output=True, text=True)
    assert duplicate.returncode == 1 and metadata.read_bytes() == original

    log = capture_dir / "capture.log"
    contents = log.read_bytes()
    assert b"Overruns de Buffer: 0" in contents
    log.write_bytes(contents.replace(b"Overruns de Buffer: 0", b"Overruns de Buffer: 1"))
    overrun = subprocess.run([*validate, "--min-span-seconds", "3"], capture_output=True, text=True)
    assert overrun.returncode == 1 and "overruns=1" in overrun.stderr
