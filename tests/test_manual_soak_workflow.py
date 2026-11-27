"""Exercise the operator's capture and acceptance commands without USB hardware."""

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
    unsupported_timing = subprocess.run([*capture, "--usb-timing"], capture_output=True, text=True)
    assert unsupported_timing.returncode == 2 and "--usb-timing requires" in unsupported_timing.stderr
    assert not capture_dir.exists()
    subprocess.run(capture, check=True)
    validate = [sys.executable, script, "validate", daemon, capture_dir]
    report = json.loads(subprocess.check_output([*validate, "--min-span-seconds", "3"]))
    assert report["final"] is True and report["segments"] >= 2 and report["gaps"] == 0

    short = subprocess.run(validate, capture_output=True, text=True)
    assert short.returncode == 1 and "Verified span too short" in short.stderr

    metadata = capture_dir / "run.json"
    original = metadata.read_bytes()
    duplicate = subprocess.run(capture, capture_output=True, text=True)
    assert duplicate.returncode == 1 and metadata.read_bytes() == original

    log = capture_dir / "capture.log"
    contents = log.read_bytes()
    assert b"Overruns de Buffer: 0" in contents
    log.write_bytes(contents.replace(b"Overruns de Buffer: 0", b"Overruns de Buffer: 1"))
    overrun = subprocess.run([*validate, "--min-span-seconds", "3"], capture_output=True, text=True)
    assert overrun.returncode == 1 and "overruns=1" in overrun.stderr
