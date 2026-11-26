"""Exercise a stalled capture sink through the actual recorder."""
from contextlib import nullcontext
import json
from multiprocessing.connection import Listener
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import uuid

if os.name != "nt" and not hasattr(os, "mkfifo"):
    sys.exit(77)

daemon = Path(sys.argv[1]).resolve()
resume = "--resume" in sys.argv[2:]
with tempfile.TemporaryDirectory() as root:
    windows = os.name == "nt"
    address = r"\\.\pipe\lsrec-stall-" + uuid.uuid4().hex if windows else Path(root) / "sink"
    if not windows:
        os.mkfifo(address, mode=0o600)
    duration = 0.4 if windows else 2.0
    stall = 2 * duration
    if resume:
        duration = 4 * stall
    capture = Path(root) / "stall.lsrec"
    errors = []
    with (Listener(address, family="AF_PIPE") if windows else nullcontext()) as listener:
        def receive():
            try:
                if not windows:
                    with address.open("rb", buffering=0) as source, capture.open("wb") as output:
                        output.write(source.read(1))
                        time.sleep(stall)
                        shutil.copyfileobj(source, output)
                    return
                with listener.accept() as peer, capture.open("wb") as output:
                    output.write(peer.recv_bytes())
                    time.sleep(stall)
                    while True:
                        try:
                            output.write(peer.recv_bytes())
                        except EOFError:
                            break
            except Exception as error:
                errors.append(error)

        reader = threading.Thread(target=receive, daemon=True)
        reader.start()
        result = subprocess.run([daemon, "--device", "sim", "--channel-mask", "255", "--rate", "3",
                                 "--output", address, "--overwrite", "--duration", str(duration),
                                 "--queue-policy", "drop", "--queue-blocks", "8"], capture_output=True, timeout=24 if resume else 12)
        reader.join(timeout=3)
        if reader.is_alive() or errors:
            raise RuntimeError(f"Stalled pipe did not drain: {errors}")
    if result.returncode != 0:
        raise RuntimeError(result.stdout + result.stderr)
    counters = re.search(rb"Blocos recusados pela fila: (\d+), abandonados na fila: (\d+)", result.stdout)
    if not counters or int(counters[1]) == 0 or int(counters[2]) != 0:
        raise RuntimeError(f"Stall did not induce a queue rejection: {result.stdout!r}")
    if resume:
        progress = re.findall(rb"Fila pico: (\d+)/8 \| Fila recusados: (\d+) \| Fila abandonados: (\d+)", result.stdout)
        if not any(int(peak) == 8 and int(rejected) > 0 and int(abandoned) == 0
                   for peak, rejected, abandoned in progress):
            raise RuntimeError(f"Live status did not report the queue saturation: {result.stdout!r}")
    inspection_timeout = 30 if resume else 8
    scan = subprocess.run([daemon, "--scan-gaps", capture], capture_output=True, check=True,
                          timeout=inspection_timeout)
    events = [json.loads(line) for line in scan.stdout.splitlines()]
    gaps = [event for event in events if event["event"] == "gap"]
    if resume:
        if not gaps or any(gap["resumed_sequence"] is None or gap["expected_sequence"] is None for gap in gaps):
            raise RuntimeError(f"Expected readable data after a queue gap: {events!r}")
        missing = [int(gap["resumed_sequence"]) - int(gap["expected_sequence"]) for gap in gaps]
        if [gap["missing_sequence_count"] for gap in gaps] != [str(count) for count in missing]:
            raise RuntimeError(f"Gap report did not preserve the sequence counts: {gaps!r}")
        if min(missing) <= 0 or sum(missing) != int(counters[1]):
            raise RuntimeError(f"Recorded gap lengths {missing} disagree with {int(counters[1])} queue rejections")
    elif len(gaps) != 1 or gaps[0]["resumed_sequence"] is not None or gaps[0]["missing_sequence_count"] is not None:
        raise RuntimeError(f"Expected exactly one terminal gap: {events!r}")
    if int(events[-1]["gap_regions"]) != len(gaps) or int(events[-1]["readable_blocks"]) == 0:
        raise RuntimeError(f"Expected a readable capture with accounted gaps: {events!r}")
    strict = subprocess.run([daemon, "--verify-file", capture], capture_output=True, timeout=inspection_timeout)
    if strict.returncode != 1:
        raise RuntimeError("Strict verification accepted a queue gap")
