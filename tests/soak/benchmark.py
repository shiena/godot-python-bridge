"""Run a short benchmark with a staged editor and sample RSS externally."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time

from run import DIAGNOSTIC, MIB, ROOT, minimum_free_gib, python_environment, rss


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--godot", required=True, type=Path)
    parser.add_argument("--python", required=True, type=Path)
    parser.add_argument("--script", choices=["stream_bench", "call_bench"], default="stream_bench")
    args = parser.parse_args()
    if shutil.disk_usage(tempfile.gettempdir()).free < (minimum_free_gib() + 1) * 1024**3:
        parser.error("Insufficient space for staging")
    env, info = python_environment(args.python.absolute())
    print(f"Python {info['version']} / NumPy {info['numpy']}")
    env["PYTHONBRIDGE_PATH"] += os.pathsep + str(ROOT / "tests/soak")
    with tempfile.TemporaryDirectory() as tmp:
        stage = Path(tmp) / "project"
        subprocess.run([str(args.python.absolute()), "-B", str(ROOT / "tests/soak/prepare.py"), str(stage)],
                       check=True)
        script = args.script + ".gd"
        shutil.copyfile(ROOT / "demo" / script, stage / script)
        cmd = [str(args.godot.resolve()), "--headless", "--max-fps", "60", "--path", str(stage),
               "--script", script]
        samples = []
        deadline = time.monotonic() + 120
        with tempfile.TemporaryFile() as log, subprocess.Popen(
                cmd, env=env, stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL) as process:
            try:
                while process.poll() is None:
                    if time.monotonic() > deadline or log.tell() > 4 * MIB:
                        raise RuntimeError("Benchmark timeout or log limit exceeded")
                    try:
                        samples.append(rss(process.pid))
                    except OSError:
                        if process.poll() is None:
                            raise
                    time.sleep(0.025)
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait()
                log.seek(0)
                output = log.read(4 * MIB)
                print(output.decode(errors="replace").replace("\r\n", "\n"))
            if samples:
                print(f"Peak sampled RSS: {max(samples) / MIB:.2f} MiB")
            if process.returncode or DIAGNOSTIC.search(output) or b"PASS " not in output:
                raise SystemExit("Benchmark failed")


if __name__ == "__main__":
    main()
