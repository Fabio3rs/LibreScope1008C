"""Kill a real recovery after staging starts and verify safe retry."""
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time
import zlib

recovery = Path(sys.argv[1]).resolve()
acqd = Path(sys.argv[2]).resolve()


def digest(path):
    with path.open("rb") as stream:
        sha = hashlib.sha256()
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            sha.update(chunk)
        return sha.digest()


with tempfile.TemporaryDirectory() as root:
    directory = Path(root)
    source = directory / "source.lsrec"
    destination = directory / "output.lsrec"
    with source.open("wb") as stream:
        header = struct.pack("<8sIIQdBBBBdQ8s", b"LSREC03\0", 3, 64, 1_000_000_000,
                             100_000.0, 1, 0, 1, 3, 100_000.0, 0, b"")
        stream.write(header + struct.pack("<I", zlib.crc32(header)))
        payload = bytes(256 * 1024)
        for sequence in range(256):
            block = struct.pack("<IQQIIBBBB", 0xAA55BEEF, sequence,
                                1_000_000_000 + sequence * 700_000_000,
                                len(payload) // 4, len(payload), 1, 0, 0, 0)
            crc = zlib.crc32(payload, zlib.crc32(block))
            stream.write(block + struct.pack("<I", crc) + payload)
    original = digest(source)

    with subprocess.Popen([recovery, source, destination],
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL) as child:
        staged = None
        try:
            deadline = time.monotonic() + 12
            while child.poll() is None and time.monotonic() < deadline:
                for candidate in directory.glob(".librescope-output-*/payload"):
                    try:
                        size = candidate.stat().st_size
                    except FileNotFoundError:
                        continue
                    if size > 64:
                        staged = candidate
                        break
                if staged is not None:
                    break
                time.sleep(0.005)
        finally:
            if child.poll() is None:
                child.kill()
            child.wait(timeout=5)
        assert staged is not None and child.returncode != 0, "Recovery was not interrupted during staging"

    assert not destination.exists()
    assert staged.stat().st_size > 64
    assert digest(source) == original

    subprocess.run([recovery, source, destination], check=True, timeout=12)
    subprocess.run([acqd, "--verify-file", destination, "--expect-blocks", "256"], check=True, timeout=8)
    assert digest(source) == original
    assert list(directory.glob(".librescope-output-*/payload")) == [staged]
