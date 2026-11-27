"""Check the audit against a real recording with loss at a rotation boundary."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

fixture, daemon, audit = map(Path, sys.argv[1:])
with tempfile.TemporaryDirectory() as directory:
    base = Path(directory) / "capture.lsrec"
    subprocess.run([fixture, base], check=True)
    manifest = base.with_suffix(".lsrec.manifest.json")
    command = [sys.executable, audit, daemon, manifest]

    rejected = subprocess.run(command, capture_output=True, text=True)
    assert rejected.returncode == 1
    assert "Expected 0 gaps, found 1" in rejected.stderr

    accepted = subprocess.run([*command, "--expected-gaps", "1"],
                              check=True, capture_output=True, text=True)
    report = json.loads(accepted.stdout)
    assert report["final"] and report["gaps"] == 1
    assert report["blocks"] == 3 and report["samples_per_channel"] == 12
    assert report["max_between_segments_location"]["segment"] == 2
    assert report["max_between_segments_location"]["end_sequence"] == 2
