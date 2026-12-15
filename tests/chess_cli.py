"""Keep private snapshots of the real CLI and the synthetic JSONL test host."""

import atexit
from contextlib import contextmanager
from functools import cache
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time


ROOT = Path(__file__).resolve().parents[1]


@contextmanager
def native_outputs():
    if os.name != "nt":
        yield
        return
    import msvcrt

    # build-command.ps1 holds byte zero across all MSBuild targets.
    (ROOT / "build").mkdir(exist_ok=True)
    with (ROOT / "build/native.lock").open("a+b") as gate:
        gate.seek(0)
        deadline = time.monotonic() + 900
        while True:
            try:
                msvcrt.locking(gate.fileno(), msvcrt.LK_NBLCK, 1)
                break
            except PermissionError:
                if time.monotonic() >= deadline:
                    raise TimeoutError("Still waiting for the native build to finish")
                time.sleep(0.2)
        yield


def _cli_source():
    return Path(os.environ.get("KYS_CHESS_CLI", ROOT / "x64/Debug/kys_chess_cli.exe"))


def cli_path():
    return _snapshot(_cli_source())


def protocol_path():
    source = _cli_source()
    return _snapshot(source.with_name("kys_tests" + source.suffix))


@cache
def _snapshot(source):
    scratch = ROOT / "tmp"
    scratch.mkdir(exist_ok=True)
    # Keep the executable inside the checkout for automatic content discovery.
    directory = tempfile.TemporaryDirectory(dir=scratch, prefix="chess-cli-")
    atexit.register(directory.cleanup)
    target = Path(directory.name) / source.name
    with native_outputs():
        shutil.copy(source, target)
        for dll in source.parent.glob("*.dll"):
            shutil.copy(dll, directory.name)
    return target


def run_cli(args, input_text="", cwd=None, *, executable=None):
    return subprocess.run(
        [str(executable or cli_path()), *args], input=input_text, text=True, encoding="utf-8",
        capture_output=True, cwd=cwd,
    )


def run_jsonl(requests, cwd=None, extra_args=(), *, protocol="--jsonl", executable=None):
    payload = "".join(json.dumps(request, ensure_ascii=False) + "\n" for request in requests)
    return run_cli([protocol, *extra_args], payload, cwd, executable=executable)
