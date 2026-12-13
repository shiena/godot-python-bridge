#!/usr/bin/env python3
"""Stage only Phase 6.4 code and the native library in a disposable Godot project."""
import argparse
from pathlib import Path
import platform
import shutil
import sys

root = Path(__file__).resolve().parents[2]
ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument("output", type=Path)
a = ap.parse_args()
host = (sys.platform, platform.machine().lower())
binary = {
    ("win32", "amd64"): "python_bridge.dll",
    ("linux", "x86_64"): "libpython_bridge.x86_64.so",
    ("linux", "aarch64"): "libpython_bridge.arm64.so",
}.get(host)
if binary is None:
    ap.error(f"unsupported build host: {host}")
addon = Path("addons/python_bridge")
source = root / "demo"
if not (source / addon / "bin" / binary).is_file():
    ap.error("build the native extension before staging")
out = a.output.resolve()
out.mkdir(parents=True, exist_ok=False)
(out / addon / "bin").mkdir(parents=True)
(out / ".godot").mkdir()
for path in ("soak.gd", "soak.tscn", addon / "python_bridge.gdextension", addon / "bin" / binary):
    shutil.copy2(source / path, out / path)
(out / ".godot/extension_list.cfg").write_text(
    f"res://{addon.as_posix()}/python_bridge.gdextension\n", encoding="utf-8"
)
(out / "project.godot").write_text("""config_version=5

[application]
config/name="PythonBridge Phase 6.4"
run/main_scene="res://soak.tscn"
run/flush_stdout_on_print=true

[debug]
file_logging/enable_file_logging=false
file_logging/enable_file_logging.pc=false

[rendering]
renderer/rendering_method="gl_compatibility"
""", encoding="utf-8")
platform_name = "Windows Desktop" if sys.platform == "win32" else "Linux"
arch = "arm64" if host[1] == "aarch64" else "x86_64"
(out / "export_presets.cfg").write_text(f"""[preset.0]
name="Phase64"
platform="{platform_name}"
runnable=true
export_filter="all_resources"
include_filter=""
exclude_filter=""

[preset.0.options]
binary_format/architecture="{arch}"
binary_format/embed_pck=false
""", encoding="utf-8")
print(out)
