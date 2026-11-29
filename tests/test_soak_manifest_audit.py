"""Check audit and CSV replay when loss coincides with a rotation boundary."""
import csv
import hashlib
import json
from pathlib import Path
import subprocess
import struct
import sys
import tempfile
import zlib

fixture, daemon, audit, exporter, recovery = map(Path, sys.argv[1:])
with tempfile.TemporaryDirectory() as directory:
    base = Path(directory) / "capture.lsrec"
    subprocess.run([fixture, base], check=True)
    manifest = base.with_suffix(".lsrec.manifest.json")
    command = [sys.executable, audit, daemon, manifest]

    rejected = subprocess.run(command, capture_output=True, text=True)
    assert rejected.returncode == 1
    assert "Expected 0 gaps, found 1" in rejected.stderr

    accepted = subprocess.run([*command, "--expected-gaps", "1", "--verify-gap-export", exporter],
                              check=True, capture_output=True, text=True)
    report = json.loads(accepted.stdout)
    assert report["manifest_sha256"] == hashlib.sha256(manifest.read_bytes()).hexdigest()
    assert report["final"] and report["gaps"] == 1
    assert report["blocks"] == 3 and report["samples_per_channel"] == 12
    assert report.pop("gap_boundaries") == [{"segment": 2, "sample_index": 4, "resumed_sequence": "2"}]
    assert report["max_between_segments_interval_ns"] == 20_000_000
    assert report["max_between_segments_location"]["segment"] == 2
    assert report["max_between_segments_location"]["end_sequence"] == 2
    assert report["estimated_host_time_regressions"] == 1
    assert report["estimated_host_time_rotation_regressions"] == 1
    assert report["max_estimated_host_time_regression_ns"] == 30_000

    adjacent_base = Path(directory) / "adjacent.lsrec"
    subprocess.run([fixture, adjacent_base, "--adjacent-gaps"], check=True)
    adjacent_report = json.loads(subprocess.check_output(
        [sys.executable, audit, daemon, adjacent_base.with_suffix(".lsrec.manifest.json"),
         "--expected-gaps", "2", "--verify-gap-export", exporter]))
    assert [gap["sample_index"] for gap in adjacent_report["gap_boundaries"]] == [1, 2]

    with_gap = [*command, "--expected-gaps", "1"]
    at_limit = subprocess.check_output([
        *with_gap, "--max-block-interval-ms", "20", "--max-rotation-interval-ms", "20"])
    assert json.loads(at_limit) == report
    for option, limit, reason in (
        ("--max-block-interval-ms", "19", "Verified block interval too long"),
        ("--max-rotation-interval-ms", "19", "Verified rotation interval too long"),
        ("--min-span-seconds", "1", "Verified span too short"),
    ):
        rejected = subprocess.run([*with_gap, option, limit], capture_output=True, text=True)
        assert rejected.returncode == 1 and reason in rejected.stderr

    original = json.loads(manifest.read_bytes())
    with_mask = subprocess.check_output([*with_gap, "--expected-channel-mask", str(original["channel_mask"])])
    assert json.loads(with_mask) == report
    mismatched_mask = 1 if original["channel_mask"] != 1 else 2
    mismatch = subprocess.run([*with_gap, "--expected-channel-mask", str(mismatched_mask)],
                              capture_output=True, text=True)
    assert mismatch.returncode == 1 and "Expected channel mask" in mismatch.stderr
    mutated = manifest.with_name("wrong-metadata.json")
    for field, value in (
        ("channel_mask", original["channel_mask"] ^ 2),
        ("sample_rate_hz", original["sample_rate_hz"] + 1),
        ("channel_rate_hz", original["channel_rate_hz"] + 1),
        ("sample_format", "RawAdc12_Int16"),
    ):
        assert original[field] != value
        mutated.write_text(json.dumps({**original, field: value}), encoding="utf-8")
        mismatch = subprocess.run(
            [sys.executable, audit, daemon, mutated, "--expected-gaps", "1"],
            capture_output=True, text=True)
        assert mismatch.returncode == 1
        assert "Capture metadata mismatch" in mismatch.stderr

    segments = sorted(base.parent.glob("capture_part*.lsrec"))
    original_data = [segment.read_bytes() for segment in segments]
    # Keep the trailer and manifest CRCs valid so the overrun itself causes rejection.
    with_overrun = bytearray(original_data[-1])
    assert with_overrun[-64:].startswith(b"LSEND01")
    struct.pack_into("<I", with_overrun, len(with_overrun) - 8, 1)
    struct.pack_into("<I", with_overrun, len(with_overrun) - 4,
                     zlib.crc32(with_overrun[-64:-4]))
    segments[-1].write_bytes(with_overrun)
    changed = json.loads(manifest.read_bytes())
    changed["segments"][-1]["file_crc32"] = f"{zlib.crc32(with_overrun):08x}"
    mutated.write_text(json.dumps(changed), encoding="utf-8")
    rejected = subprocess.run([sys.executable, audit, daemon, mutated, "--expected-gaps", "1"],
                              capture_output=True, text=True)
    assert rejected.returncode == 1 and "Overruns recorded in trailer" in rejected.stderr
    segments[-1].write_bytes(original_data[-1])

    rebuilt = base.with_name("rebuilt.json")
    original_manifest = manifest.rename(base.with_name("original.json"))
    reconstructed = subprocess.run([recovery, "--rebuild-manifest", base],
                                   check=True, capture_output=True)
    rebuilt.write_bytes(reconstructed.stdout)
    checkpoint = subprocess.run(
        [sys.executable, audit, daemon, rebuilt, "--checkpoint", "--expected-gaps", "1"],
        check=True, capture_output=True, text=True)
    assert json.loads(checkpoint.stdout) == {
        **report, "final": False, "manifest_sha256": hashlib.sha256(rebuilt.read_bytes()).hexdigest(),
    }
    assert [segment.read_bytes() for segment in segments] == original_data

    wrong_sequence = json.loads(rebuilt.read_bytes())
    segment = wrong_sequence["segments"][1]
    segment["first_verified_sequence"] = str(int(segment["first_verified_sequence"]) + 1)
    mutated.write_text(json.dumps(wrong_sequence), encoding="utf-8")
    mismatch = subprocess.run(
        [sys.executable, audit, daemon, mutated, "--checkpoint", "--expected-gaps", "1"],
        capture_output=True, text=True)
    assert mismatch.returncode == 1 and "Sequence mismatch" in mismatch.stderr

    session_rows = None
    direct_rows = []
    for source, count, boundary in ((original_manifest, 12, 4), (rebuilt, 12, 4),
                                    *zip(segments, (4, 4, 4), (-1, 0, -1))):
        output = base.with_name(source.stem + ".csv")
        subprocess.run([exporter, source, "-o", output, "--time-ref", "sample"],
                       check=True, capture_output=True)
        with output.open(newline="", encoding="utf-8") as stream:
            rows = list(csv.DictReader(line for line in stream if not line.startswith("#")))
        assert [int(row["SampleIndex"]) for row in rows] == list(range(count))
        assert [int(row["Gap"]) for row in rows] == [int(i == boundary) for i in range(count)]
        if source == original_manifest:
            session_rows = rows
        elif source == rebuilt:
            assert rows == session_rows
        else:
            offset = len(direct_rows)
            direct_rows.extend({**row, "SampleIndex": str(offset + i)}
                               for i, row in enumerate(rows))
    assert direct_rows == session_rows

    assert original_data[-1][-64:].startswith(b"LSEND01")
    segments[-1].write_bytes(original_data[-1][:-64])
    rebuilt.write_bytes(subprocess.check_output([recovery, "--rebuild-manifest", base]))
    partial_command = [sys.executable, audit, daemon, rebuilt, "--checkpoint", "--expected-gaps", "1"]
    strict = subprocess.run(partial_command, capture_output=True, text=True)
    assert strict.returncode == 1 and "Invalid trailer" in strict.stderr
    partial = json.loads(subprocess.check_output([*partial_command, "--allow-interrupted-tail"]))
    assert partial == {
        **report, "final": False, "interrupted_tail": True,
        "manifest_sha256": hashlib.sha256(rebuilt.read_bytes()).hexdigest(),
    }
    final = subprocess.run([*command[:-1], rebuilt, "--allow-interrupted-tail"],
                           capture_output=True, text=True)
    assert final.returncode == 1 and "no normal final manifest" in final.stderr

    # The second segment starts with a recorded gap. It must remain visible when
    # that segment is recovered as the tail, and a missing middle trailer is invalid.
    assert original_data[1][-64:].startswith(b"LSEND01")
    segments[1].write_bytes(original_data[1][:-64])
    segments[-1].write_bytes(original_data[-1])
    rebuilt.write_bytes(subprocess.check_output([recovery, "--rebuild-manifest", base]))
    partial_command.append("--allow-interrupted-tail")
    middle = subprocess.run(partial_command, capture_output=True, text=True)
    assert middle.returncode == 1 and "Invalid trailer" in middle.stderr

    segments[-1].unlink()
    rebuilt.write_bytes(subprocess.check_output([recovery, "--rebuild-manifest", base]))
    partial = json.loads(subprocess.check_output(partial_command))
    assert not partial["final"] and partial["interrupted_tail"]
    assert partial["segments"] == 2 and partial["blocks"] == 2 and partial["gaps"] == 1

    # A process killed mid-write tears the last block of the tail segment. With
    # --skip-damaged the rebuilt checkpoint omits that segment; the auditor must
    # verify and report it apart from the totals, and only on explicit request.
    for segment, data in zip(segments, original_data):
        segment.write_bytes(data)
    segments[-1].write_bytes(original_data[-1][:-64 - 3])
    rebuilt.write_bytes(subprocess.check_output([recovery, "--rebuild-manifest", base, "--skip-damaged"],
                                                stderr=subprocess.DEVNULL))
    torn_command = [sys.executable, audit, daemon, rebuilt, "--checkpoint", "--expected-gaps", "1"]
    strict = subprocess.run(torn_command, capture_output=True, text=True)
    assert strict.returncode == 1 and "no omitted segments" in strict.stderr
    torn = json.loads(subprocess.check_output([*torn_command, "--allow-interrupted-tail"]))
    assert not torn["final"] and torn["segments"] == 2 and torn["blocks"] == 2 and "interrupted_tail" not in torn
    assert torn["omitted_torn_tail"] == {"segment": 3, "file_name": segments[-1].name,
                                         "verified_blocks": 0, "verified_samples_per_channel": 0}
    unskipped = rebuilt.with_name("unskipped.json")
    unskipped.write_bytes(subprocess.check_output([recovery, "--rebuild-manifest", base],
                                                  stderr=subprocess.DEVNULL))
    kept = subprocess.run([*torn_command[:3], unskipped, *torn_command[4:], "--allow-interrupted-tail"],
                          capture_output=True, text=True)
    assert kept.returncode == 1 and "Invalid trailer" in kept.stderr

    # A torn segment followed by an intact one is not an interrupted tail.
    segments[1].write_bytes(original_data[1][:-64 - 3])
    segments[-1].write_bytes(original_data[-1])
    rebuilt.write_bytes(subprocess.check_output([recovery, "--rebuild-manifest", base, "--skip-damaged"],
                                                stderr=subprocess.DEVNULL))
    middle = subprocess.run([*torn_command, "--allow-interrupted-tail"], capture_output=True, text=True)
    assert middle.returncode == 1 and "no omitted segments" in middle.stderr
