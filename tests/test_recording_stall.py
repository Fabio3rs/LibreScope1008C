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
with tempfile.TemporaryDirectory() as root:
    windows = os.name == "nt"
    address = r"\\.\pipe\lsrec-stall-" + uuid.uuid4().hex if windows else Path(root) / "sink"
    if not windows:
        os.mkfifo(address, mode=0o600)
    duration = 0.4 if windows else 2.0
    capture = Path(root) / "stall.lsrec"
    errors = []
    with (Listener(address, family="AF_PIPE") if windows else nullcontext()) as listener:
        def receive():
            try:
                if not windows:
                    with address.open("rb", buffering=0) as source, capture.open("wb") as output:
                        output.write(source.read(1))
                        time.sleep(2 * duration)
                        shutil.copyfileobj(source, output)
                    return
                with listener.accept() as peer, capture.open("wb") as output:
                    output.write(peer.recv_bytes())
                    # Hold the stream beyond capture duration to leave no room for a resumed block.
                    time.sleep(2 * duration)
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
                                 "--queue-policy", "drop"], capture_output=True, timeout=12)
        reader.join(timeout=3)
        if reader.is_alive() or errors:
            raise RuntimeError(f"Stalled pipe did not drain: {errors}")
    if result.returncode != 0:
        raise RuntimeError(result.stdout + result.stderr)
    counters = re.search(rb"Blocos recusados pela fila: (\d+), abandonados na fila: (\d+)", result.stdout)
    if not counters or int(counters[1]) == 0 or int(counters[2]) != 0:
        raise RuntimeError(f"Stall did not induce a queue rejection: {result.stdout!r}")
    scan = subprocess.run([daemon, "--scan-gaps", capture], capture_output=True, check=True, timeout=8)
    events = [json.loads(line) for line in scan.stdout.splitlines()]
    if (len(events) != 2 or events[0]["event"] != "gap" or events[0]["resumed_sequence"] is not None
            or events[1]["gap_regions"] != "1" or int(events[1]["readable_blocks"]) == 0):
        raise RuntimeError(f"Expected readable prefix and a terminal gap: {events!r}")
    strict = subprocess.run([daemon, "--verify-file", capture], capture_output=True, timeout=8)
    if strict.returncode != 1:
        raise RuntimeError("Strict verification accepted a terminal gap")
