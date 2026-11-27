"""Verify the simulator daemon reports a real OS write failure and exits nonzero."""
from multiprocessing.connection import Listener
import hashlib
import json
import os
import re
import signal
from pathlib import Path
import subprocess
import sys
import threading
import tempfile
import uuid


def run(failing_output, **kwargs):
    return subprocess.run(
        [sys.argv[1], "--device", "sim", "--output", str(failing_output),
         "--duration", "2", "--verify", "--overwrite"],
        capture_output=True, timeout=10, **kwargs,
    )


if os.name == "nt":
    address = r"\\.\pipe\lsrec-" + uuid.uuid4().hex
    headers = []
    with Listener(address, family="AF_PIPE") as listener:
        def close_after_header():
            with listener.accept() as connection:
                headers.append(connection.recv_bytes()[:8])

        reader = threading.Thread(target=close_after_header, daemon=True)
        reader.start()
        result = run(address)
        reader.join(timeout=2)
    if headers != [b"LSREC03\0"]:
        raise RuntimeError("The named pipe did not receive the LSREC header")
    if b"Blocos confirmados por flush: 0," not in result.stderr:
        raise RuntimeError(f"Unexpected block count after the pipe closed: {result.stderr!r}")
    counts = re.search(rb"descartados: (\d+), recusados pela fila: (\d+), abandonados na fila: (\d+)", result.stderr)
    if not counts or int(counts[1]) != int(counts[2]) + int(counts[3]):
        raise RuntimeError(f"Missing or inconsistent queue loss counters: {result.stderr!r}")
elif sys.platform.startswith("linux"):
    import resource

    def allow_only_header():
        signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
        resource.setrlimit(resource.RLIMIT_FSIZE, (64, 64))

    with tempfile.TemporaryDirectory() as root:
        output = Path(root) / "limited.lsrec"
        result = run(output, preexec_fn=allow_only_header)
        data = output.read_bytes()
    if len(data) != 64 or not data.startswith(b"LSREC03\0"):
        raise RuntimeError("The capture did not persist exactly its header")
    if b"Blocos confirmados por flush: 0," not in result.stderr:
        raise RuntimeError(f"Unexpected block count at the file size limit: {result.stderr!r}")
else:
    output = Path("/dev/full")
    if not output.is_char_device():
        sys.exit(77)
    result = run(output)

if result.returncode != 1 or b"I/O error" not in result.stderr:
    raise RuntimeError(f"Exit {result.returncode}, output: {result.stdout!r} {result.stderr!r}")
if b"[VALIDACAO OK]" in result.stdout:
    raise RuntimeError("The daemon verified a failed recording")
if b"[SEM DADOS]" in result.stderr:
    raise RuntimeError("The daemon reported a write failure as an empty acquisition")

if sys.platform.startswith("linux"):
    def allow_one_complete_block():
        signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
        resource.setrlimit(resource.RLIMIT_FSIZE, (40_000, 40_000))

    with tempfile.TemporaryDirectory() as directory:
        source = Path(directory) / "partial.lsrec"
        recovered = Path(directory) / "recovered.lsrec"
        failure = subprocess.run(
            [sys.argv[1], "--device", "sim", "--channels", "2", "--samples", "12000",
             "--output", str(source), "--verify"],
            preexec_fn=allow_one_complete_block, capture_output=True, timeout=5,
        )
        if failure.returncode != 1 or b"I/O error" not in failure.stderr:
            raise RuntimeError(f"Expected a file-size limit failure: {failure!r}")
        partial = source.read_bytes()
        if len(partial) != 40_000:
            raise RuntimeError(f"Expected a partially written capture, got {len(partial)} bytes")
        original_hash = hashlib.sha256(partial).digest()
        before = json.loads(subprocess.run(
            [sys.argv[1], "--audit", str(source)], capture_output=True, timeout=5,
        ).stdout)
        if not before["is_truncated"] or int(before["total_blocks"]) != 1:
            raise RuntimeError(f"Expected one intact block followed by a truncated block: {before}")
        subprocess.run([sys.argv[2], str(source), str(recovered)], check=True, timeout=5)
        after = json.loads(subprocess.run(
            [sys.argv[1], "--audit", str(recovered)], capture_output=True, timeout=5,
        ).stdout)
        if (after["status"] != "RecordedGaps" or not after["has_terminal_gap"] or
                int(after["gaps_detected"]) != 1 or int(after["corrupted_blocks"]) != 0 or
                after["total_samples_per_channel"] != before["total_samples_per_channel"] or
                after["last_verified_sequence"] != before["last_verified_sequence"]):
            raise RuntimeError(f"Recovery did not preserve the valid prefix and terminal gap: {after}")
        if hashlib.sha256(source.read_bytes()).digest() != original_hash:
            raise RuntimeError("Recovery modified the original recording")

# Opt in on Linux hosts that provide strace fault injection and permit ptrace.
if sys.platform.startswith("linux") and (strace := os.environ.get("LIBRESCOPE_STRACE")):
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        for rotate in (False, True):
            capture = root / ("rotated.lsrec" if rotate else "single.lsrec")
            trace = capture.with_suffix(".trace")
            args = [sys.argv[1], "--device", "sim", "--channels", "2", "--samples", "12000",
                    "--duration", "0", "--sync-on-close", "--verify", "--output", str(capture)]
            if rotate:
                args.extend(("--rotate-bytes", "33000"))
            nth = 3 if rotate else 2
            failure = subprocess.run(
                [strace, "-f", "-qq", "-yy", "-e", "trace=fsync",
                 "-e", f"inject=fsync:error=EIO:when={nth}", "-o", str(trace), *args],
                capture_output=True, timeout=10,
            )
            directory_sync = rb"fsync\(\d+<" + re.escape(os.fsencode(root.resolve())) + rb">\)\s+= -1 EIO"
            syscall_log = trace.read_bytes()
            if (failure.returncode != 1 or b"sincronizar" not in failure.stderr or
                    b"diretorio" not in failure.stderr or b"[VALIDACAO OK]" in failure.stdout or
                    not re.search(directory_sync, syscall_log)):
                raise RuntimeError(f"Directory fsync failure was not propagated: {failure!r} {syscall_log!r}")
