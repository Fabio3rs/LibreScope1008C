"""Check the documented differential FFT cases from vendor_fft_probe JSONL."""
import itertools
import json
import math
import sys
from pathlib import Path


SIGNALS = ("sine_1vpk_bin64", "sine_1vpk_bin64_5", "dc_1v")
TOLERANCE = 1e-6


def check(path):
    expected = set(itertools.product(SIGNALS, range(6), range(2)))
    seen = set()
    with path.open(encoding="utf-8") as corpus:
        for line in corpus:
            row = json.loads(line)
            key = row["signal"], row["window"], row["decibels"]
            vendor = row["magnitudes"]
            local = row["librescope_magnitudes"]
            if (key not in expected or key in seen or row["n"] != 1024 or
                    row["status"] != 1 or row["librescope_valid"] is not True or
                    len(vendor) != 512 or len(local) != 513 or
                    row["vendor_nonfinite"] or row["librescope_nonfinite"] or
                    not all(value is not None and math.isfinite(value) for value in itertools.chain(vendor, local))):
                raise ValueError(f"Incomplete or invalid spectrum for {key}")
            seen.add(key)
            signal, window, decibels = key
            if signal == SIGNALS[0] and window < 4 and not decibels:
                if (vendor.index(max(vendor)) != 64 or local.index(max(local)) != 64 or
                        max(abs(a - b) for a, b in zip(vendor, local)) >= TOLERANCE):
                    raise ValueError(f"Bin-centered tone diverged for {key}")
            if signal == "dc_1v" and window == 0:
                vendor_dc, local_dc = (20 * math.log10(2), 0) if decibels else (2, 1)
                if abs(vendor[0] - vendor_dc) > TOLERANCE or abs(local[0] - local_dc) > TOLERANCE:
                    raise ValueError(f"Unexpected DC normalization for {key}")
    if seen != expected:
        raise ValueError(f"Missing spectra: {sorted(expected - seen)}")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("Usage: check_vendor_fft_corpus.py <differential.jsonl>")
    try:
        check(Path(sys.argv[1]))
    except (ValueError, OSError, KeyError, TypeError) as error:
        sys.exit(str(error))
    print("36 spectra checked, including four matched tones and two DC normalization cases.")
