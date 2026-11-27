"""Verify that a failed sync reports an error without modifying the source."""

import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib


recovery, injector = map(Path, sys.argv[1:])
with tempfile.TemporaryDirectory() as name:
    directory = Path(name)
    source = directory / "source.lsrec"
    header = struct.pack("<8sIIQdBBBBdQ8s", b"LSREC03\0", 3, 64, 1_000_000_000,
                         100_000.0, 1, 0, 1, 3, 100_000.0, 0, b"")
    payload = struct.pack("<4f", 0.0, -1.5, 2.0, 0.0)
    block = struct.pack("<IQQIIBBBB", 0xAA55BEEF, 0, 1_000_000_000, 4, len(payload), 1, 0, 0, 0)
    contents = (header + struct.pack("<I", zlib.crc32(header)) + block +
                struct.pack("<I", zlib.crc32(payload, zlib.crc32(block))) + payload)
    source.write_bytes(contents)

    for mode in ("file", "directory"):
        destination = directory / f"{mode}.lsrec"
        environment = dict(os.environ, LD_PRELOAD=str(injector.resolve()),
                           LIBRESCOPE_TEST_SYNC_FAILURE=mode)
        failed = subprocess.run([recovery, source, destination], env=environment, capture_output=True)
        assert failed.returncode != 0, failed.stdout
        assert destination.exists() == (mode == "directory"), failed.stderr
        assert source.read_bytes() == contents
        assert not list(directory.glob(".librescope-output-*"))
        if mode == "directory":
            audited = subprocess.check_output([recovery, "--audit", destination])
            assert b"LSEND01" in audited and b"Blocos Validados: 1" in audited, audited
        else:
            subprocess.run([recovery, source, destination], check=True)
            assert destination.is_file()
