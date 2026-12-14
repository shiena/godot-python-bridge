#!/usr/bin/env python3
"""Run an isolated PythonBridge workload with an out-of-process watchdog."""
import argparse
import ctypes
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import queue
import re
import shutil
import subprocess
import sys
import threading
import time
from datetime import datetime, timezone

ROOT = Path(__file__).resolve().parents[2]
MIB = 1024**2
GIB = 1024**3
PREFIX = b"BRIDGE_SOAK "
SUSPEND_THRESHOLD_NS = 1_000_000
DIAGNOSTIC = re.compile(rb"(?:^|\b)(?:SCRIPT ERROR:|ERROR:|Assertion failed|"
                        rb"ObjectDB instances leaked|(?:resources?|allocations?|objects?)\s+"
                        rb"(?:still in use|leaked)|\d+\s+RID(?:s| allocations?)?[^\r\n]*leaked|"
                        rb"leaked instance|Leaked RID)", re.I)


class RunClock:
    """Measure elapsed time and reject interrupted Linux runs."""

    def __init__(self):
        self.wall_s = 0.0
        self.suspend_ns = None
        self.start_ns = time.monotonic_ns()
        if sys.platform == "linux":
            if not hasattr(time, "CLOCK_BOOTTIME"):
                raise RuntimeError("Linux soak tests require CLOCK_BOOTTIME")
            self.boot_start_ns = time.clock_gettime_ns(time.CLOCK_BOOTTIME)
            self.suspend_ns = 0

    def check(self):
        if self.suspend_ns is None:
            self.wall_s = (time.monotonic_ns() - self.start_ns) / 1e9
            return
        # Bracket the boottime interval with monotonic reads. Scheduling delays
        # between reads can only reduce the estimated suspension, not inflate it.
        elapsed = time.clock_gettime_ns(time.CLOCK_BOOTTIME) - self.boot_start_ns
        active = time.monotonic_ns() - self.start_ns
        self.wall_s = elapsed / 1e9
        self.suspend_ns = max(self.suspend_ns, elapsed - active)
        if self.suspend_ns >= SUSPEND_THRESHOLD_NS:
            raise RuntimeError("system_suspend")


class Rotating:
    def __init__(self, path, limit, keep):
        self.path, self.limit, self.keep = path, limit, keep
        self.stream = path.open("xb")
        self.size = 0

    def write(self, data):
        if len(data) > self.limit:
            raise ValueError("record exceeds log quota")
        if self.size + len(data) > self.limit:
            self.stream.close()
            for index in range(self.keep - 1, 0, -1):
                src = self.path.with_name(f"{self.path.name}.{index}")
                if src.exists():
                    src.replace(self.path.with_name(f"{self.path.name}.{index + 1}"))
            self.path.replace(self.path.with_name(f"{self.path.name}.1"))
            self.stream = self.path.open("xb")
            self.size = 0
        self.stream.write(data)
        self.stream.flush()
        self.size += len(data)

    def close(self):
        self.stream.close()


def rss(pid):
    if sys.platform == "linux":
        for line in Path(f"/proc/{pid}/status").read_text().splitlines():
            if line.startswith("VmRSS:"):
                return int(line.split()[1]) * 1024
        raise OSError("VmRSS is missing")
    if sys.platform == "win32":
        from ctypes import wintypes

        class Counters(ctypes.Structure):
            _fields_ = [("cb", wintypes.DWORD), ("faults", wintypes.DWORD)] + [
                (key, ctypes.c_size_t) for key in (
                    "peak_ws", "ws", "peak_paged", "paged", "peak_nonpaged",
                    "nonpaged", "pagefile", "peak_pagefile"
                )
            ]

        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        psapi = ctypes.WinDLL("psapi", use_last_error=True)
        kernel.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
        kernel.OpenProcess.restype = wintypes.HANDLE
        kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        psapi.GetProcessMemoryInfo.argtypes = [
            wintypes.HANDLE, ctypes.POINTER(Counters), wintypes.DWORD
        ]
        psapi.GetProcessMemoryInfo.restype = wintypes.BOOL
        handle = kernel.OpenProcess(0x0400 | 0x0010, False, pid)
        if not handle:
            raise ctypes.WinError(ctypes.get_last_error())
        try:
            c = Counters()
            c.cb = ctypes.sizeof(c)
            if not psapi.GetProcessMemoryInfo(handle, ctypes.byref(c), c.cb):
                raise ctypes.WinError(ctypes.get_last_error())
            return c.ws
        finally:
            kernel.CloseHandle(handle)
    raise OSError(f"RSS unsupported on {sys.platform}")


def read_output(stream, inbox):
    try:
        for line in iter(lambda: stream.readline(65537), b""):
            inbox.put(line)
    finally:
        inbox.put(None)


def python_environment(executable):
    env = os.environ.copy()
    for key in list(env):
        if key.startswith("PYTHON"):
            env.pop(key)
    probe = """import json, pathlib, sys, sysconfig, numpy
root = pathlib.Path(sys.base_prefix)
library = (root / f'python{sys.version_info.major}{sys.version_info.minor}.dll'
           if sys.platform == 'win32' else
           root / 'lib' / sysconfig.get_config_var('INSTSONAME'))
if not library.is_file() and sys.platform != 'win32':
    library = pathlib.Path(sysconfig.get_config_var('LIBDIR')) / sysconfig.get_config_var('INSTSONAME')
print(json.dumps({'version': sys.version.split()[0], 'numpy': numpy.__version__,
                  'home': str(root), 'library': str(library.resolve(strict=True)),
                  'packages': str(pathlib.Path(numpy.__file__).resolve().parents[1])}))
"""
    info = json.loads(subprocess.check_output(
        [str(executable), "-I", "-B", "-c", probe], env=env, timeout=30, text=True
    ))
    env.update(PYTHONHOME=info["home"], PYTHONNET_PYDLL=info["library"],
               PYTHONBRIDGE_PATH=info["packages"], PYTHONDONTWRITEBYTECODE="1",
               OPENBLAS_NUM_THREADS="1")
    return env, info


def git_info():
    def git(*args):
        return subprocess.check_output(["git", "-C", str(ROOT), *args], timeout=10).strip()

    return {
        "base_commit": git("rev-parse", "HEAD").decode(),
        "worktree_status": git("status", "--short", "--untracked-files=all").decode(),
        "test_sha256": {p: hashlib.sha256((ROOT / p).read_bytes()).hexdigest()
                        for p in ("demo/soak.gd", "demo/soak.tscn", "tests/soak/run.py", "tests/soak/prepare.py")},
    }


def minimum_free_gib():
    # Keep space for Windows updates on persistent machines.
    if sys.platform == "win32" and os.getenv("RUNNER_ENVIRONMENT") != "github-hosted":
        return 30
    return 2


def args():
    ap = argparse.ArgumentParser(description=__doc__)
    exe = ap.add_mutually_exclusive_group(required=True)
    exe.add_argument("--godot", type=Path, help="Godot executable (not the Windows console wrapper)")
    exe.add_argument("--exported", type=Path, help="Exported release executable")
    ap.add_argument("--project", type=Path, help="Disposable project made by prepare.py")
    ap.add_argument("--python", type=Path, required=True, help="External Python with NumPy")
    ap.add_argument("--out", type=Path, required=True, help="New, previously unused directory")
    ap.add_argument("--seconds", type=int, default=0)
    ap.add_argument("--iterations", type=int, default=100000)
    ap.add_argument("--size", type=int, default=1024)
    ap.add_argument("--seed", type=int, default=6420)
    ap.add_argument("--batch", type=int, default=256)
    ap.add_argument("--sample-ms", type=int, default=5000)
    ap.add_argument("--warmup-ms", type=int, default=5000)
    ap.add_argument("--watchdog", type=float, default=45.0, help="Seconds without a protocol heartbeat")
    ap.add_argument("--startup-timeout", type=float, default=90.0)
    ap.add_argument("--shutdown-timeout", type=float, default=20.0)
    ap.add_argument("--min-free-gib", type=int, default=minimum_free_gib())
    ap.add_argument("--log-mib", type=int, default=8, help="Per-file rotation size in MiB")
    ap.add_argument("--backups", type=int, default=2, help="Number of older files per stream")
    ap.add_argument("--fault", choices=("mismatch", "stall"))
    a = ap.parse_args()
    if a.godot and not a.project:
        ap.error("--godot requires a disposable --project from prepare.py")
    if not math.isfinite(a.watchdog) or not 0 < a.watchdog <= 600:
        ap.error("watchdog must be finite and no more than 600 seconds")
    if (not (1 <= a.log_mib <= 16 and 1 <= a.backups <= 4)
        or a.min_free_gib < minimum_free_gib()
        or not (1 <= a.iterations and 0 <= a.seconds <= 172800 and 1 <= a.size <= 1048576)
        or not (1 <= a.batch <= 4096 and 250 <= a.sample_ms <= 60000 and 0 <= a.warmup_ms <= 600000)
        or a.watchdog <= a.sample_ms / 1000 + 0.5
        or not (0 < a.startup_timeout <= 300 and 0 < a.shutdown_timeout <= 300)):
        ap.error("invalid test or quota parameters; watchdog must exceed sample interval")
    return a


def execute(a):
    a.out = a.out.resolve()
    a.out.mkdir(parents=False, exist_ok=False)
    roles = {"logs": a.out, "Godot": (a.godot or a.exported).resolve().parent,
             "Python": a.python.absolute().parent,
             "temp": Path(os.environ.get("TEMP", "/tmp" if sys.platform == "linux" else str(a.out)))}
    if a.project:
        roles["project"] = a.project.resolve()
    if os.name == "nt" and os.getenv("SystemDrive"):
        roles["Windows update volume"] = Path(os.environ["SystemDrive"] + "\\")
    limit = a.log_mib * MIB
    quota = 2 * (a.backups + 1) * limit + MIB
    floor = int(a.min_free_gib * GIB)

    def free_space():
        free = {name: shutil.disk_usage(path).free for name, path in roles.items()}
        if min(free.values()) < floor + quota:
            raise RuntimeError(f"disk floor reached: free bytes by role {free}")
        return free

    before = free_space()
    # Resolving a venv symlink would run the base interpreter without its packages.
    env, py = python_environment(a.python.absolute())
    env.update(XDG_CACHE_HOME=str(a.out / "cache"),
               XDG_CONFIG_HOME=str(a.out / "config"), XDG_DATA_HOME=str(a.out / "data"))
    cmd = [str((a.godot or a.exported).resolve(strict=True)), "--headless",
           "--max-fps", "120"]
    if a.godot:
        cmd += ["--path", str(a.project.resolve()), "res://soak.tscn"]
    cmd += ["--"] + [f"--{name}={getattr(a, name)}" for name in (
        "seconds", "iterations", "size", "seed", "batch", "sample_ms", "warmup_ms"
    )]
    if a.fault:
        cmd.append(f"--fault={a.fault}")
    meta = git_info()
    if a.godot:
        for name in ("soak.gd", "soak.tscn"):
            staged = a.project / name
            if hashlib.sha256(staged.read_bytes()).hexdigest() != meta["test_sha256"]["demo/" + name]:
                raise RuntimeError(f"staged {name} differs from source; prepare a fresh project")
        config = (a.project / "project.godot").read_text(encoding="utf-8")
        if "file_logging/enable_file_logging.pc=false" not in config:
            raise RuntimeError("the staged project must disable Godot file logging")
    with Path(cmd[0]).open("rb") as binary:
        executable_sha256 = hashlib.file_digest(binary, "sha256").hexdigest()
    (a.out / "run.json").write_text(json.dumps({
        **meta, "command": cmd, "started_utc": datetime.now(timezone.utc).isoformat(),
        "external_python": py, "system": platform.platform(), "arch": platform.machine(),
        "executable_sha256": executable_sha256,
        "log_budget_bytes": quota, "min_free_bytes": floor, "preflight_free_bytes": before,
    }, indent=2), encoding="utf-8")
    clock = RunClock()
    stdout = Rotating(a.out / "godot.log", limit, a.backups)
    metrics = Rotating(a.out / "metrics.jsonl", limit, a.backups)
    proc = None
    result = None
    engine_start = None
    last_record = None
    reason = None
    engine_diagnostics = 0
    work_samples = 0
    rss_count = 0
    rss_min = rss_max = rss_first = rss_last = None
    # Regression is a signal for investigation, not a leak verdict.
    sum_t = sum_rss = sum_t2 = sum_tr = 0.0
    next_disk_check = time.monotonic()
    free = before
    try:
        proc = subprocess.Popen(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                cwd=a.out, stdin=subprocess.DEVNULL)
        inbox = queue.Queue(maxsize=1024)
        threading.Thread(target=read_output, args=(proc.stdout, inbox), daemon=True).start()
        heartbeat = time.monotonic()
        while True:
            clock.check()
            now = time.monotonic()
            if now >= next_disk_check:
                free = free_space()
                next_disk_check = now + 1
            timeout = a.shutdown_timeout if result else (a.watchdog if engine_start else a.startup_timeout)
            if now - heartbeat > timeout:
                if result:
                    reason = reason or "shutdown_timeout"
                else:
                    reason = reason or "watchdog_timeout"
                break
            try:
                line = inbox.get(timeout=0.1)
            except queue.Empty:
                continue
            if line is None:
                break
            stdout.write(line)
            if len(line) >= 65537:
                reason = reason or "oversized_output_record"
            if DIAGNOSTIC.search(line):
                engine_diagnostics += 1
                reason = reason or "Godot diagnostics"
            if not line.startswith(PREFIX):
                continue
            record = json.loads(line[len(PREFIX):])
            event = record["event"]
            if result or event not in {"start", "sample", "pass", "fail"}:
                reason = reason or "invalid heartbeat protocol"
                continue
            heartbeat = time.monotonic()
            if event == "start":
                if engine_start:
                    reason = reason or "duplicate start"
                engine_start = record
                if a.exported and (record["debug_build"] or record["editor"]):
                    reason = reason or "expected exported release template, not editor/debug"
                runtime = record["python_runtime"]
                if (record["pid"] != proc.pid or record["python"] != py["version"]
                    or record["numpy"] != py["numpy"]
                    or Path(runtime["python_library"]).resolve() != Path(py["library"]).resolve()
                    or not Path(record["numpy_file"]).resolve().is_relative_to(Path(py["packages"]).resolve())):
                    reason = reason or "external Python, NumPy, or process identity mismatch"
            if event in {"sample", "pass"}:
                if (not engine_start or
                    (last_record and (record["elapsed_s"] < last_record["elapsed_s"]
                     or record["iterations"] < last_record["iterations"]))):
                    reason = reason or "nonmonotonic or uninitialized sample"
                last_record = record
                try:
                    record["rss_bytes"] = rss(proc.pid)
                except (OSError, ProcessLookupError):
                    record["rss_bytes"] = None
                    if event == "sample" and proc.poll() is None:
                        reason = reason or "cannot read process RSS"
                value = record["rss_bytes"]
                if event == "sample":
                    work_samples += 1
                    if value is not None and record["after_warmup"]:
                        elapsed = float(record["elapsed_s"])
                        rss_count += 1
                        rss_first = value if rss_first is None else rss_first
                        rss_last = value
                        rss_min = value if rss_min is None else min(rss_min, value)
                        rss_max = value if rss_max is None else max(rss_max, value)
                        sum_t += elapsed
                        sum_rss += value
                        sum_t2 += elapsed * elapsed
                        sum_tr += elapsed * value
                if (record["errors"] or record["unintended_notification_missing"]
                        or record["expected_notifications"] != record["received_notifications"]):
                    reason = reason or "workload errors or notification loss"
            if event in {"pass", "fail"}:
                result = record
                if event == "fail":
                    reason = reason or "check failed: " + record["check"]
            record["free_bytes_by_role"] = free
            metrics.write((json.dumps(record) + "\n").encode())
        if reason and proc.poll() is None:
            proc.kill()
        try:
            exit_code = proc.wait(timeout=a.shutdown_timeout)
        except subprocess.TimeoutExpired:
            proc.kill()
            exit_code = proc.wait(timeout=10)
            reason = reason or "shutdown_timeout"
        # A suspend can occur after the last heartbeat, during EOF or wait().
        clock.check()
    except (OSError, RuntimeError, ValueError, KeyError) as exc:
        reason = reason or str(exc)
        if proc and proc.poll() is None:
            proc.kill()
        exit_code = proc.wait(timeout=10) if proc else None
    finally:
        stdout.close()
        metrics.close()
    if not reason and (exit_code != 0 or not result or result["event"] != "pass"):
        reason = "missing PASS or nonzero exit"
    if not reason and (result["iterations"] < a.iterations or result["elapsed_s"] < a.seconds
                       or not work_samples or not result["job_cycles"] or not result["queue_cycles"]
                       or (result["iterations"] >= 1024 and not result["packed_exchanges"])):
        reason = "coverage or duration below minimum"
    denom = rss_count * sum_t2 - sum_t**2
    summary = {"status": "FAIL" if reason else "PASS", "reason": reason,
               "exit_code": exit_code, "wall_s": round(clock.wall_s, 3),
               "suspend_ms": clock.suspend_ns / 1e6 if clock.suspend_ns is not None else None,
               "sample_records": work_samples, "godot_diagnostics": engine_diagnostics,
               "engine": engine_start, "result": result, "free_bytes_by_role": free,
               "rss_post_warmup": {"count": rss_count, "first_bytes": rss_first,
                   "last_bytes": rss_last, "min_bytes": rss_min, "max_bytes": rss_max,
                   "ols_bytes_per_hour": 3600 * (rss_count * sum_tr - sum_t * sum_rss) / denom
                   if rss_count >= 3 and denom > 0 else None}}
    (a.out / "summary.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
    print(json.dumps(summary))
    return 1 if reason else 0


if __name__ == "__main__":
    try:
        raise SystemExit(execute(args()))
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as exc:
        print(f"Preflight failed: {exc}", file=sys.stderr)
        raise SystemExit(2)
