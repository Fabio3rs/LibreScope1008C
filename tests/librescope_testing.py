"""Per-test resources for Python integration tests: sandbox and owned daemons.

Follows the C++ tests/temp_directory.hpp contract: every test owns a private
directory, IPC endpoints are unique, and LIBRESCOPE_TEST_KEEP_ARTIFACTS=1
keeps the directory for inspection. Child processes receive their
configuration through arguments and an explicit environment; this process's
environment is never modified.
"""
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import uuid

sys.path.insert(0, str(Path(__file__).resolve().parent))
import librescope_rpc  # noqa: E402

SUN_PATH_MAX = 107  # sockaddr_un.sun_path holds 108 bytes including the NUL


def keep_artifacts():
    return os.environ.get("LIBRESCOPE_TEST_KEEP_ARTIFACTS", "0") not in ("", "0")


def run_in_private_console(script, argv, timeout):
    """Windows: re-runs `script` in a hidden console of its own.

    A process group receives CTRL_BREAK_EVENT only from inside the same console,
    so graceful daemon shutdown needs one. Returns None when already inside it
    (or not on Windows) and the child's exit code otherwise.
    """
    if os.name != "nt" or "--console-child" in argv:
        return None
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = 0
    env = dict(os.environ, PYTHONIOENCODING="utf-8")
    child = subprocess.run([sys.executable, script, *argv[1:], "--console-child"], env=env,
                           creationflags=subprocess.CREATE_NEW_CONSOLE, startupinfo=startup,
                           capture_output=True, timeout=timeout)
    sys.stdout.buffer.write(child.stdout)
    sys.stderr.buffer.write(child.stderr)
    return child.returncode


class Sandbox:
    """A private directory tree; removed on exit unless artifacts are kept."""

    def __init__(self, label="test"):
        self.root = Path(tempfile.mkdtemp(prefix=f"librescope-{label}-"))
        self.id = uuid.uuid4().hex[:12]
        self.runtime = self._dir("ipc")        # XDG_RUNTIME_DIR for the daemon and clients
        self.recordings = self._dir("recordings")
        self.logs = self._dir("logs")
        self.config = self._dir("config")

    def _dir(self, name):
        path = self.root / name
        path.mkdir(mode=0o700)
        if os.name != "nt":
            path.chmod(0o700)  # the daemon refuses a runtime directory others can enter
        return path

    def endpoint(self, label):
        """A unique service name. Named pipes are machine-wide, so the name
        itself must be unique; on Linux it also lives in this sandbox."""
        name = f"ls-{label}-{self.id}"
        if os.name != "nt":
            path = self.runtime / "librescope-v1" / name
            if len(os.fsencode(path)) > SUN_PATH_MAX:
                raise RuntimeError(f"socket path too long for sockaddr_un: {path}")
        return name

    def env(self, **extra):
        return dict(os.environ, XDG_RUNTIME_DIR=str(self.runtime), **extra)

    def __enter__(self):
        return self

    def __exit__(self, kind, value, trace):
        if keep_artifacts():
            print(f"[sandbox] kept {self.root}", file=sys.stderr)
            return
        # Daemons are stopped before this runs (they are entered later, so
        # they exit first). Windows may hold a just-closed file briefly.
        for attempt in range(20):
            try:
                shutil.rmtree(self.root)
                return
            except FileNotFoundError:
                return
            except PermissionError:
                if os.name != "nt" or attempt == 19:
                    print(f"[sandbox] could not remove {self.root}", file=sys.stderr)
                    return
                time.sleep(0.05)


class Daemon:
    """One `librescope_acqd --serve` process owned by a test.

    Only this process is ever signalled or killed; its exit status is collected
    and its combined output is kept in the sandbox log for diagnostics.
    """

    def __init__(self, executable, sandbox, name, recordings=None, label=None):
        self.executable = executable
        self.sandbox = sandbox
        self.name = name
        self.recordings = Path(recordings or sandbox.recordings)
        self.log_path = sandbox.logs / f"{label or name}.log"
        self.process = None
        self.returncode = None

    def start(self):
        flags = subprocess.CREATE_NEW_PROCESS_GROUP if os.name == "nt" else 0
        with self.log_path.open("ab") as log:
            self.process = subprocess.Popen(
                [self.executable, "--serve", self.name, str(self.recordings)],
                stdout=log, stderr=log, stdin=subprocess.DEVNULL,
                env=self.sandbox.env(), creationflags=flags)
        return self

    def log(self):
        try:
            return self.log_path.read_text(encoding="utf-8", errors="replace")
        except OSError:
            return ""

    def describe(self):
        return (f"daemon {self.name} pid={self.process.pid if self.process else None} "
                f"exit={self.process.poll() if self.process else None} sandbox={self.sandbox.root}\n"
                f"--- log ---\n{self.log()}")

    def connect(self, schema, timeout=8):
        """Waits until the endpoint accepts a connection: the readiness signal."""
        end = time.monotonic() + timeout
        while True:
            try:
                return librescope_rpc.Client(schema, librescope_rpc.connect_stream(self.sandbox.runtime, self.name))
            except OSError:
                if self.process.poll() is not None:
                    raise RuntimeError("daemon exited before it was ready\n" + self.describe())
                if time.monotonic() >= end:
                    raise RuntimeError("daemon endpoint not ready in time\n" + self.describe())
                time.sleep(0.03)

    def wait(self, timeout):
        self.returncode = self.process.wait(timeout=timeout)
        return self.returncode

    def stop(self, timeout=8):
        """Graceful shutdown; forced kill of this process only on timeout."""
        if self.process is None or self.process.poll() is not None:
            return self.process.returncode if self.process else None
        self.process.send_signal(signal.CTRL_BREAK_EVENT if os.name == "nt" else signal.SIGTERM)
        try:
            return self.wait(timeout)
        except subprocess.TimeoutExpired:
            self.kill()
            raise RuntimeError("daemon ignored the shutdown request\n" + self.describe())

    def kill(self):
        if self.process and self.process.poll() is None:
            self.process.kill()
        if self.process:
            self.returncode = self.process.wait(timeout=10)
        return self.returncode

    def __enter__(self):
        return self.start()

    def __exit__(self, kind, value, trace):
        if self.process and self.process.poll() is None:
            try:
                self.stop()
            except Exception:
                self.kill()
                if kind is None:
                    raise
