"""Two simulated daemons coexist: independent state, endpoints and recordings.

Each daemon owns a sandbox (runtime/IPC directory, recordings, log) and a
unique endpoint name. The test configures them differently, records on both
at once, stops one and checks the other keeps acquiring; then checks the
failure cases that could make one instance damage another: a name collision,
a crashed daemon's endpoint being reclaimed, and invalid configurations.
"""
from contextlib import ExitStack
import os
from pathlib import Path
import subprocess
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parent))
import librescope_rpc  # noqa: E402
from librescope_testing import Daemon, Sandbox, run_in_private_console  # noqa: E402

TRIGGERED, ROLL = 1, 2


def wait_for(client, predicate, what, timeout=8):
    end = time.monotonic() + timeout
    while True:
        status = client.call("service.status")
        if predicate(status):
            return status
        if status["state"] == "error" or time.monotonic() >= end:
            raise AssertionError(f"{what}: {status}")
        time.sleep(0.03)


def endpoint_exists(sandbox, name):
    if os.name == "nt":
        # A named pipe has no file; a pipe that no server owns cannot be opened.
        try:
            librescope_rpc.connect_stream(sandbox.runtime, name).close()
            return True
        except FileNotFoundError:
            return False
        except OSError:
            return True  # exists but every instance is busy
    return (sandbox.runtime / "librescope-v1" / name).is_socket()


def frequency(client, channel=0):
    latest = client.call("preview.latest", {"traces": False, "measurements": True})
    measured = latest["channels"][channel]["measurement"]
    return measured["frequency"] if measured else None, latest


def verify(executable, path, expected_blocks):
    result = subprocess.run([executable, "--verify-file", str(path), "--expect-blocks", str(expected_blocks)],
                            capture_output=True, text=True, timeout=20)
    assert result.returncode == 0, (path, expected_blocks, result.stdout, result.stderr)


def coexistence(executable, schema):
    with ExitStack() as stack:
        boxes = [stack.enter_context(Sandbox("multi")) for _ in range(2)]
        names = [box.endpoint(label) for box, label in zip(boxes, ("a", "b"))]
        daemons = [stack.enter_context(Daemon(executable, box, name)) for box, name in zip(boxes, names)]
        clients = [stack.enter_context(d.connect(schema)) for d in daemons]
        a, b = clients

        # Different settings on each instance, read back from each.
        settings = [dict(device="sim", channel_mask=1, rate=3, mode=ROLL, storage="volts", sim_ch1_hz=500.0),
                    dict(device="sim", channel_mask=3, rate=2, mode=TRIGGERED, storage="volts", sim_ch1_hz=2000.0)]
        rates = [c.call("acquisition.configure", s)["configured_channel_rate_hz"] for c, s in zip(clients, settings)]
        assert rates[0] != rates[1], rates
        for client, setting, rate in zip(clients, settings, rates):
            status = client.call("service.status")
            assert status["state"] == "idle" and status["config"]["channel_mask"] == setting["channel_mask"]
            assert status["config"]["mode"] == setting["mode"] and status["configured_channel_rate_hz"] == rate

        # Simultaneous recordings, each inside its own sandbox.
        files = [Path(c.call("acquisition.start")["file"]) for c in clients]
        for path, box in zip(files, boxes):
            assert box.recordings in path.parents, (path, box.recordings)
        assert files[0] != files[1]
        for client in clients:
            wait_for(client, lambda s: s["state"] == "recording" and s["blocks"] >= 8, "recording did not start")

        # Each preview reflects its own simulator, not the other's.
        for client, setting, rate in zip(clients, settings, rates):
            end = time.monotonic() + 8
            while True:
                measured, latest = frequency(client)
                if measured and abs(measured - setting["sim_ch1_hz"]) < setting["sim_ch1_hz"] * 0.05:
                    break
                assert time.monotonic() < end, (setting, measured, latest["sample_rate_hz"])
                time.sleep(0.05)
            assert latest["status"]["config"]["channel_mask"] == setting["channel_mask"]
            channels = client.call("preview.latest")["channels"]
            assert bool(channels[1]["display"]) == bool(setting["channel_mask"] & 2), setting

        # Stop daemon A gracefully; B keeps acquiring and recording.
        b_before = b.call("service.status")["blocks"]
        a.close()
        assert daemons[0].stop() == 0, daemons[0].describe()
        assert not endpoint_exists(boxes[0], names[0]), "daemon A left its socket behind"
        assert endpoint_exists(boxes[1], names[1]), "stopping A removed B's endpoint"
        wait_for(b, lambda s: s["state"] == "recording" and s["blocks"] >= b_before + 16,
                 "B stopped acquiring after A shut down")
        assert files[0].exists() and files[1].exists()
        with daemons[1].connect(schema) as second:  # B still accepts new clients
            assert second.call("service.status")["state"] == "recording"
        stopped = b.call("acquisition.stop")
        final = wait_for(b, lambda s: s["state"] in ("finished", "idle"), "B did not finish")
        assert final["file"] == str(files[1]) or stopped["file"] == str(files[1])
        assert not final["error"], final
        b_blocks = b.call("recording.report")["status"]["blocks"]
        verify(executable, files[1], b_blocks)
        # A was stopped mid-recording by its signal; its file must still verify.
        result = subprocess.run([executable, "--verify-file", str(files[0])], capture_output=True, timeout=20)
        assert result.returncode == 0, result.stderr
        b.close()
        assert daemons[1].stop() == 0, daemons[1].describe()
    print("coexistence: OK")


def collision_and_crash(executable, schema):
    with ExitStack() as stack:
        box = stack.enter_context(Sandbox("collide"))
        name = box.endpoint("c")
        owner = stack.enter_context(Daemon(executable, box, name, label="owner"))
        client = stack.enter_context(owner.connect(schema))
        client.call("acquisition.configure", dict(device="sim", channel_mask=1, rate=3, mode=ROLL))

        # Same name, same runtime directory: the newcomer must fail and leave
        # the active endpoint untouched.
        intruder = Daemon(executable, box, name, label="intruder").start()
        try:
            code = intruder.wait(timeout=10)
        finally:
            intruder.kill()
        assert code != 0, intruder.describe()
        assert endpoint_exists(box, name)
        assert client.call("service.status")["config"]["channel_mask"] == 1
        with owner.connect(schema, timeout=2) as again:
            assert again.call("service.status")["config"]["channel_mask"] == 1

        # A crashed daemon: its endpoint is abandoned, so a restart reclaims it
        # and a new client connects to the new instance.
        client.close()
        owner.kill()
        assert owner.returncode != 0
        restarted = stack.enter_context(Daemon(executable, box, name, label="restarted"))
        with restarted.connect(schema) as fresh:
            status = fresh.call("service.status")
            assert status["state"] == "idle" and status["config"]["channel_mask"] != 1, status
        assert restarted.stop() == 0, restarted.describe()
    print("collision and crash recovery: OK")


def invalid_configuration(executable):
    with Sandbox("invalid") as box:
        for args in (["--serve", "bad/name", str(box.recordings)],
                     ["--serve", box.endpoint("x"), str(box.root / "missing")],
                     ["--serve", box.endpoint("x")]):
            result = subprocess.run([executable, *args], env=box.env(), capture_output=True, timeout=10)
            assert result.returncode == 1, (args, result)
        namespace = box.runtime / "librescope-v1"
        assert not namespace.exists() or not any(p.is_socket() for p in namespace.iterdir())
    print("invalid configuration: OK")


def main():
    console = run_in_private_console(__file__, sys.argv, timeout=60)
    if console is not None:
        return console
    executable = sys.argv[1]
    schema = librescope_rpc.load_schema(executable)
    coexistence(executable, schema)
    collision_and_crash(executable, schema)
    invalid_configuration(executable)
    return 0


if __name__ == "__main__":
    sys.exit(main())
