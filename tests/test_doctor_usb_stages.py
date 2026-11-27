"""Exercise the Linux doctor's USB stages against a deterministic libusb shim."""

import json
import os
import subprocess
import sys


doctor, shim = sys.argv[1:]
for scenario, mode, layer, status, code, detail in (
    ("init", "--protocol", "USB Subsystem", "FAIL", -1, "inicializar"),
    ("enumeration", "--protocol", "USB Enumeration", "FAIL", -1, "enumerar"),
    ("absent", "--protocol", "Hardware Detection", "FAIL", None, "Nenhum"),
    ("absent", None, "Hardware Detection", "WARN", None, "Nenhum"),
    ("missing-endpoint", None, "USB Descriptors", "WARN", None, "bulk 0x81"),
    ("missing-endpoint", "--protocol", "USB Descriptors", "FAIL", None, "bulk 0x81"),
    ("first-missing-endpoint", "--protocol", "USB Descriptors", "FAIL", None, "bulk 0x81"),
    ("access", "--protocol", "USB Permissions & Driver", "FAIL", -3, "Permissao"),
    ("unplug", "--protocol", "Device Open", "FAIL", -4, "NO_DEVICE"),
    ("unsupported", "--protocol", "USB Driver Configuration", "FAIL", -12, "NOT_SUPPORTED"),
    ("claim", "--protocol", "Interface Claim", "FAIL", -6, "BUSY"),
    ("short-write", "--protocol", "ARM Version", "FAIL", None, "Envio E9 incompleto"),
    ("timeout", "--protocol", "ARM Version", "FAIL", -7, "Recepcao E9"),
    ("short-reply", "--protocol", "ARM Version", "FAIL", None, "tamanho inesperado"),
    ("timeout", "--claim", "Interface Claim", "OK", None, "reivindicada"),
    ("success", "--protocol", "ARM Version", "OK", None, "1.9"),
    ("descriptor-unavailable", "--protocol", "ARM Version", "OK", None, "1.9"),
    ("second-missing-endpoint", "--protocol", "ARM Version", "OK", None, "1.9"),
):
    args = [doctor, "--json"] + ([mode] if mode else [])
    result = subprocess.run(args, capture_output=True, text=True,
                            env={**os.environ, "LD_PRELOAD": shim, "LIBRESCOPE_DOCTOR_MOCK": scenario})
    report = json.loads(result.stdout)
    check = next(item for item in report["checks"] if item["layer"] == layer)
    assert (check["status"], check["libusb_code"]) == (status, code), (scenario, check)
    assert detail in check["detail"], (scenario, check)
    if scenario == "unsupported":
        assert "WSL" in check["recommendation"] and "Zadig" not in check["recommendation"], check
    if scenario in ("missing-endpoint", "first-missing-endpoint"):
        assert all(item["layer"] != "Interface Claim" for item in report["checks"]), report
    if scenario in ("descriptor-unavailable", "second-missing-endpoint"):
        descriptor_warning = next(item for item in report["checks"]
                                  if item["layer"] == "USB Descriptors" and item["status"] == "WARN")
        assert descriptor_warning["libusb_code"] == (-3 if scenario == "descriptor-unavailable" else None)
        assert report["warnings"] == (1 if scenario == "descriptor-unavailable" else 2)
    assert result.returncode == report["errors"] == (1 if status == "FAIL" else 0), (scenario, report)
    if layer != "ARM Version":
        assert all(item["layer"] != "ARM Version" for item in report["checks"]), (scenario, report)
