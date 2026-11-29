import argparse
import csv
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
import zlib

parser = argparse.ArgumentParser()
parser.add_argument("daemon")
parser.add_argument("manifest", type=Path)
parser.add_argument("--checkpoint", action="store_true")
parser.add_argument("--allow-interrupted-tail", action="store_true",
                    help="Audit a trailerless final segment with verified blocks in a reconstructed checkpoint")
parser.add_argument("--expected-gaps", type=int, default=0)
parser.add_argument("--report-gap-boundaries", action="store_true",
                    help="Report the global sample index of each verified gap")
parser.add_argument("--verify-gap-export", metavar="EXPORTER",
                    help="Export and verify the two samples surrounding each resumed gap")
parser.add_argument("--min-span-seconds", type=int, default=0)
parser.add_argument("--expected-storage", choices=("raw", "volts"))
parser.add_argument("--expected-manifest-sha256")
parser.add_argument("--expected-channel-mask", type=int, choices=range(1, 256), metavar="1..255")
parser.add_argument("--max-block-interval-ms", type=int)
parser.add_argument("--max-rotation-interval-ms", type=int)
args = parser.parse_args()
args.report_gap_boundaries |= args.verify_gap_export is not None

def check(condition, detail):
    if not condition:
        raise SystemExit(detail)

manifest_bytes = args.manifest.read_bytes()
manifest_sha256 = hashlib.sha256(manifest_bytes).hexdigest()
check(args.expected_manifest_sha256 is None or manifest_sha256 == args.expected_manifest_sha256,
      "Manifest SHA-256 differs from the completed capture")
manifest = json.loads(manifest_bytes.decode("utf-8"))
version = manifest.get("manifest_version")
check(type(version) is int and version in (1, 2), "Unsupported manifest version")
session_uuid = manifest.get("session_uuid")
check(version == 1 or (isinstance(session_uuid, str) and len(session_uuid) == 36), "Missing session UUID")
check(type(manifest["final"]) is bool, "Invalid final flag")
check(args.checkpoint or (manifest["final"] and manifest["closure_reason"] == "Normal"),
      "Session has no normal final manifest")
segments = manifest["segments"]
check(segments and len(segments) == manifest["total_segments"], "Invalid segment count")
check(args.expected_gaps >= 0, "Expected gap count must be nonnegative")
check(args.min_span_seconds >= 0, "Minimum span must be nonnegative")
check(args.max_block_interval_ms is None or args.max_block_interval_ms > 0,
      "Maximum block interval must be positive")
check(args.max_rotation_interval_ms is None or args.max_rotation_interval_ms > 0,
      "Maximum rotation interval must be positive")
reconstructed = manifest.get("reconstructed") is True
check(not args.allow_interrupted_tail or (args.checkpoint and reconstructed),
      "An interrupted tail requires a reconstructed checkpoint")
# A process killed mid-write leaves the last segment with a torn final block.
# --rebuild-manifest --skip-damaged then omits that one trailing segment; it is
# verified below and reported apart from the totals, which exclude it.
omitted = manifest.get("omitted_segments")
torn_tail = (omitted[0] if args.allow_interrupted_tail and reconstructed and isinstance(omitted, list)
             and len(omitted) == 1 and manifest.get("trailing_omitted_segments") == 1 else None)
if reconstructed:
    check(args.checkpoint and manifest["final"] is False
          and manifest["closure_reason"] == "Recovered"
          and (torn_tail is not None or (omitted == []
               and manifest.get("trailing_omitted_segments") == 0))
          and all(segment.get("missing_segments_before", 0) == 0 for segment in segments),
          "Reconstructed manifest must be a checkpoint with no omitted segments")
first_sequence_key = "first_verified_sequence" if reconstructed else "first_sequence"
last_sequence_key = "last_verified_sequence" if reconstructed else "last_sequence"
total_blocks = total_samples = total_gaps = next_sequence = 0
gap_boundaries = []
seen_names = set()
first_timestamp = previous_end = None
previous_sample_host_time = None
max_within_segment = max_between_segments = 0
within_segment_regressions = rotation_regressions = max_host_time_regression = 0
have_host_time_metrics = True
within_location = rotation_location = None
interrupted_tail = False
for index, segment in enumerate(segments, start=1):
    name = segment["file_name"]
    check(Path(name).name == name and name not in seen_names and segment["index"] == index,
          f"Invalid segment {index}")
    seen_names.add(name)
    path = args.manifest.parent / name
    check(path.stat().st_size == int(segment["file_size_bytes"]), f"Size mismatch: {path}")
    crc = 0
    with path.open("rb") as source:
        while chunk := source.read(262144):
            crc = zlib.crc32(chunk, crc)
    check(crc == int(segment["file_crc32"], 16), f"CRC mismatch: {path}")
    result = subprocess.run([args.daemon, "--audit", path], stdout=subprocess.PIPE, text=True)
    check(result.stdout.strip(), f"Audit produced no report: {path}")
    audit = json.loads(result.stdout)
    if version == 2:
        check(audit.get("session_uuid") == session_uuid and audit.get("segment_index") == index,
              f"Segment identity mismatch: {path}")
    else:
        check("session_uuid" not in audit, f"Identified segment requires a v2 manifest: {path}")
    if version == 2 or reconstructed or args.expected_storage or args.expected_channel_mask is not None:
        header = json.loads(subprocess.check_output([args.daemon, "--inspect-file", path], text=True))
    if args.expected_storage:
        check(header["storage"] == args.expected_storage,
              f"Expected {args.expected_storage} storage, found {header['storage']}: {path}")
    if args.expected_channel_mask is not None:
        check(header["channel_mask"] == args.expected_channel_mask,
              f"Expected channel mask {args.expected_channel_mask}, found {header['channel_mask']}: {path}")
    if version == 2 or reconstructed:
        metadata = segment if reconstructed else manifest
        storage = {"RawAdc12_Int16": "raw", "Float32_Volts": "volts"}.get(metadata["sample_format"])
        channel_rate = metadata.get("channel_rate_hz")
        if channel_rate == 0:
            channel_rate = None  # Writers use zero when the header has no per-channel rate.
        check(type(metadata["channel_mask"]) is int and header["channel_mask"] == metadata["channel_mask"]
              and header["sample_rate_hz"] == metadata["sample_rate_hz"]
              and header["channel_rate_hz"] == channel_rate
              and header["storage"] == storage, f"Capture metadata mismatch: {path}")
    gaps = int(audit["gaps_detected"])
    closed_status = "RecordedGaps" if gaps else "Complete"
    trailerless_status = "RecordedGaps" if gaps else "InterruptedRecoverable"
    expected_returncode = 1 if gaps else 0
    interrupted_tail = (
        args.allow_interrupted_tail and index == len(segments)
        and result.returncode == expected_returncode
        and audit["status"] == segment.get("integrity") == trailerless_status
        and audit["has_completion_trailer"] is False and segment.get("has_completion_trailer") is False
        and "closure_reason" not in audit and "closure_reason" not in segment
    )
    normal_trailer = (
        result.returncode == expected_returncode
        and audit["status"] == closed_status and audit["has_completion_trailer"]
        and audit["closure_reason"] == segment["closure_reason"] == "Normal"
    )
    check((normal_trailer or interrupted_tail) and not audit["has_terminal_gap"]
          and not audit["is_truncated"], f"Invalid trailer: {path}")
    check(int(audit.get("trailer_overruns", 0)) == 0, f"Overruns recorded in trailer: {path}")
    blocks = int(audit["total_blocks"])
    samples = int(audit["total_samples_per_channel"])
    check(gaps == int(segment["gaps"]) and int(audit["corrupted_blocks"]) == 0,
          f"Gap or corruption: {path}")
    first_sequence = int(audit["first_verified_sequence"])
    check(first_sequence == int(segment[first_sequence_key]) and first_sequence >= next_sequence
          and int(audit["last_verified_sequence"]) == int(segment[last_sequence_key]),
          f"Sequence mismatch: {path}")
    crosses_rotation_gap = first_sequence > next_sequence
    check(not crosses_rotation_gap or gaps > 0, f"Unmarked sequence gap at segment start: {path}")
    if gaps and (crosses_rotation_gap or args.report_gap_boundaries):
        scan = subprocess.run([args.daemon, "--scan-gaps", path], stdout=subprocess.PIPE, text=True)
        check(scan.returncode == 0, f"Failed to scan gaps: {path}")
        events = [json.loads(line) for line in scan.stdout.splitlines()]
        regions = [event for event in events if event.get("event") == "gap"]
        check(not crosses_rotation_gap or any(
            event.get("reason") == "Sequence discontinuity"
            and event.get("previous_block_time_ns") is None
            and event.get("resumed_sequence") == str(first_sequence)
            for event in regions), f"Unmarked sequence gap at segment start: {path}")
        if args.report_gap_boundaries:
            check(len(regions) == gaps, f"Gap count mismatch in scan: {path}")
            for region in regions:
                local_index = int(region["sample_boundary_index"])
                check(0 <= local_index < samples and region["resumed_sequence"] is not None,
                      f"Invalid resumed sample boundary: {path}")
                gap_boundaries.append(dict(segment=index, sample_index=total_samples + local_index,
                                           resumed_sequence=region["resumed_sequence"]))
    sequence_span = int(audit["last_verified_sequence"]) - first_sequence + 1
    check(sequence_span >= blocks and (gaps or sequence_span == blocks),
          f"Sequence span mismatch: {path}")
    check(blocks == int(segment["total_blocks"])
          and (interrupted_tail or blocks == int(audit["trailer_total_blocks"]))
          and samples == int(segment["total_samples_per_channel"]), f"Count mismatch: {path}")
    check("first_verified_timestamp_ns" in audit and "last_verified_timestamp_ns" in audit
          and "max_verified_block_interval_ns" in audit,
          "Audit executable must report verified block timestamps")
    start = int(audit["first_verified_timestamp_ns"])
    end = int(audit["last_verified_timestamp_ns"])
    check(start == int(segment["start_timestamp_ns"]) and end == int(segment["end_timestamp_ns"]),
          f"Timestamp mismatch: {path}")
    check(0 <= start <= end and (previous_end is None or previous_end <= start),
          f"Timestamp order mismatch: {path}")
    if first_timestamp is None:
        first_timestamp = start
    if previous_end is not None and start - previous_end > max_between_segments:
        max_between_segments = start - previous_end
        rotation_location = dict(segment=index, end_sequence=first_sequence, end_timestamp_ns=start)
    interval = int(audit["max_verified_block_interval_ns"])
    if interval > max_within_segment:
        max_within_segment = interval
        if "max_interval_end_sequence" in audit and "max_interval_end_timestamp_ns" in audit:
            end_sequence = int(audit["max_interval_end_sequence"])
            end_timestamp = int(audit["max_interval_end_timestamp_ns"])
            check(first_sequence < end_sequence <= int(audit["last_verified_sequence"])
                  and start <= end_timestamp - interval <= end_timestamp <= end,
                  f"Invalid maximum interval location: {path}")
            within_location = dict(segment=index, end_sequence=end_sequence, end_timestamp_ns=end_timestamp)
        else:
            within_location = None
    previous_end = end
    if "estimated_host_time_regressions" in audit and "max_estimated_host_time_regression_ns" in audit:
        within_segment_regressions += int(audit["estimated_host_time_regressions"])
        max_host_time_regression = max(max_host_time_regression,
                                       int(audit["max_estimated_host_time_regression_ns"]))
        if previous_sample_host_time is not None and previous_sample_host_time > start:
            rotation_regressions += 1
            max_host_time_regression = max(max_host_time_regression, previous_sample_host_time - start)
        last_estimate = audit.get("last_estimated_sample_host_time_ns")
        previous_sample_host_time = int(last_estimate) if last_estimate is not None else None
    else:
        have_host_time_metrics = False
        previous_sample_host_time = None
    next_sequence = int(audit["last_verified_sequence"]) + 1
    total_blocks += blocks
    total_samples += samples
    total_gaps += gaps

check(total_blocks == int(manifest["total_blocks"]) and total_samples == int(manifest["total_samples_per_channel"]),
      "Manifest totals mismatch")
torn_tail_report = None
if torn_tail is not None:
    name = torn_tail.get("file_name", "")
    index = len(segments) + 1
    check(isinstance(name, str) and Path(name).name == name and name not in seen_names
          and torn_tail.get("index") == index, "Invalid omitted tail segment")
    path = args.manifest.parent / name
    check(path.stat().st_size == int(torn_tail["file_size_bytes"]), f"Size mismatch: {path}")
    with path.open("rb") as source:
        crc = zlib.crc32(source.read())
    check(crc == int(torn_tail["file_crc32"], 16), f"CRC mismatch: {path}")
    result = subprocess.run([args.daemon, "--audit", path], stdout=subprocess.PIPE, text=True)
    check(result.stdout.strip(), f"Audit produced no report: {path}")
    audit = json.loads(result.stdout)
    blocks = int(audit["total_blocks"])
    check(audit.get("session_uuid") == session_uuid and audit.get("segment_index") == index
          and audit["is_truncated"] is True and int(audit["corrupted_blocks"]) == 1
          and int(audit["gaps_detected"]) == 0 and audit["has_completion_trailer"] is False
          and not audit["has_terminal_gap"]
          and (blocks == 0 or int(audit["first_verified_sequence"]) == next_sequence),
          f"Omitted tail is not a torn final block: {path}")
    torn_tail_report = dict(segment=index, file_name=name, verified_blocks=blocks,
                            verified_samples_per_channel=int(audit["total_samples_per_channel"]))
check(total_gaps == args.expected_gaps, f"Expected {args.expected_gaps} gaps, found {total_gaps}")
if args.verify_gap_export is not None:
    resumed_samples = {boundary["sample_index"] for boundary in gap_boundaries}
    with tempfile.TemporaryDirectory(prefix="librescope-gap-export-") as directory:
        for sample in sorted(resumed_samples):
            start = max(0, sample - 1)
            output = Path(directory) / f"gap-{sample}.csv"
            subprocess.run([args.verify_gap_export, args.manifest, "--time-ref", "sample",
                            "--start", str(start), "--count", str(sample - start + 1), "-o", output],
                           check=True, stdout=subprocess.DEVNULL)
            with output.open(encoding="utf-8", newline="") as stream:
                rows = csv.DictReader(line for line in stream if not line.startswith("#"))
                observed = [(row.get("SampleIndex"), row.get("Gap")) for row in rows]
            expected = [(str(index), str(int(index in resumed_samples))) for index in range(start, sample + 1)]
            check(observed == expected,
                  f"CSV does not mark the resumed sample at index {sample}")
span = previous_end - first_timestamp
max_interval = max(max_within_segment, max_between_segments)
check(span >= args.min_span_seconds * 1_000_000_000, f"Verified span too short: {span} ns")
check(args.max_block_interval_ms is None or max_interval <= args.max_block_interval_ms * 1_000_000,
      f"Verified block interval too long: {max_interval} ns")
check(args.max_rotation_interval_ms is None or len(segments) > 1,
      "A rotation interval limit requires at least two segments")
check(args.max_rotation_interval_ms is None or max_between_segments <= args.max_rotation_interval_ms * 1_000_000,
      f"Verified rotation interval too long: {max_between_segments} ns")
delivered_rate = total_samples * 1_000_000_000 / span if span else None
print(json.dumps(dict(manifest_sha256=manifest_sha256,
                      span_ns=span, delivered_samples_per_channel_per_second=delivered_rate,
                      max_block_interval_ns=max_interval,
                      max_within_segment_interval_ns=max_within_segment,
                      max_between_segments_interval_ns=max_between_segments,
                      max_within_segment_location=within_location,
                      max_between_segments_location=rotation_location,
                      estimated_host_time_regressions=(
                          within_segment_regressions + rotation_regressions if have_host_time_metrics else None),
                      estimated_host_time_rotation_regressions=rotation_regressions if have_host_time_metrics else None,
                      max_estimated_host_time_regression_ns=max_host_time_regression if have_host_time_metrics else None,
                      final=manifest["final"], segments=len(segments), blocks=total_blocks,
                      samples_per_channel=total_samples, gaps=total_gaps,
                      **({"gap_boundaries": gap_boundaries} if args.report_gap_boundaries else {}),
                      **({"interrupted_tail": True} if interrupted_tail else {}),
                      **({"omitted_torn_tail": torn_tail_report} if torn_tail_report else {}))))
