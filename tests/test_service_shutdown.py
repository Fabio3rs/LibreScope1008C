"""Exercise local daemon signal shutdown in an isolated process group."""
import base64
import io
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


def connect_peer(directory, name):
    if os.name == "nt":
        pipe = open(r"\\.\pipe\librescope-v1-" + name, "r+b", buffering=0)
        return io.BufferedRWPair(pipe, pipe, 64 * 1024)
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as connection:
        connection.settimeout(4)
        connection.connect(str(directory / "librescope-v1" / name))
        return connection.makefile("rwb", buffering=64 * 1024)


def check_daemon(executable, directory, fail, observer=None):
    name = "signal-" + uuid.uuid4().hex[:8]
    output = directory / (name + "-\u03a9")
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
                    peer = connect_peer(directory, name)
                    break
                except OSError:
                    if daemon.poll() is not None or time.monotonic() >= end:
                        raise RuntimeError("service endpoint unavailable")
                    time.sleep(.04)
            with peer, ExitStack() as observers:
                def request(op, expected_ok=True, **fields):
                    peer.write(json.dumps({"v": 1, "op": op, **fields}).encode() + b"\n")
                    peer.flush()
                    response = json.loads(peer.readline())
                    assert response["ok"] == expected_ok, response
                    return response

                assert request("status")["state"] == "idle"
                empty = request("latest", include_measurements=True)
                rev = empty["preview_revision"]
                assert empty["latest"] == [[]] * 8
                unchanged = request("latest", include_measurements=True, if_preview_revision=rev)
                assert unchanged["state"] == "idle" and unchanged["preview_revision"] == rev
                assert "latest" not in unchanged and "measurements" not in unchanged
                usb = dict(device="usb", channels=1, rate=1, storage="raw", mode="triggered")
                configured = request("configure", **usb, trigger="normal", trigger_edge="falling")
                assert configured["trigger"] == "normal" and configured["trigger_edge"] == "falling"
                request("configure", expected_ok=False, **usb, trigger_edge="both")
                assert request("status")["trigger_edge"] == "falling"
                for invalid in (2, 0, 1.5, "1", None):
                    request("configure", expected_ok=False, **usb, trigger_channel=invalid)
                assert request("configure", **usb, trigger="normal", trigger_channel=1)["trigger_channel"] == 1
                for invalid in (None, False, "", "invalid"):
                    request("configure", expected_ok=False, **usb, trigger=invalid)
                assert request("status")["trigger"] == "normal"
                defaults = request("configure", **usb)
                assert defaults["trigger"] == "auto" and defaults["trigger_edge"] == "rising"
                assert "trigger_channel" not in defaults
                assert defaults["configured_channel_rate_hz"] == 800000
                assert request("configure", **usb, channel_ranges={"1":"400mV"})["channel_ranges"] == {"1":"400mV"}
                for invalid in (None, [], {"2":"2.5V"}, {"01":"20V"}, {"1":2.5}, {"1":"5V"}):
                    request("configure", expected_ok=False, **usb, channel_ranges=invalid)
                    assert request("status")["channel_ranges"] == {"1":"400mV"}
                assert request("configure", **usb, channel_ranges={"1":"20V"})["channel_ranges"] == {}
                for mode, rate, mask, hz in (("triggered", 1, 31, 800000 / 6),
                                             ("roll", 8, 137, 4012 / 5), ("scan", 10, 137, 200)):
                    cfg = request("configure", device="usb", mode=mode, rate=rate, channel_mask=mask, storage="raw")
                    assert abs(cfg["configured_channel_rate_hz"] - hz) < 1e-6
                    assert request("status")["configured_channel_rate_hz"] == cfg["configured_channel_rate_hz"]
                settings = request("configure", device="sim", channels=2, rate=3,
                                   storage="volts", mode="triggered")
                assert settings["channels"] == 2 and "trigger" not in settings
                assert settings["configured_channel_rate_hz"] == 200000
                def wait_status(predicate):
                    end = time.monotonic() + 6
                    while True:
                        status = request("status")
                        if predicate(status):
                            return status
                        if time.monotonic() >= end:
                            raise RuntimeError(f"unexpected worker state {status}")
                        time.sleep(.05)

                # Both sessions begin with a real file-open failure. One exits
                # with that error; the other recovers on the same connection.
                output.rmdir()
                failed_file = Path(request("start")["file"])
                status = wait_status(lambda s: s["state"] == "error")
                assert status["error"] and not failed_file.exists() and int(status["blocks"]) == 0
                cleared = request("latest", if_preview_revision=rev)
                assert cleared["preview_revision"] != rev and cleared["latest"] == [[]] * 8
                assert cleared["error"] == status["error"]
                if not fail:
                    output.mkdir()
                    started = request("start")
                    recorded = Path(started["file"])
                    assert recorded != failed_file and not started["error"]
                    status = wait_status(lambda s: s["state"] == "recording" and int(s["history_blocks"]) >= 128)
                    assert int(status["history_retained_bytes"]) == sum(
                        int(status[key]) for key in ("history_bytes", "history_spare_bytes", "history_detached_bytes")
                    )
                    history = request("history")
                    block = request("history_block", generation=history["generation"],
                                    sequence=history["first_sequence"], channel=1)
                    assert int(block["voltage_points"]) == int(block["total_points"]) > 0
                    assert len(base64.b64decode(block["analysis_f32le"], validate=True)) == 4 * min(
                        4000, int(block["voltage_points"])
                    )
                    assert len(block.get("raw16", [])) == min(4000, int(block["raw_points"]))
                    region = request("history_range", generation=history["generation"],
                                     sequence=history["first_sequence"], channel=1, blocks=128)
                    assert len(region["spans"]) == 128 and 0 < region["page_points"] < 4000
                    assert all("analysis_f32le" in span for span in region["spans"])
                    first = region["spans"][0]
                    first_page = base64.b64decode(first["analysis_f32le"], validate=True)
                    assert len(first_page) == 4 * region["page_points"]
                    remainder = request("history_block", generation=history["generation"],
                                        sequence=first["sequence"], channel=1, offset=region["page_points"])
                    assert first_page + base64.b64decode(remainder["analysis_f32le"], validate=True) == (
                        base64.b64decode(block["analysis_f32le"], validate=True)
                    )
                    metadata = request("history_range", generation=history["generation"],
                                       sequence=history["first_sequence"], channel=1, blocks=128, page_points=0)
                    assert metadata["page_points"] == 0
                    assert metadata["spans"] == [
                        {key: value for key, value in span.items() if key not in ("analysis_f32le", "raw16")}
                        for span in region["spans"]
                    ]
                    request("history_range", generation=history["generation"], sequence=history["first_sequence"],
                            channel=1, blocks=128, page_points=1.5, expected_ok=False)
                    latest = request("latest", if_preview_revision=cleared["preview_revision"])
                    assert latest["sample_rate_hz"] == 200000 and len(latest["latest"][1]) == 512
                    assert latest["latest"][2:] == [[]] * 6
                    measured = request("measurements")["measurements"][0]
                    assert measured["vpp"] > 0 and 512 < measured["points"] <= 4000
                    if observer:
                        gui_env = dict(env, LIBRESCOPE_ENDPOINT=name, QT_QPA_PLATFORM="offscreen",
                                       QT_QUICK_BACKEND="software")
                        observed = subprocess.run([observer, "--observe-service"], env=gui_env,
                                                  capture_output=True, timeout=15)
                        assert observed.returncode == 0, observed.stdout + observed.stderr
                        after_close = request("status")
                        assert daemon.poll() is None and after_close["state"] == "recording"
                        continued = wait_status(lambda s: s["state"] == "recording" and
                                                int(s["blocks"]) > int(after_close["blocks"]))
                        assert continued["file"] == started["file"]
                    stalled = observers.enter_context(connect_peer(directory, name))
                    query = b'{"v":1,"op":"latest"}\n'
                    stalled.write(query)
                    stalled.flush()
                    assert len(json.loads(stalled.readline())["latest"][0]) == 512
                    # Leave more waveform replies pending than the stream can buffer.
                    stalled.write(query * 96)
                    stalled.flush()
                    assert request("stop")["ok"]
                    finished = wait_status(lambda s: s["state"] == "finished")
                    diagnostics = request("recording")
                    assert int(diagnostics["in_flight_bytes"]) == 0
                    assert 0 < int(diagnostics["peak_in_flight_bytes"]) <= int(diagnostics["last_retained_queue_bytes"])
                    assert int(diagnostics["retained_queue_bytes"]) == 0
                    assert int(diagnostics["last_retained_queue_bytes"]) > 0
                    subprocess.run([executable, "--verify-file", str(recorded), "--expect-blocks",
                                    finished["blocks"]], check=True, timeout=5)
                    if observer:
                        gui_recording = subprocess.run([observer, "--exercise-service-recording"], env=gui_env,
                                                       capture_output=True, timeout=24)
                        assert gui_recording.returncode == 0, gui_recording.stdout + gui_recording.stderr
                        state = request("status")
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
                        single = request("status")
                        assert single["state"] == "finished" and single["blocks"] == "1"
                        assert single["file"] != state["file"]
                    recorded = Path(request("start")["file"])
                    wait_status(lambda s: s["state"] == "recording" and int(s["blocks"]) > 0)
                daemon.send_signal(signal.CTRL_BREAK_EVENT if os.name == "nt" else signal.SIGTERM)
                code = daemon.wait(timeout=10)
                assert code == int(fail), (code, fail)
            log.seek(0)
            text = log.read()
            if fail:
                assert status["error"].encode() in text, text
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
            while True:
                try:
                    peer = connect_peer(directory, name)
                    break
                except OSError:
                    if daemon.poll() is not None or time.monotonic() >= deadline:
                        raise RuntimeError("service endpoint unavailable")
                    time.sleep(.04)
            with peer:
                def request(op, **fields):
                    peer.write(json.dumps({"v": 1, "op": op, **fields}).encode() + b"\n")
                    peer.flush()
                    result = json.loads(peer.readline())
                    assert result["ok"], result
                    return result

                def wait_status(predicate):
                    deadline = time.monotonic() + 5
                    while True:
                        status = request("status")
                        if predicate(status):
                            return status
                        if time.monotonic() >= deadline:
                            raise RuntimeError(f"Unexpected worker state: {status}")
                        time.sleep(.02)

                request("configure", device="sim", channels=2, rate=3,
                        storage="volts", mode="triggered")
                failed = Path(request("start")["file"])
                status = wait_status(lambda s: s["state"] == "error")
                assert "I/O error" in status["error"] and failed.stat().st_size == 40_000, status
                original = failed.read_bytes()
                started = request("start", rotate_bytes=1)
                assert Path(started["file"]) != failed and not started["error"], started
                wait_status(lambda s: s["state"] == "recording" and int(s["blocks"]) >= 2)
                request("stop")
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
