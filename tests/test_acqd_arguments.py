"""Exercise acquisition arguments before any backend or output file is opened."""
from pathlib import Path
import subprocess
import struct
import json
import sys
import tempfile
import time
import zlib

binary = Path(sys.argv[1]).resolve()


def run(cwd, *args):
    return subprocess.run([binary, *args], cwd=cwd, capture_output=True, timeout=5)


with tempfile.TemporaryDirectory() as temp:
    directory = Path(temp)
    sentinel = directory / "protected.lsrec"
    sentinel.write_bytes(b"keep existing recording")
    single = directory / "single.lsrec"
    result = run(directory, "--device", "sim", "--mode", "triggered", "--single", "--channels", "1",
                 "--output", str(single), "--verify", "--flush-ms", "60000")
    assert result.returncode == 0, result.stderr
    result = run(directory, "--audit", str(single))
    assert result.returncode == 0, result.stderr
    single_audit = json.loads(result.stdout)
    assert single_audit["status"] == "Complete" and single_audit["closure_reason"] == "SingleCompleted"
    assert single_audit["trailer_total_blocks"] == "1"
    single.unlink()
    for value in ("0", "60001", "-1", "abc"):
        result = run(directory, "--output", str(single), "--flush-ms", value)
        assert result.returncode == 1 and b"--flush-ms" in result.stderr
        assert not single.exists()
    for value in ("0", "86401", "-1", "abc"):
        result = run(directory, "--output", str(single), "--status-interval", value)
        assert result.returncode == 1 and b"--status-interval" in result.stderr
        assert not single.exists()
    # Services log one status line per interval instead of the 500 ms live line.
    result = run(directory, "--device", "sim", "--channels", "1", "--duration", "2.5",
                 "--status-interval", "1", "--output", str(single))
    assert result.returncode == 0, result.stderr
    status = [line for line in result.stdout.split(b"\n") if b"Fila pico:" in line]
    assert len(status) == 2 and not any(b"\r" in line for line in status), result.stdout
    single.unlink()
    for backend, mode in (("sim", "roll"), ("usb", "roll"), ("usb", "scan")):
        result = run(directory, "--device", backend, "--mode", mode, "--single", "--output", str(single))
        assert result.returncode == 1 and b"--single requer --mode triggered" in result.stderr
        assert not single.exists()
    waveforms = []
    for name, opts in (("normal", ()), ("inverted", ("--invert", "1"))):
        capture = directory / f"{name}-volts.lsrec"
        result = run(directory, "--device", "sim", "--channels", "1", "--samples", "16",
                     "--output", str(capture), "--verify", *opts)
        assert result.returncode == 0, result.stderr
        waveforms.append(struct.unpack_from("<16f", capture.read_bytes(), 64 + 36))
        capture.unlink()
    assert any(waveforms[0]) and waveforms[1] == tuple(-value for value in waveforms[0])
    for args, index, per_channel, aggregate, row_words, window in [
        (("--device", "usb", "--rate", "0", "--channel-mask", "31"), 0, 400000,
         {"window_aggregate_samples_per_second": 2400000}, 6, (4000, 666, 4)),
        (("--device", "usb", "--rate", "4", "--channels", "5"), 4, 12500,
         {"window_aggregate_samples_per_second": 75000}, 6, (3750, 625, 0)),
        (("--device", "usb", "--mode", "roll", "--channels", "3"), 10, 802 / 5,
         {"aggregate_words_per_second": 802}, 5, None),
        (("--device", "usb", "--mode", "scan", "--channels", "8"), 10, 100,
         {"aggregate_words_per_second": 800}, 8, None),
        (("--device", "sim", "--channels", "8"), 3, 200000, {}, None, None),
    ]:
        query = run(directory, "--describe-rate", "--overwrite", "--output", str(sentinel), *args)
        assert query.returncode == 0, query.stderr
        rate = json.loads(query.stdout)
        assert {"device", "mode", "rate_index", "channel_mask", "channel_rate_hz"} <= rate.keys(), rate
        assert rate["rate_index"] == index and rate["channel_rate_hz"] == per_channel
        assert {k: v for k, v in rate.items() if "aggregate" in k} == aggregate
        assert rate.get("wire_words_per_row") == row_words
        window_keys = ("nominal_timing_window_words", "nominal_timing_window_samples_per_channel",
                       "nominal_timing_window_trailing_words")
        if window:
            assert tuple(rate[key] for key in window_keys) == window
            assert rate["nominal_timing_window_duration_seconds"] == window[0] / aggregate["window_aggregate_samples_per_second"]
        else:
            assert not any(key in rate for key in window_keys)
        assert ("note" in rate) == (index == 0)
    assert list(directory.iterdir()) == [sentinel] and sentinel.read_bytes() == b"keep existing recording"
    errors = [
        ("--duration", value) for value in ("nan", "inf", "-1", "1second", "1e99999", "")
    ] + [
        ("--samples", value) for value in ("-1", "12.3", "2abc", "18446744073709551616")
    ] + [
        ("--channels", value) for value in ("0", "9", "-2", "2foo", "1.5")
    ] + [
        ("--queue-blocks", value) for value in ("0", "1", "4097", "-8", "8x", "")
    ] + [
        ("--rate", "-1"), ("--rate", "1000"), ("--rate", "2x"),
        ("--range", "1=2.5V"), ("--device", "usb", "--range", "0=20V"),
        ("--trigger-level", "0"), ("--device", "usb", "--trigger-level", "nan"),
        ("--device", "usb", "--trigger-level", "+-1"), ("--device", "usb", "--trigger-level", "1V"),
        ("--device", "usb", "--mode", "roll", "--trigger-level", "0"),
        ("--device", "usb", "--trigger-channel", "2", "--range", "2=400mV", "--trigger-level", "-0.5"),
        ("--device", "usb", "--range", "1=5V"), ("--device", "usb", "--channels", "1", "--range", "2=400mV"),
        ("--mode", "scan"), ("--rate", "10"),
        ("--device", "sim", "--mode", "roll", "--usb-timing"),
        ("--device", "usb", "--mode", "roll", "--rate", "0"),
        ("--device", "usb", "--mode", "scan", "--rate", "9"),
        ("--device", "usb", "--mode", "triggered", "--rate", "10"),
        ("--device", "usb", "--trigger", "invalid"), ("--trigger", "normal"),
        ("--device", "usb", "--sim-ch1-hz", "1000"),
        ("--device", "sim", "--sim-ch1-hz", "1e9"),
        ("--device", "usb", "--trigger-edge", "both"), ("--trigger-edge", "rising"),
        ("--trigger-channel", "1"), ("--device", "usb", "--trigger-channel", "0"),
        ("--device", "usb", "--trigger-channel", "9"), ("--device", "usb", "--channel-mask", "9", "--trigger-channel", "2"),
        ("--device", "usb", "--mode", "roll", "--rate", "10", "--trigger-edge", "falling"),
        ("--channel-mask", "0"), ("--channel-mask", "256"), ("--channel-mask", "1.5"),
        ("--channel-mask", "2", "--channels", "1"), ("--channels", "1", "--channel-mask", "2"),
        ("--pre-trigger", "0"), ("--device", "usb", "--pre-trigger", "101"),
        ("--device", "usb", "--rate", "0", "--pre-trigger", "25"),
        ("--device", "usb", "--mode", "scan", "--pre-trigger", "50"),
        ("--device", "usb", "--mode", "scan", "--trigger", "normal"),
        ("--mode", "mystery"), ("--device", "external"), ("--storage", "int8"),
        ("--wrong",), ("unexpected",), ("--output", ""), ("--output", "--verify"),
        ("--duration", "--verify"), ("--device", "sim", "--storage", "raw"),
    ]
    errors += [(opt,) for opt in (
        "--device", "--output", "--duration", "--samples", "--channels", "--rate", "--mode", "--storage", "--trigger", "--pre-trigger", "--trigger-edge", "--trigger-channel",
    )]
    for invalid in errors:
        result = run(directory, "--output", str(sentinel), *invalid)
        if (result.returncode != 1 or not result.stderr or b"Backend:" in result.stdout
                or sentinel.read_bytes() != b"keep existing recording" or list(directory.iterdir()) != [sentinel]):
            raise AssertionError(f"{invalid}: exit={result.returncode}, {result.stdout!r}, {result.stderr!r}")
    for invalid in (("--calibraton",), ("--calibration", "--output", str(sentinel))):
        result = run(directory, "--inspect-usb", *invalid)
        assert result.returncode == 1 and result.stderr.startswith(b"Uso: --inspect-usb")
        assert not result.stdout
        assert list(directory.iterdir()) == [sentinel]
        assert sentinel.read_bytes() == b"keep existing recording"
    output = directory / "valid-\u03a9.lsrec"
    scope_csv = directory / "scope-\u03a9.csv"
    valid_scope_csv = b"#CLOCK=0.0005\r\n#SIZE=2\r\n#PROBE=0\r\n#VOLTDIV=6\r\n-1,0,0\r\n2,0,0\r\n"
    scope_csv.write_bytes(valid_scope_csv)
    result = run(directory, "--inspect-scope-csv", str(scope_csv))
    assert result.returncode == 0, result.stderr
    assert json.loads(result.stdout) == {
        "format": "scope_csv", "clock_setting_seconds_per_division": 0.0005,
        "sample_rate_hz": None, "probe_index": 0, "volt_div_index": 6,
        "samples": "2", "minimum_volts": -1, "maximum_volts": 2,
    }
    original_report = result.stdout
    compatible_csv = directory / "compativel-Ω.csv"
    result = run(directory, "--convert-scope-csv", str(scope_csv), str(compatible_csv))
    assert result.returncode == 0, result.stderr
    compatible_bytes = b"#CLOCK=0.0005\r\n#SIZE=2\r\n-1,#PROBE=0\r\n2,#VOLTDIV=6\r\n"
    assert compatible_csv.read_bytes() == compatible_bytes
    assert scope_csv.read_bytes() == valid_scope_csv
    result = run(directory, "--inspect-scope-csv", str(compatible_csv))
    assert result.returncode == 0 and result.stdout == original_report, result
    result = run(directory, "--convert-scope-csv", str(scope_csv), str(compatible_csv))
    assert result.returncode == 1 and compatible_csv.read_bytes() == compatible_bytes, result
    scope_csv.write_bytes(valid_scope_csv.replace(b"#SIZE=2", b"#SIZE=1").replace(b"2,0,0\r\n", b""))
    rejected_csv = directory / "not-created.csv"
    result = run(directory, "--convert-scope-csv", str(scope_csv), str(rejected_csv))
    assert result.returncode == 1 and b"duas ou mais" in result.stderr and not rejected_csv.exists(), result
    for normal in (valid_scope_csv, compatible_bytes):
        too_sensitive = normal.replace(b"#VOLTDIV=6", b"#VOLTDIV=0")
        scope_csv.write_bytes(too_sensitive)
        result = run(directory, "--convert-scope-csv", str(scope_csv), str(rejected_csv))
        assert result.returncode == 1 and b"faixa de representacao" in result.stderr, result
        assert not rejected_csv.exists()
        assert run(directory, "--inspect-scope-csv", str(scope_csv)).returncode == 0
    scope_csv.write_bytes(valid_scope_csv.replace(b"0.0005", b"0.00055"))
    result = run(directory, "--convert-scope-csv", str(scope_csv), str(rejected_csv))
    assert result.returncode == 1 and b"tabela de bases de tempo" in result.stderr and not rejected_csv.exists(), result
    assert run(directory, "--inspect-scope-csv", str(scope_csv)).returncode == 0
    for old, new, diagnostic in [
        (b"#SIZE=2", b"#SIZE=3", b"difere de #SIZE"),
        (b"#SIZE=2", b"#SIZE=1", b"difere de #SIZE"),
        (b"#CLOCK=0.0005", b"#CLOCK=nan", b"Cabecalho CSV"),
        (b"2,0,0", b"inf,0,0", b"Amostra CSV"),
    ]:
        scope_csv.write_bytes(valid_scope_csv.replace(old, new))
        result = run(directory, "--inspect-scope-csv", str(scope_csv))
        assert result.returncode == 1 and not result.stdout and diagnostic in result.stderr, result
        result = run(directory, "--convert-scope-csv", str(scope_csv), str(rejected_csv))
        assert result.returncode == 1 and not rejected_csv.exists(), result
    sparse = directory / "sparse.lsrec"
    result = run(directory, "--channel-mask", "138", "--samples", "7", "--duration", "0",
                 "--verify", "--output", str(sparse))
    assert result.returncode == 0, result.stderr
    assert b"Amostras por canal: 7" in result.stdout
    assert b"Taxa nominal por canal:" in result.stdout
    assert b"Taxa gravada por canal:" in result.stdout
    data = sparse.read_bytes()
    assert data[32] == data[64 + 28] == 138 and data[34] == 3
    assert struct.unpack_from("<II", data, 64 + 20) == (7, 7 * 3 * 4)
    assert len(data) == 64 + 36 + 7 * 3 * 4 + 64
    assert data[-64:-56] == b"LSEND01\0"
    # Exercise both ways the callback can signal completion, including a
    # partial second block. The recorder must drain the final accepted block.
    for points, blocks in ((4000, 1), (4001, 2)):
        path = directory / f"limit-{points}.lsrec"
        result = run(directory, "--samples", str(points), "--channels", "1", "--duration", "0",
                     "--verify", "--output", str(path))
        assert result.returncode == 0 and b"[VALIDACAO OK]" in result.stdout
        assert path.stat().st_size == 64 + blocks * 36 + points * 4 + 64
    rotated = directory / "rota\u00e7\u00e3o-\u6ce2\u5f62.lsrec"
    result = run(directory, "--channels", "1", "--samples", "8001", "--rotate-bytes", "1",
                 "--output", str(rotated), "--verify", "--sync-on-close")
    assert result.returncode == 0, result.stderr
    assert result.stdout.count(b"[VALIDACAO OK]") == 3
    manifest = json.loads(rotated.with_suffix(".lsrec.manifest.json").read_text(encoding="utf-8"))
    assert manifest["final"] and manifest["total_blocks"] == "3"
    assert manifest["total_samples_per_channel"] == "8001"
    assert Path(manifest["base_file_path"]) == rotated
    assert not rotated.exists()
    for index, segment in enumerate(manifest["segments"]):
        segment_path = directory / segment["file_name"]
        assert segment_path.name == f"{rotated.stem}_part{index + 1:04}.lsrec"
        assert Path(segment["file_path"]) == segment_path
        assert segment["first_sequence"] == segment["last_sequence"] == str(index)
        verified = run(directory, "--verify-file", str(segment_path), "--expect-blocks", "1")
        assert verified.returncode == 0 and segment_path.read_bytes()[-64:-56] == b"LSEND01\0"
    interrupted = directory / "interrupted.lsrec"
    checkpoint = interrupted.with_suffix(".lsrec.manifest.json")
    second = directory / "interrupted_part0002.lsrec"
    with subprocess.Popen(
        [binary, "--device", "sim", "--channels", "1", "--duration", "0",
         "--rotate-bytes", "1", "--output", interrupted],
        cwd=directory, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    ) as child:
        try:
            deadline = time.monotonic() + 5
            while not (checkpoint.exists() and second.exists()):
                assert child.poll() is None and time.monotonic() < deadline, "No rotation checkpoint"
                time.sleep(0.001)
        finally:
            child.kill()
            child.wait(timeout=5)
    assert child.returncode != 0
    partial = json.loads(checkpoint.read_text(encoding="utf-8"))
    assert not partial["final"] and partial["closure_reason"] == "Interrupted"
    listed = {segment["file_name"] for segment in partial["segments"]}
    assert "interrupted_part0001.lsrec" in listed
    for segment in partial["segments"]:
        audit = run(directory, "--audit", str(directory / segment["file_name"]))
        assert audit.returncode == 0, audit.stderr
        audited = json.loads(audit.stdout)
        assert audited["status"] == "Complete"
        assert audited["first_verified_sequence"] == segment["first_sequence"]
        assert audited["last_verified_sequence"] == segment["last_sequence"]
    timed = directory / "timed.lsrec"
    result = run(directory, "--device", "sim", "--channels", "1", "--duration", "2",
                 "--rotate-seconds", "1", "--output", str(timed), "--verify")
    assert result.returncode == 0 and result.stdout.count(b"[VALIDACAO OK]") >= 2, result.stderr
    timed_manifest = json.loads(timed.with_suffix(".lsrec.manifest.json").read_text(encoding="utf-8"))
    assert timed_manifest["final"] and timed_manifest["total_segments"] >= 2
    reserved = directory / "reserved.lsrec"
    result = run(directory, "--device", "sim", "--samples", "1", "--disk-reserve-bytes",
                 str(2**64 - 1), "--output", str(reserved))
    assert result.returncode != 0 and b"Espaco livre abaixo da reserva" in result.stderr
    assert not reserved.exists() and not reserved.with_suffix(".lsrec.manifest.json").exists()
    result = run(directory, "--device", "sim", "--samples", "1", "--disk-reserve-bytes", "0",
                 "--output", str(reserved), "--verify")
    assert result.returncode == 0 and reserved.exists(), result.stderr
    reserved_manifest = json.loads(reserved.with_suffix(".lsrec.manifest.json").read_text(encoding="utf-8"))
    assert reserved_manifest["final"] and reserved_manifest["total_segments"] == 1
    result = run(directory, "--device", "sim", "--duration", "0", "--channels", "8", "--rate", "0",
                 "--mode", "triggered", "--storage", "volts", "--samples", "1",
                 "--output", str(output), "--verify")
    if result.returncode or b"[VALIDACAO OK]" not in result.stdout or not output.exists():
        raise AssertionError(f"valid boundary configuration failed: {result.stderr!r}")
    original = output.read_bytes()
    result = run(directory, "--output", str(output), "--samples", "3")
    assert result.returncode == 1 and b"--overwrite" in result.stderr and output.read_bytes() == original
    result = run(directory, "--output", str(sentinel), "--samples", "3", "--overwrite", "--verify")
    assert result.returncode == 0 and sentinel.read_bytes().startswith(b"LSREC03"), result.stderr
    contested = directory / "concurrent.lsrec"
    commands = ([binary, "--output", contested, "--channels", str(channels), "--samples", "3", "--verify"]
                for channels in (1, 2))
    contenders = [subprocess.Popen(command, cwd=directory, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                  for command in commands]
    for contender in contenders:
        contender.communicate(timeout=5)
    codes = [p.returncode for p in contenders]
    assert sorted(codes) == [0, 1] and contested.read_bytes()[34] == codes.index(0) + 1
    assert run(directory, "--verify-file", str(contested), "--expect-blocks", "1").returncode == 0
    result = run(directory, "--verify-file", str(output))
    if result.returncode or b"Blocos Lidos e Validados: 1" not in result.stdout or output.read_bytes() != original:
        raise AssertionError(f"read-only verification failed: {result.stderr!r}")
    for value in ("", "-1", "1.5", "18446744073709551616"):
        result = run(directory, "--verify-file", str(output), "--expect-blocks", value)
        assert result.returncode == 1 and b"Uso:" in result.stderr
    damaged = directory / "truncated.lsrec"
    damaged.write_bytes(original[:64])
    inspected = run(directory, "--inspect-file", str(damaged))
    assert inspected.returncode == 0, inspected.stderr
    metadata = json.loads(inspected.stdout)
    assert metadata["channel_rate_hz"] > 0 and metadata["channel_mask"] == 255
    assert metadata["storage"] == "volts" and metadata["channel_ranges"] is None
    assert "raw_conversion" not in metadata
    assert metadata["first_sequence"] == "0" and int(metadata["start_timestamp_ns"]) > 2**53
    raw_header = bytearray(original[:64])
    raw_header[33] = 1
    raw_path = directory / "raw-header.lsrec"
    for has_ranges, conversion in ((False, "legacy_nominal_20v"), (True, "nominal_channel_ranges")):
        if has_ranges:
            raw_header[35] |= 4
            raw_header[52:60] = bytes([3] * 8)
        raw_header[60:] = struct.pack("<I", zlib.crc32(raw_header[:60]))
        raw_path.write_bytes(raw_header)
        raw_info = json.loads(run(directory, "--inspect-file", str(raw_path)).stdout)
        assert raw_info["storage"] == "raw" and raw_info["raw_conversion"] == conversion
    legacy_header = bytearray(original[:64])
    legacy_header[6] = ord("1")
    struct.pack_into("<I", legacy_header, 8, 1)
    legacy_header[33] = 1  # Legacy raw-labelled files contain floats.
    legacy_header[60:] = struct.pack("<I", zlib.crc32(legacy_header[:60]))
    legacy_path = directory / "old-header.lsrec"
    legacy_path.write_bytes(legacy_header)
    legacy_info = json.loads(run(directory, "--inspect-file", str(legacy_path)).stdout)
    assert legacy_info["version"] == 1 and legacy_info["storage"] == "volts"
    assert all(legacy_info[k] is None for k in ("channel_rate_hz", "channel_ranges", "first_sequence"))
    legacy_header[60] ^= 1
    legacy_path.write_bytes(legacy_header)
    invalid_header = run(directory, "--inspect-file", str(legacy_path))
    assert invalid_header.returncode == 1 and not invalid_header.stdout
    result = run(directory, "--verify-file", str(damaged))
    if (result.returncode != 1 or b"nao contem blocos" not in result.stderr
            or b"[VALIDACAO OK]" in result.stdout or damaged.read_bytes() != original[:64]):
        raise AssertionError(f"empty recording passed verification: {result.stderr!r}")
    damaged.write_bytes(original[:-1])
    result = run(directory, "--verify-file", str(damaged))
    if result.returncode != 1 or b"Incomplete final block" not in result.stderr or b"[VALIDACAO OK]" in result.stdout:
        raise AssertionError(f"truncation not reported: {result.stderr!r}")
    result = run(directory, "--channels", "1", "--rate", "9", "--mode", "roll",
                 "--samples", "18446744073709551615", "--duration", "0.05",
                 "--output", str(directory / "fractional.lsrec"), "--verify")
    if result.returncode or b"[VALIDACAO OK]" not in result.stdout:
        raise AssertionError(f"fractional duration or uint64 maximum rejected: {result.stderr!r}")
    multi = (directory / "fractional.lsrec").read_bytes()
    # At this simulated rate successive blocks are at least 100 ms apart.
    # A 50 ms session used to run to the first 500 ms status tick.
    assert len(multi) < 64 + 4 * (36 + 1000 * 4)
    # Produce a known number of blocks for the whole-block removal tests.
    multi_path = directory / "multi.lsrec"
    result = run(directory, "--mode", "roll", "--samples", "3001", "--duration", "0",
                 "--output", str(multi_path), "--verify", "--no-trailer")
    assert result.returncode == 0, result.stderr
    multi = multi_path.read_bytes()
    first_payload_size = int.from_bytes(multi[88:92], "little")
    second = 64 + 36 + first_payload_size
    assert len(multi) > second
    offsets = []
    pos = 64
    while pos < len(multi):
        offsets.append(pos)
        pos += 36 + int.from_bytes(multi[pos + 24:pos + 28], "little")
    assert pos == len(multi)
    def refresh_block_crc(data, offset):
        size = int.from_bytes(data[offset + 24:offset + 28], "little")
        crc = zlib.crc32(data[offset:offset + 32])
        crc = zlib.crc32(data[offset + 36:offset + 36 + size], crc)
        struct.pack_into("<I", data, offset + 32, crc)
    def scan(data):
        damaged.write_bytes(data)
        scanned = run(directory, "--scan-gaps", str(damaged))
        assert scanned.returncode == 0 and damaged.read_bytes() == data, scanned.stderr
        return [json.loads(line) for line in scanned.stdout.splitlines()]
    assert scan(multi) == [{"event":"summary", "readable_blocks":str(len(offsets)), "gap_regions":"0"}]
    # Adjacent Unix nanoseconds at this epoch round to the same double in seconds.
    stamps = bytearray(multi)
    base_ns = 1_760_000_000_000_000_001
    for index, offset in enumerate(offsets):
        stamps[offset+12:offset+20] = (base_ns + index).to_bytes(8, "little")
        refresh_block_crc(stamps, offset)
    for lost in (0, 1, len(offsets)-1):
        bad = stamps.copy()
        bad[offsets[lost]+36] ^= 1
        gap, _ = scan(bad)
        assert gap["sample_boundary_index"] == str(sum(
            int.from_bytes(stamps[offset + 20:offset + 24], "little") for offset in offsets[:lost]
        ))
        before = str(base_ns + lost - 1) if lost else None
        after = str(base_ns + lost + 1) if lost + 1 < len(offsets) else None
        assert (gap["previous_block_time_ns"], gap["resumed_block_time_ns"]) == (before, after)
        assert gap["block_time_delta_ns"] == ("2" if before and after else None)
        assert gap["previous_block_time_s"] == (int(before) / 1e9 if before else None)
        assert gap["resumed_block_time_s"] == (int(after) / 1e9 if after else None)
    reversed_time = stamps.copy()
    reversed_time[offsets[1]+36] ^= 1
    reversed_time[offsets[2]+12:offsets[2]+20] = (base_ns - 1).to_bytes(8, "little")
    refresh_block_crc(reversed_time, offsets[2])
    gap, _ = scan(reversed_time)
    assert gap["block_time_delta_ns"] == "-1"
    # Two adjacent bad blocks form one unreadable region. A later terminal
    # failure must be reported separately, retaining the last good timestamp.
    bad = stamps.copy()
    for lost in (0, 1, len(offsets) - 1):
        bad[offsets[lost] + 36] ^= 1
    first_gap, terminal_gap, summary = scan(bad)
    assert first_gap["reason"] == terminal_gap["reason"] == "CRC mismatch"
    assert (first_gap["begin_offset"], first_gap["end_offset"]) == ("64", str(offsets[2]))
    assert (first_gap["expected_sequence"], first_gap["resumed_sequence"]) == ("0", "2")
    assert first_gap["resumed_block_time_ns"] == str(base_ns + 2)
    assert (terminal_gap["begin_offset"], terminal_gap["end_offset"]) == (str(offsets[-1]), str(len(bad)))
    assert terminal_gap["previous_block_time_ns"] == str(base_ns + len(offsets) - 2)
    assert terminal_gap["resumed_sequence"] is None and terminal_gap["resumed_block_time_ns"] is None
    assert summary == {"event": "summary", "readable_blocks": str(len(offsets) - 3), "gap_regions": "2"}
    for damage in ("crc", "layout", "missing", "flag", "junk", "tail"):
        bad = bytearray(multi)
        start, end = offsets[1:3]
        if damage == "crc": bad[start+36] ^= 1
        if damage == "layout": bad[start:start+4] = b"oops"
        if damage == "missing": del bad[start:end]
        if damage == "flag":
            bad[start+29] |= 8
            refresh_block_crc(bad, start)
        if damage == "junk": bad[start:start] = bytes(65536)
        if damage == "tail": del bad[start+37:]
        gap, summary = scan(bad)
        assert gap["event"] == "gap" and gap["expected_sequence"] == "1"
        assert int(gap["begin_offset"]) == start
        if damage == "tail":
            assert gap["resumed_sequence"] is None and int(gap["end_offset"]) == len(bad)
            readable = 1
        elif damage == "junk":
            assert gap["resumed_sequence"] == "1" and int(gap["end_offset"]) == start+65536
            readable = len(offsets)
        else:
            assert gap["resumed_sequence"] == "2" and int(gap["end_offset"]) == (start if damage == "missing" else end)
            readable = len(offsets)-1
        assert summary == {"event":"summary", "readable_blocks":str(readable), "gap_regions":"1"}
    flagged = bytearray(multi)
    flagged[offsets[0] + 29] |= 0x0a  # overrun and hardware error
    flagged[offsets[1] + 29] |= 0x06  # overrun and truncated-block flag
    refresh_block_crc(flagged, offsets[0])
    refresh_block_crc(flagged, offsets[1])
    gap, summary = scan(flagged)
    assert gap["expected_sequence"] == "0" and gap["resumed_sequence"] == "2"
    assert int(gap["begin_offset"]) == offsets[0] and int(gap["end_offset"]) == offsets[2]
    assert summary == {"event":"summary", "readable_blocks":str(len(offsets)-2), "gap_regions":"1"}
    damaged.write_bytes(flagged)
    result = run(directory, "--verify-file", str(damaged))
    assert result.returncode == 1 and b"Acquisition error" in result.stderr
    summary = b"primeira sequencia 0, overruns: 2, blocos marcados como truncados: 1, erros de hardware: 1"
    assert summary in result.stderr and damaged.read_bytes() == flagged
    flagged[offsets[1] + 29] |= 0x01  # a gap also takes precedence over acquisition errors
    refresh_block_crc(flagged, offsets[1])
    damaged.write_bytes(flagged)
    result = run(directory, "--verify-file", str(damaged))
    assert result.returncode == 1 and b"Gaps de sequencia: 1" in result.stderr and summary in result.stderr
    # A block with a bad payload CRC cannot contribute to the flag counts.
    flagged[offsets[1] + 36] ^= 1
    damaged.write_bytes(flagged)
    result = run(directory, "--verify-file", str(damaged))
    assert result.returncode == 1 and b"overruns: 1, blocos marcados como truncados: 0" in result.stderr
    result = run(directory, "--verify-file", str(multi_path),
                 "--expect-blocks", str(len(offsets)))
    assert result.returncode == 0
    damaged.write_bytes(multi[:offsets[-1]])
    result = run(directory, "--verify-file", str(damaged), "--expect-blocks", str(len(offsets)))
    assert result.returncode == 1 and f"encontrados {len(offsets)-1}".encode() in result.stderr
    assert damaged.read_bytes() == multi[:offsets[-1]]
    damaged.write_bytes(multi[:64] + multi[second:])
    result = run(directory, "--verify-file", str(damaged))
    if result.returncode != 1 or b"sequence" not in result.stderr.lower():
        raise AssertionError(f"missing first block passed verification: {result.stderr!r}")
    # Without the optional first-sequence field, an arbitrary start is valid.
    legacy = bytearray(damaged.read_bytes())
    legacy[35] &= ~2
    legacy[60:64] = zlib.crc32(legacy[:60]).to_bytes(4, "little")
    damaged.write_bytes(legacy)
    result = run(directory, "--verify-file", str(damaged))
    if result.returncode:
        raise AssertionError(f"legacy start sequence rejected: {result.stderr!r}")
