"""Benchmark recent-block retention in the Windows daemon simulator."""
import argparse
import ctypes
import ctypes.wintypes as wt
import json
from pathlib import Path
import subprocess
import tempfile
import time
import uuid

class Memory(ctypes.Structure):
    _fields_ = [("cb", wt.DWORD), ("faults", wt.DWORD)] + [
        (name, ctypes.c_size_t) for name in (
            "peak", "working", "peak_paged", "paged", "peak_nonpaged", "nonpaged", "pagefile", "peak_pagefile"
        )
    ]

memory_info = ctypes.WinDLL("psapi").GetProcessMemoryInfo
memory_info.argtypes = (wt.HANDLE, ctypes.POINTER(Memory), wt.DWORD)
memory_info.restype = wt.BOOL

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("daemon", type=Path, help="Path to librescope_acqd.exe")
parser.add_argument("--seconds", type=float, default=5, help="Capture duration per trial")
parser.add_argument("--trials", type=int, default=3, help="Number of trials per variant")
parser.add_argument("--regions", action="store_true", help="Request four-block regions at each poll")
args = parser.parse_args()
if args.seconds <= 0 or args.trials <= 0:
    parser.error("seconds and trials must be positive")
binary = args.daemon.resolve()
duration = args.seconds
read_regions = args.regions
for trial in range(args.trials):
    for budget in ((16 << 20,) if read_regions else ((0, 16 << 20) if trial % 2 == 0 else (16 << 20, 0))):
        with tempfile.TemporaryDirectory() as work:
            endpoint = "bench-history-" + uuid.uuid4().hex
            pipe = r"\\.\pipe\librescope-v1-" + endpoint
            daemon = subprocess.Popen([binary, "--serve", endpoint, work],
                                      stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            try:
                deadline = time.monotonic() + 5
                while True:
                    try:
                        client = open(pipe, "r+b", buffering=0)
                        break
                    except FileNotFoundError:
                        if time.monotonic() >= deadline or daemon.poll() is not None:
                            raise
                        time.sleep(0.02)
                with client:
                    def request(op, **kwargs):
                        client.write(json.dumps({"v": 1, "op": op, **kwargs}).encode() + b"\n")
                        response = bytearray()
                        while not response.endswith(b"\n"):
                            chunk = client.read(65536)
                            if not chunk:
                                raise RuntimeError("daemon closed the connection")
                            response.extend(chunk)
                        reply = json.loads(response)
                        if not reply["ok"]:
                            raise RuntimeError(reply)
                        return reply
                    request("configure", device="sim", mode="triggered", storage="volts",
                            rate=3, channel_mask=255, history_bytes=budget)
                    started = request("start")
                    begin = time.monotonic()
                    latencies = []
                    rss = []
                    region_latencies = []
                    while time.monotonic() - begin < duration:
                        t = time.perf_counter()
                        summary = request("history")
                        latencies.append((time.perf_counter() - t) * 1000)
                        if read_regions and int(summary["blocks"]) >= 4:
                            t = time.perf_counter()
                            region = request("history_range", generation=summary["generation"],
                                             sequence=str(int(summary["last_sequence"]) - 3), blocks=4, channel=2)
                            if len(region["spans"]) != 4:
                                raise RuntimeError("incomplete history range reply")
                            region_latencies.append((time.perf_counter() - t) * 1000)
                        mem = Memory()
                        mem.cb = ctypes.sizeof(mem)
                        if not memory_info(daemon._handle, ctypes.byref(mem), mem.cb):
                            raise ctypes.WinError()
                        rss.append(mem.working)
                        time.sleep(0.05)
                    request("stop")
                    deadline = time.monotonic() + 10
                    while request("status")["state"] != "finished":
                        if time.monotonic() >= deadline:
                            raise RuntimeError("recording did not finish")
                        time.sleep(0.02)
                    details = request("recording")
                    history = request("history")
                verified = subprocess.run([binary, "--verify-file", started["file"], "--expect-blocks",
                                            details["blocks"]], capture_output=True, timeout=15)
                if verified.returncode != 0:
                    raise RuntimeError(verified.stderr)
                latencies.sort()
                region_latencies.sort()
                print(json.dumps({"trial": trial + 1, "history_budget": budget,
                    "region_reads": len(region_latencies),
                    "region_p95_ms": region_latencies[int((len(region_latencies) - 1) * 0.95)] if region_latencies else None,
                    "blocks": int(details["blocks"]), "writer_dropped": int(details["dropped_blocks"]),
                    "history_evicted": int(history["evicted"]), "history_missed": int(history["missed"]),
                    "retained_bytes_peak": int(history["peak_bytes"]),
                    "working_set_max": max(rss), "working_set_last": rss[-1],
                    "history_reply_p95_ms": latencies[int((len(latencies)-1)*0.95)],
                    "history_reply_p99_ms": latencies[int((len(latencies)-1)*0.99)]}), flush=True)
            finally:
                if daemon.poll() is None:
                    daemon.kill()
                daemon.wait(timeout=5)
