"""Kill a real recovery after staging starts and verify safe retry."""
import hashlib
import json
import os
import csv
import shutil
import signal
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time
import zlib

recovery = Path(sys.argv[1]).resolve()
acqd = Path(sys.argv[2]).resolve()
exporter = Path(sys.argv[3]).resolve()
recovery_timeout = float(os.environ.get("LIBRESCOPE_RECOVERY_TEST_TIMEOUT", "12"))


def digest(path):
    with path.open("rb") as stream:
        sha = hashlib.sha256()
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            sha.update(chunk)
        return sha.digest()


with tempfile.TemporaryDirectory() as root:
    directory = Path(root)
    source = directory / "origem-\u6ce2.lsrec"
    destination = directory / "sa\u00edda-\u5f62.lsrec"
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

    with tempfile.TemporaryFile() as child_log, subprocess.Popen(
        [recovery, source, destination], stdout=child_log, stderr=subprocess.STDOUT
    ) as child:
        staged = None
        killed_during_staging = False
        try:
            deadline = time.monotonic() + recovery_timeout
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
                killed_during_staging = staged is not None
            child.wait(timeout=5)
        killed_as_expected = child.returncode == (1 if os.name == "nt" else -signal.SIGKILL)
        if not killed_during_staging or not killed_as_expected:
            child_log.seek(0)
            output = child_log.read().decode(errors="replace")
            raise AssertionError(
                f"Recovery was not interrupted during staging (exit {child.returncode}):\n{output}"
            )

    assert not destination.exists()
    assert staged.stat().st_size > 64
    assert digest(source) == original

    subprocess.run([recovery, source, destination], check=True, timeout=recovery_timeout)
    subprocess.run([acqd, "--verify-file", destination, "--expect-blocks", "256"],
                   check=True, timeout=recovery_timeout)
    assert digest(source) == original
    assert list(directory.glob(".librescope-output-*/payload")) == [staged]

    base = directory / "rota\u00e7\u00e3o-\u6ce2\u5f62.lsrec"
    subprocess.run([acqd, "--device", "sim", "--channels", "8", "--samples", "8001",
                    "--rotate-bytes", "1", "--output", base], check=True, timeout=8)
    manifest = base.with_suffix(".lsrec.manifest.json")
    original_manifest = json.loads(manifest.read_bytes())
    relocated = directory / "copia-\u6ce2"
    relocated.mkdir()
    shutil.copyfile(manifest, relocated / manifest.name)
    for segment in original_manifest["segments"]:
        name = segment["file_name"]
        shutil.copyfile(directory / name, relocated / name)
    manifest.write_bytes(b"{corrupt")
    first, second, third = [directory / f"{base.stem}_part{index:04}.lsrec" for index in (1, 2, 3)]
    first_original = digest(first)
    second.rename(directory / "unrelated_part0002.lsrec")
    third.write_bytes(third.read_bytes()[:-64])
    third_original = digest(third)
    result = subprocess.run([recovery, "--rebuild-manifest", base], check=True,
                            capture_output=True, timeout=8)
    rebuilt = json.loads(result.stdout)
    assert rebuilt["reconstructed"] and not rebuilt["final"]
    assert rebuilt["total_blocks"] == "2" and rebuilt["total_samples_per_channel"] == "4001"
    assert [s["index"] for s in rebuilt["segments"]] == [1, 3]
    assert [s["file_name"] for s in rebuilt["segments"]] == [first.name, third.name]
    assert first.stat().st_size > 64 * 1024, "checksum fixture must cross a read boundary"
    assert rebuilt["segments"][0]["file_crc32"] == original_manifest["segments"][0]["file_crc32"]
    assert rebuilt["segments"][0]["file_size_bytes"] == original_manifest["segments"][0]["file_size_bytes"]
    for segment, path in zip(rebuilt["segments"], (first, third)):
        payload = path.read_bytes()
        assert int(segment["file_size_bytes"]) == len(payload)
        assert int(segment["file_crc32"], 16) == zlib.crc32(payload)
        for field in ("channel_mask", "sample_rate_hz", "channel_rate_hz", "sample_format"):
            assert segment[field] == original_manifest[field]
        assert int(segment["file_start_timestamp_ns"]) > 0
        original_segment = original_manifest["segments"][segment["index"] - 1]
        assert segment["start_timestamp_ns"] == original_segment["start_timestamp_ns"]
        assert segment["end_timestamp_ns"] == original_segment["end_timestamp_ns"]
    assert [s["first_sequence"] for s in rebuilt["segments"]] == ["0", "2"]
    assert [s["first_verified_sequence"] for s in rebuilt["segments"]] == ["0", "2"]
    assert [s["last_verified_sequence"] for s in rebuilt["segments"]] == ["0", "2"]
    assert rebuilt["segments"][1]["sequence_discontinuity_before"]
    assert rebuilt["segments"][0]["integrity"] == "Complete"
    assert rebuilt["segments"][1]["integrity"] == "InterruptedRecoverable"
    assert rebuilt["segments"][1]["missing_segments_before"] == 1
    reconstructed = directory / "sess\u00e3o reconstru\u00edda \u6ce2.JsOn"
    reconstructed.write_bytes(result.stdout)
    exported = directory / "janela-\u5f62.csv"
    subprocess.run([exporter, reconstructed.name, "--start", "3998", "--count", "3",
                    "--channels", "1,8", "--time-ref", "sample", "-o", exported.name],
                   cwd=directory, check=True, timeout=8)
    lines = exported.read_text().splitlines()
    start = lines.index("SampleIndex,CH1_V,CH8_V,Gap")
    rows = list(csv.DictReader(lines[start:]))
    assert [row["SampleIndex"] for row in rows] == ["3998", "3999", "4000"]
    assert [row["Gap"] for row in rows] == ["0", "0", "1"]
    assert all(row["CH1_V"] and row["CH8_V"] for row in rows)
    assert manifest.read_bytes() == b"{corrupt"
    assert digest(first) == first_original and digest(third) == third_original
    second.write_bytes(b"stale file at the original path")
    relocated_csv = relocated / "sessao.csv"
    subprocess.run([exporter, relocated / manifest.name, "--start", "3999", "--count", "3",
                    "--channels", "8", "--time-ref", "sample", "-o", relocated_csv],
                   check=True, timeout=8)
    lines = relocated_csv.read_text().splitlines()
    rows = list(csv.DictReader(lines[lines.index("SampleIndex,CH8_V,Gap"):]))
    assert [row["SampleIndex"] for row in rows] == ["3999", "4000", "4001"]
    assert all(row["Gap"] == "0" and row["CH8_V"] for row in rows)
    changed = relocated / third.name
    original_third = changed.read_bytes()
    changed.write_bytes(original_third[:-64])
    rejected = relocated / "rejeitado.csv"
    result = subprocess.run([exporter, relocated / manifest.name, "-o", rejected],
                            capture_output=True, timeout=8)
    assert result.returncode == 2 and not rejected.exists()
    assert b"--rebuild-manifest" in result.stderr and b"--skip-damaged" in result.stderr
    changed.write_bytes(original_third)
    # Even a different, structurally valid segment of the same size must be rejected.
    restored = relocated / second.name
    assert (relocated / first.name).stat().st_size == restored.stat().st_size
    original_second = restored.read_bytes()
    shutil.copyfile(relocated / first.name, restored)
    result = subprocess.run([exporter, relocated / manifest.name, "-o", rejected],
                            capture_output=True, timeout=8)
    assert result.returncode == 2 and not rejected.exists()
    # A damaged middle segment must remain untouched while intact siblings are exportable.
    corrupted_second = bytearray(original_second)
    corrupted_second[len(corrupted_second) // 2] ^= 1
    restored.write_bytes(corrupted_second)
    damaged_digest = digest(restored)
    def rebuild_playable():
        return subprocess.run([recovery, "--rebuild-manifest", relocated / base.name, "--skip-damaged"],
                              check=True, capture_output=True, timeout=recovery_timeout).stdout
    playable = relocated / "playable.json"
    playable.write_bytes(rebuild_playable())
    report = json.loads(playable.read_bytes())
    assert [s["index"] for s in report["segments"]] == [1, 3]
    assert [s["index"] for s in report["omitted_segments"]] == [2]
    assert report["omitted_segments"][0]["integrity"] == "Corrupted"
    assert report["segments"][1]["missing_segments_before"] == 1
    assert report["total_samples_per_channel"] == "4001"
    csv_path = relocated / "playable.csv"
    subprocess.run([exporter, playable, "--start", "3999", "--count", "2", "-o", csv_path],
                   check=True, timeout=recovery_timeout)
    rows = [line for line in csv_path.read_text().splitlines() if not line.startswith("#")]
    assert [row.rsplit(",", 1)[1] for row in rows[1:]] == ["0", "1"]
    assert digest(restored) == damaged_digest

    changed.write_bytes(original_third[:-64] + b"LSGAP01\0")
    playable.write_bytes(rebuild_playable())
    report = json.loads(playable.read_bytes())
    assert [s["index"] for s in report["segments"]] == [1, 3]
    assert report["segments"][1]["gaps"] == "1"
    marked_csv = relocated / "marked-terminal.csv"
    subprocess.run([exporter, playable, "--start", "4000", "-o", marked_csv],
                   check=True, timeout=recovery_timeout)
    assert "# TerminalGapAtSampleIndex: 4001" in marked_csv.read_text()

    # A valid prefix followed by corrupt bytes is not a valid terminal gap marker.
    changed.write_bytes(original_third[:-64] + b"invalid trailer")
    corrupt_tail_digest = digest(changed)
    playable.write_bytes(rebuild_playable())
    report = json.loads(playable.read_bytes())
    assert report["trailing_omitted_segments"] == 2
    assert [s["index"] for s in report["segments"]] == [1]
    omitted_tail = report["omitted_segments"][-1]
    assert omitted_tail["index"] == 3 and omitted_tail["integrity"] == "Corrupted"
    assert omitted_tail["total_blocks"] == "1" and omitted_tail["total_samples_per_channel"] == "1"
    assert omitted_tail["diagnostic"]
    assert digest(changed) == corrupt_tail_digest
    salvaged_tail = relocated / "salvaged-tail.lsrec"
    salvaged_report = subprocess.check_output([recovery, changed, salvaged_tail], timeout=recovery_timeout)
    assert b"Duracao das lacunas: desconhecida" in salvaged_report
    daemon_output = relocated / "salvaged-tail-daemon.lsrec"
    daemon_report = json.loads(subprocess.check_output(
        [acqd, "--recover", changed, "--recover-out", daemon_output], timeout=recovery_timeout))
    assert daemon_report["success"] and daemon_report["gaps_detected"] == "1"
    assert daemon_report["gap_duration_ns"] is None
    salvaged_csv = relocated / "salvaged-tail.csv"
    subprocess.run([exporter, salvaged_tail, "-o", salvaged_csv], check=True, timeout=recovery_timeout)
    salvaged_rows = [line for line in salvaged_csv.read_text().splitlines() if not line.startswith("#")]
    assert len(salvaged_rows) == 2
    assert "# TerminalGapAtSampleIndex: 1" in salvaged_csv.read_text()
    assert digest(changed) == corrupt_tail_digest
    terminal_csv = relocated / "terminal.csv"
    subprocess.run([exporter, playable, "--start", "3999", "-o", terminal_csv],
                   check=True, timeout=recovery_timeout)
    assert "# TerminalGapAtSampleIndex: 4000" in terminal_csv.read_text()

    # The first surviving sample marks an initial loss even when the CSV starts at zero.
    relocated_first = relocated / first.name
    relocated_first.write_bytes(b"unreadable initial segment")
    changed.write_bytes(original_third)
    playable.write_bytes(rebuild_playable())
    report = json.loads(playable.read_bytes())
    assert [s["index"] for s in report["omitted_segments"]] == [1, 2]
    assert len(report["segments"]) == 1 and report["segments"][0]["index"] == 3
    assert report["segments"][0]["missing_segments_before"] == 2
    assert report["trailing_omitted_segments"] == 0
    leading_csv = relocated / "leading.csv"
    subprocess.run([exporter, playable, "--time-ref", "sample", "-o", leading_csv],
                   check=True, timeout=recovery_timeout)
    rows = [line for line in leading_csv.read_text().splitlines() if not line.startswith("#")]
    assert len(rows) == 2 and rows[1].startswith("0,") and rows[1].endswith(",1")

    changed.write_bytes(b"unreadable terminal segment")
    result = subprocess.run([recovery, "--rebuild-manifest", relocated / base.name, "--skip-damaged"],
                            capture_output=True, timeout=recovery_timeout)
    assert result.returncode == 1 and not result.stdout
