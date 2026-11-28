"""Exercise local daemon signal shutdown in an isolated process group."""
import json
from contextlib import ExitStack
import os
from pathlib import Path
import signal
import socket
import subprocess
import sys
import tempfile
import time
import uuid

sys.path.insert(0, str(Path(__file__).resolve().parent))
import librescope_rpc  # noqa: E402

TRIGGERED, ROLL, SCAN = 1, 2, 3
RANGE_400MV, RANGE_2V5, RANGE_20V = 1, 2, 3


def connect_peer(schema, directory, name):
    return librescope_rpc.Client(schema, librescope_rpc.connect_stream(directory, name))


def ok(client, method, fields=None):
    return client.call(method, fields)


def rejected(client, method, fields=None):
    try:
        client.call(method, fields)
    except librescope_rpc.RpcError:
        return True
    return False


def check_daemon(executable, directory, fail, observer=None):
    schema = librescope_rpc.load_schema(executable)
    name = "signal-" + uuid.uuid4().hex[:8]
    output = directory / (name + "-Ω")
    output.mkdir()
    env = dict(os.environ, XDG_RUNTIME_DIR=str(directory))
    args = [executable, "--serve", name, str(output)]
    flags = subprocess.CREATE_NEW_PROCESS_GROUP if os.name == "nt" else 0
    with tempfile.TemporaryFile() as log, subprocess.Popen(
        args, stdout=log, stderr=log, env=env, creationflags=flags
    ) as daemon:
        try:
            end = time.monotonic() + 8
            while True:
                try:
                    peer = connect_peer(schema, directory, name)
                    break
                except OSError:
                    if daemon.poll() is not None or time.monotonic() >= end:
                        raise RuntimeError("service endpoint unavailable")
                    time.sleep(.04)
            with peer, ExitStack() as observers:
                def status():
                    return ok(peer, "service.status")

                def configure(**fields):
                    return ok(peer, "acquisition.configure", fields)

                assert status()["state"] == "idle"
                empty = ok(peer, "preview.latest", {"measurements": True})
                rev = empty["revision"]
                assert empty["has_data"] and all(not ch["display"] for ch in empty["channels"])
                unchanged = ok(peer, "preview.latest", {"measurements": True, "if_revision": rev})
                assert unchanged["status"]["state"] == "idle" and unchanged["revision"] == rev
                assert not unchanged["has_data"] and all(ch["measurement"] is None for ch in unchanged["channels"])
                usb = dict(device="usb", channel_mask=1, rate=1, storage="raw", mode=TRIGGERED)
                configured = configure(**usb, trigger={"mode": "normal", "edge": "falling"})
                assert configured["config"]["trigger"]["mode"] == "normal"
                assert configured["config"]["trigger"]["edge"] == "falling"
                for invalid in (2, 9):
                    assert rejected(peer, "acquisition.configure", dict(usb, trigger={"channel": invalid}))
                assert status()["config"]["trigger"]["edge"] == "falling"
                assert configure(**usb, trigger={"mode": "normal", "channel": 1})["config"]["trigger"]["channel"] == 1
                defaults = configure(**usb)
                assert defaults["config"]["trigger"] == {"mode": "auto", "edge": "rising", "channel": 0,
                                                         "level_volts": 0.0, "pre_trigger_percent": 50}
                assert defaults["configured_channel_rate_hz"] == 800000
                ranges = [RANGE_400MV] + [RANGE_20V] * 7
                assert configure(**usb, ranges=ranges)["config"]["ranges"] == ranges
                for invalid in ([RANGE_20V, RANGE_2V5] + [RANGE_20V] * 6,):
                    assert rejected(peer, "acquisition.configure", dict(usb, ranges=invalid))
                    assert status()["config"]["ranges"] == ranges
                assert rejected(peer, "acquisition.configure", dict(usb, ranges=[9] + [RANGE_20V] * 7))
                assert configure(**usb)["config"]["ranges"] == [RANGE_20V] * 8
                for mode, rate, mask, hz in ((TRIGGERED, 1, 31, 800000 / 6),
                                             (ROLL, 8, 137, 4012 / 5), (SCAN, 10, 137, 200)):
                    cfg = configure(device="usb", mode=mode, rate=rate, channel_mask=mask, storage="raw")
                    assert abs(cfg["configured_channel_rate_hz"] - hz) < 1e-6
                    assert status()["configured_channel_rate_hz"] == cfg["configured_channel_rate_hz"]
                settings = configure(device="sim", channel_mask=3, rate=3, storage="volts", mode=TRIGGERED)
                assert settings["config"]["channel_mask"] == 3 and settings["config"]["trigger"] is None
                assert settings["configured_channel_rate_hz"] == 200000

                def wait_status(predicate):
                    end = time.monotonic() + 6
                    while True:
                        current = status()
                        if predicate(current):
                            return current
                        if time.monotonic() >= end:
                            raise RuntimeError(f"unexpected worker state {current}")
                        time.sleep(.05)

                # Both sessions begin with a real file-open failure. One exits
                # with that error; the other recovers on the same connection.
                output.rmdir()
                failed_file = Path(ok(peer, "acquisition.start")["file"])
                current = wait_status(lambda s: s["state"] == "error")
                assert current["error"] and not failed_file.exists() and current["blocks"] == 0
                cleared = ok(peer, "preview.latest", {"if_revision": rev})
                assert cleared["revision"] != rev and all(not ch["display"] for ch in cleared["channels"])
                assert cleared["status"]["error"] == current["error"]
                if not fail:
                    output.mkdir()
                    started = ok(peer, "acquisition.start")
                    recorded = Path(started["file"])
                    assert recorded != failed_file and not started["error"]
                    current = wait_status(lambda s: s["state"] == "recording" and s["history"]["blocks"] >= 128)
                    hist = current["history"]
                    assert hist["retained_bytes"] == hist["bytes"] + hist["spare_bytes"] + hist["detached_bytes"]
                    history = ok(peer, "history.status")
                    block = ok(peer, "history.block", {"generation": history["generation"],
                                                       "sequence": history["first_sequence"], "channel": 1})
                    assert block["voltage_points"] == block["total_points"] > 0
                    assert len(block["analysis"]) == min(4000, block["voltage_points"])
                    assert len(block["raw16"]) == min(4000, block["raw_points"])
                    query = {"generation": history["generation"], "sequence": history["first_sequence"],
                             "channel": 1, "blocks": 128}
                    region = ok(peer, "history.range", query)
                    assert len(region["spans"]) == 128 and 0 < region["page_points"] <= 4000
                    assert all(span["page"] and len(span["page"]["analysis"]) for span in region["spans"])
                    first = region["spans"][0]
                    first_page = first["page"]["analysis"]
                    assert len(first_page) == min(region["page_points"], first["page"]["voltage_points"])
                    if len(first_page) < block["voltage_points"]:
                        remainder = ok(peer, "history.block", {"generation": history["generation"],
                                                               "sequence": first["sequence"], "channel": 1,
                                                               "offset": len(first_page)})
                        assert list(first_page) + list(remainder["analysis"]) == list(block["analysis"])
                    else:
                        assert list(first_page) == list(block["analysis"])
                    metadata = ok(peer, "history.range", dict(query, page_points=0))
                    assert metadata["page_points"] == 0
                    for span, full in zip(metadata["spans"], region["spans"]):
                        assert not span["page"]["analysis"] and not span["page"]["raw16"]
                        page = dict(full["page"], analysis=span["page"]["analysis"], raw16=span["page"]["raw16"])
                        assert span == dict(full, page=page)
                    assert rejected(peer, "history.range", dict(query, page_points=4001))
                    latest = ok(peer, "preview.latest", {"if_revision": cleared["revision"]})
                    assert latest["sample_rate_hz"] == 200000 and len(latest["channels"][1]["display"]) == 512
                    assert all(not ch["display"] for ch in latest["channels"][2:])
                    measured = ok(peer, "preview.latest", {"traces": False, "measurements": True})
                    measured = measured["channels"][0]["measurement"]
                    assert measured["vpp"] > 0 and 512 < measured["points"] <= 4000
                    if observer:
                        gui_env = dict(env, LIBRESCOPE_ENDPOINT=name, QT_QPA_PLATFORM="offscreen",
                                       QT_QUICK_BACKEND="software")
                        observed = subprocess.run([observer, "--observe-service"], env=gui_env,
                                                  capture_output=True, timeout=15)
                        assert observed.returncode == 0, observed.stdout + observed.stderr
                        after_close = status()
                        assert daemon.poll() is None and after_close["state"] == "recording"
                        continued = wait_status(lambda s: s["state"] == "recording" and
                                                s["blocks"] > after_close["blocks"])
                        assert continued["file"] == started["file"]
                    stalled = observers.enter_context(connect_peer(schema, directory, name))
                    first_frame = stalled.call("preview.latest")
                    assert len(first_frame["channels"][0]["display"]) == 512
                    # Leave more waveform replies pending than the stream can buffer
                    # (one write, so the requests themselves fit in the socket buffer).
                    stalled.write(b"".join(stalled.frame("preview.latest", {"analysis": True})[1] for _ in range(96)))
                    assert ok(peer, "acquisition.stop")
                    finished = wait_status(lambda s: s["state"] == "finished")
                    diagnostics = ok(peer, "recording.report")
                    assert diagnostics["in_flight_bytes"] == 0
                    assert 0 < diagnostics["peak_in_flight_bytes"] <= diagnostics["last_retained_queue_bytes"]
                    assert diagnostics["retained_queue_bytes"] == 0
                    assert diagnostics["last_retained_queue_bytes"] > 0
                    subprocess.run([executable, "--verify-file", str(recorded), "--expect-blocks",
                                    str(finished["blocks"])], check=True, timeout=5)
                    if observer:
                        gui_recording = subprocess.run([observer, "--exercise-service-recording"], env=gui_env,
                                                       capture_output=True, timeout=24)
                        assert gui_recording.returncode == 0, gui_recording.stdout + gui_recording.stderr
                        state = status()
                        assert state["state"] == "finished"
                        manifest_path = Path(state["manifest"])
                        manifest = json.loads(manifest_path.read_bytes())
                        assert manifest["final"] and len(manifest["segments"]) >= 2
                        for segment in manifest["segments"]:
                            subprocess.run([executable, "--verify-file", manifest_path.parent / segment["file_name"],
                                            "--expect-blocks", segment["total_blocks"]],
                                           check=True, timeout=5)
                        gui_single = subprocess.run([observer, "--exercise-service-single"], env=gui_env,
                                                    capture_output=True, timeout=15)
                        assert gui_single.returncode == 0, gui_single.stdout + gui_single.stderr
                        single = status()
                        assert single["state"] == "finished" and single["blocks"] == 1
                        assert single["file"] != state["file"]
                    recorded = Path(ok(peer, "acquisition.start")["file"])
                    wait_status(lambda s: s["state"] == "recording" and s["blocks"] > 0)
                daemon.send_signal(signal.CTRL_BREAK_EVENT if os.name == "nt" else signal.SIGTERM)
                code = daemon.wait(timeout=10)
                assert code == int(fail), (code, fail)
            log.seek(0)
            text = log.read()
            if fail:
                assert current["error"].encode() in text, text
            else:
                assert recorded.stat().st_size > 64 and b"[VALIDACAO OK]" in text, text
                subprocess.run([executable, "--verify-file", str(recorded)], check=True, timeout=5)
        finally:
            if daemon.poll() is None:
                daemon.kill()
                daemon.wait()
            if sys.exc_info()[0]:
                log.seek(0)
                print(log.read().decode(errors="replace"), file=sys.stderr)


def check_private_socket(executable, directory):
    namespace = directory / "librescope-v1"
    namespace.mkdir(mode=0o755)
    namespace.chmod(0o755)
    env = dict(os.environ, XDG_RUNTIME_DIR=str(directory))
    args = [executable, "--serve", "private", str(directory)]
    result = subprocess.run(args, env=env, capture_output=True, timeout=5)
    assert result.returncode == 1 and b"Private local socket" in result.stderr
    namespace.chmod(0o700)
    protected = namespace / "private"
    protected.write_text("keep")
    result = subprocess.run(args, env=env, capture_output=True, timeout=5)
    assert result.returncode == 1 and protected.read_text() == "keep"
    protected.unlink()
    listener = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    try:
        listener.bind(str(protected))
        listener.listen(1)
        result = subprocess.run(args, env=env, capture_output=True, timeout=5)
        assert result.returncode == 1 and protected.is_socket()
    finally:
        listener.close()
    # Closing a Unix listener without unlinking it leaves a stale socket.
    assert protected.is_socket()
    with subprocess.Popen(args, env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as service:
        try:
            end = time.monotonic() + 4
            while time.monotonic() < end:
                with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as probe:
                    if probe.connect_ex(str(protected)) == 0:
                        break
                if service.poll() is not None:
                    raise RuntimeError(service.stderr.read().decode(errors="replace"))
                time.sleep(.03)
            else:
                raise RuntimeError("stale socket was not reclaimed")
            service.send_signal(signal.SIGTERM)
            assert service.wait(timeout=5) == 0
        finally:
            if service.poll() is None:
                service.kill()
                service.wait()


def check_restart_after_write_failure(executable, directory):
    import resource

    def limit_capture_size():
        signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
        resource.setrlimit(resource.RLIMIT_FSIZE, (40_000, 40_000))

    name = "write-failure"
    env = dict(os.environ, XDG_RUNTIME_DIR=str(directory))
    with subprocess.Popen(
        [executable, "--serve", name, directory], env=env, preexec_fn=limit_capture_size,
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    ) as daemon:
        try:
            deadline = time.monotonic() + 5
            schema = librescope_rpc.load_schema(executable)
            while True:
                try:
                    peer = connect_peer(schema, directory, name)
                    break
                except OSError:
                    if daemon.poll() is not None or time.monotonic() >= deadline:
                        raise RuntimeError("service endpoint unavailable")
                    time.sleep(.04)
            with peer:
                def wait_status(predicate):
                    deadline = time.monotonic() + 5
                    while True:
                        status = ok(peer, "service.status")
                        if predicate(status):
                            return status
                        if time.monotonic() >= deadline:
                            raise RuntimeError(f"Unexpected worker state: {status}")
                        time.sleep(.02)

                ok(peer, "acquisition.configure", dict(device="sim", channel_mask=3, rate=3,
                                                       storage="volts", mode=TRIGGERED))
                failed = Path(ok(peer, "acquisition.start")["file"])
                status = wait_status(lambda s: s["state"] == "error")
                assert "I/O error" in status["error"] and failed.stat().st_size == 40_000, status
                original = failed.read_bytes()
                started = ok(peer, "acquisition.start", {"recording": {"rotate_bytes": 1}})
                assert Path(started["file"]) != failed and not started["error"], started
                wait_status(lambda s: s["state"] == "recording" and s["blocks"] >= 2)
                ok(peer, "acquisition.stop")
                finished = wait_status(lambda s: s["state"] in ("finished", "error"))
                assert finished["state"] == "finished", finished
                manifest_path = Path(finished["manifest"])
                manifest = json.loads(manifest_path.read_bytes())
                assert manifest["final"] and len(manifest["segments"]) >= 2, manifest
                for segment in manifest["segments"]:
                    subprocess.run(
                        [executable, "--verify-file", manifest_path.parent / segment["file_name"]],
                        check=True, timeout=5,
                    )
                assert failed.read_bytes() == original
        finally:
            if daemon.poll() is None:
                daemon.terminate()
                daemon.wait(timeout=5)


def main():
    if os.name == "nt" and "--console-child" not in sys.argv:
        # A process group can receive Ctrl+Break only within the sender's console.
        # Start the test in a private hidden console even on a headless CI runner.
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = 0
        child = subprocess.run([sys.executable, __file__, *sys.argv[1:], "--console-child"],
                               creationflags=subprocess.CREATE_NEW_CONSOLE, startupinfo=startup,
                               capture_output=True, timeout=40)
        if child.returncode:
            sys.stderr.buffer.write(child.stdout + child.stderr)
        return child.returncode
    with tempfile.TemporaryDirectory() as root:
        directory = Path(root)
        if os.name != "nt":
            check_private_socket(sys.argv[1], directory)
        observer = sys.argv[sys.argv.index("--observer") + 1] if "--observer" in sys.argv else None
        check_daemon(sys.argv[1], directory, False, observer)
        check_daemon(sys.argv[1], directory, True)
        if sys.platform.startswith("linux"):
            check_restart_after_write_failure(sys.argv[1], directory)
    return 0


if __name__ == "__main__":
    sys.exit(main())
