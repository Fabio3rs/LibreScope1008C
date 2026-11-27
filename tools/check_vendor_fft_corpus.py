"""Check the documented differential FFT cases from vendor_fft_probe JSONL."""
import argparse
import itertools
import cmath
import json
import math
import re
import struct
import sys
from pathlib import Path


SIGNALS = ("sine_1vpk_bin64", "sine_1vpk_bin64_5", "dc_1v")
IMPULSE = "impulse_n_over_8"
NYQUIST = "nyquist_1vpk"
TWO_TONE = "two_tones_bins32_79"
ARCHIVED_CH1 = "archived_ch1"
TOLERANCE = 1e-6


def archived_ch1():
    fixture = Path(__file__).resolve().parents[1] / "tests/fixtures/pcap_batch47_fixture.hpp"
    banks = re.findall(r"kBatch47Bank[23] = \{([^}]+)\};", fixture.read_text(encoding="utf-8"))
    if len(banks) != 2:
        raise ValueError("Expected two archived USB sample banks")
    rows = b"".join(bytes(int(word, 16) for word in re.findall(r"0x[0-9a-fA-F]{2}", bank))
                    for bank in banks)
    if len(rows) != 8000:
        raise ValueError("Expected 8,000 archived USB sample bytes")
    return [((struct.unpack_from("<H", rows, i * 16)[0] & 0xFFF) - 2048) / 2048
            for i in range(256)]


def reference_linear(n, vendor=False, extra=None):
    """Compute the probe spectra directly from the input and window weights."""
    cosines = [(1,), (.5, -.5), (.54, -.46), (.42, -.5, .08), None,
               (.5, -.965, .645, -.194, .0161)]
    if vendor:
        cosines[5] = (1, -1.93, .902, 0, .0322)
    weighted = {}
    archived = archived_ch1() if extra == ARCHIVED_CH1 else None
    for window, coefficients in enumerate(cosines):
        weights = [sum(a * math.cos(math.tau * k * i / (n - 1))
                       for k, a in enumerate(coefficients)) if coefficients is not None
                   else (1 - i / (n - 1) if vendor else 1 - abs(2 * i / (n - 1) - 1))
                   for i in range(n)]
        weight_sum = sum(weights)
        for signal, frequency in zip(SIGNALS, (64, 64.5, None)):
            samples = [1 if frequency is None else math.sin(math.tau * frequency * i / n)
                       for i in range(n)]
            if not vendor:
                samples = [struct.unpack("f", struct.pack("f", sample))[0] for sample in samples]
            weighted[signal, window] = [s * w / weight_sum for s, w in zip(samples, weights)]
        if extra == IMPULSE:
            weighted[IMPULSE, window] = [weights[i] / weight_sum if i == n // 8 else 0 for i in range(n)]
        if extra == NYQUIST:
            weighted[NYQUIST, window] = [(-1 if i % 2 else 1) * w / weight_sum
                                         for i, w in enumerate(weights)]
        if extra == TWO_TONE:
            samples = [math.sin(math.tau * 32 * i / n) + 0.25 * math.sin(math.tau * 79 * i / n)
                       for i in range(n)]
            if not vendor:
                samples = [struct.unpack("f", struct.pack("f", sample))[0] for sample in samples]
            weighted[TWO_TONE, window] = [s * w / weight_sum for s, w in zip(samples, weights)]
        if archived is not None:
            weighted[ARCHIVED_CH1, window] = [s * w / weight_sum for s, w in zip(archived, weights)]

    magnitudes = {key: [] for key in weighted}
    for k in range(n // 2 + 1):
        basis = [cmath.exp(-1j * math.tau * k * i / n) for i in range(n)]
        scale = 1 if not vendor and k in (0, n // 2) else 2
        for key, samples in weighted.items():
            magnitudes[key].append(scale * abs(sum(x * y for x, y in zip(samples, basis))))
    return magnitudes


def check(path, n, extra=None):
    signals = (*SIGNALS, extra) if extra else SIGNALS
    expected = set(itertools.product(signals, range(6), range(2)))
    reference = reference_linear(n, extra=extra)
    vendor_reference = reference_linear(n, vendor=True, extra=extra)
    seen = set()
    spectra = {}
    with path.open(encoding="utf-8") as corpus:
        for line in corpus:
            row = json.loads(line)
            key = row["signal"], row["window"], row["decibels"]
            vendor = row["magnitudes"]
            local = row["librescope_magnitudes"]
            if (key not in expected or key in seen or row["n"] != n or
                    row["status"] != 1 or row["librescope_valid"] is not True or
                    len(vendor) != n // 2 or len(local) != n // 2 + 1 or
                    row["vendor_nonfinite"] or row["librescope_nonfinite"] or
                    not all(value is not None and math.isfinite(value) for value in itertools.chain(vendor, local))):
                raise ValueError(f"Incomplete or invalid spectrum for {key}")
            seen.add(key)
            spectra[key] = (vendor, local)
            signal, window, decibels = key
            for label, model, observed in (("LibreScope", reference, local),
                                            ("Vendor", vendor_reference, vendor)):
                for k, (linear, actual) in enumerate(zip(model[signal, window], observed)):
                    if decibels and linear < 1e-7:
                        continue
                    expected_value = 20 * math.log10(linear) if decibels else linear
                    tolerance = 1e-4 if decibels else TOLERANCE
                    if abs(actual - expected_value) > tolerance:
                        raise ValueError(f"{label} diverged from direct DFT for {key}, bin {k}")
            if signal == SIGNALS[0] and window < 4 and not decibels:
                if (vendor.index(max(vendor)) != 64 or local.index(max(local)) != 64 or
                        max(abs(a - b) for a, b in zip(vendor, local)) >= TOLERANCE):
                    raise ValueError(f"Bin-centered tone diverged for {key}")
            if signal == "dc_1v" and window == 0:
                vendor_dc, local_dc = (20 * math.log10(2), 0) if decibels else (2, 1)
                if abs(vendor[0] - vendor_dc) > TOLERANCE or abs(local[0] - local_dc) > TOLERANCE:
                    raise ValueError(f"Unexpected DC normalization for {key}")
            if signal == "dc_1v" and window == 4 and not decibels:
                # A linear ramp has this magnitude response regardless of its direction.
                ramp = [2] + [2 / ((n - 1) * math.sin(math.pi * k / n)) for k in range(1, n // 2)]
                if max(abs(a - b) for a, b in zip(vendor, ramp)) > TOLERANCE:
                    raise ValueError(f"Vendor Bartlett response no longer matches a ramp for {key}")
    if seen != expected:
        raise ValueError(f"Missing spectra: {sorted(expected - seen)}")
    for signal, window in itertools.product(signals, range(6)):
        vendor_linear, local_linear = spectra[signal, window, 0]
        vendor_db, local_db = spectra[signal, window, 1]
        previous_db = 0
        for k, (linear, actual) in enumerate(zip(vendor_linear, vendor_db)):
            if linear > 0:
                previous_db = 20 * math.log10(linear)
            if abs(actual - previous_db) > 1e-4:
                raise ValueError(f"Unexpected vendor dB conversion for {(signal, window)}, bin {k}")
        for k, (linear, actual) in enumerate(zip(local_linear, local_db)):
            expected_db = 20 * math.log10(linear) if linear > 1e-12 else -120
            if abs(actual - expected_db) > 1e-4:
                raise ValueError(f"Unexpected LibreScope dB conversion for {(signal, window)}, bin {k}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("corpus", type=Path)
    parser.add_argument("n", nargs="?", type=int, choices=(256, 512, 1024, 2048), default=1024)
    extras = parser.add_mutually_exclusive_group()
    extras.add_argument("--impulse", dest="extra", action="store_const", const=IMPULSE)
    extras.add_argument("--nyquist", dest="extra", action="store_const", const=NYQUIST)
    extras.add_argument("--two-tone", dest="extra", action="store_const", const=TWO_TONE)
    extras.add_argument("--archived-ch1", dest="extra", action="store_const", const=ARCHIVED_CH1)
    args = parser.parse_args()
    if args.extra == ARCHIVED_CH1 and args.n != 256:
        parser.error("--archived-ch1 requires N=256")
    try:
        check(args.corpus, args.n, args.extra)
    except (ValueError, OSError, KeyError, TypeError) as error:
        sys.exit(str(error))
    print(f"{48 if args.extra else 36} pairs checked against direct DFT references for LibreScope and the vendor.")
