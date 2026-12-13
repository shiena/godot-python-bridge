import configparser
import os
import re
import platform
import sys
from pathlib import Path
import subprocess

if not Path("godot-cpp/SConstruct").is_file():
    Exit("Run git submodule update --init --recursive first.")

# SCons probes this variable when detecting Windows toolchains.
if os.name == "nt":
    os.environ.setdefault("PROCESSOR_ARCHITECTURE", "AMD64")
libname = "python_bridge"
projectdir = "demo"
local_env = Environment(tools=["default"], PLATFORM="")
customs = [File("custom.py").abspath]
opts = Variables(customs, ARGUMENTS)
opts.Add("python", "CPython build executable (native headers)", "python" if os.name == "nt" else "python3")
opts.Update(local_env)
Help(opts.GenerateHelpText(local_env))
python = local_env["python"]
ARGUMENTS.pop("python", None)

probe = """
import sys, sysconfig
if sys.implementation.name != 'cpython' or sys.maxsize <= 2**32:
    sys.exit('Expected 64-bit CPython')
if not (3, 11) <= sys.version_info[:2] < (4, 0):
    sys.exit('Expected CPython 3.11 or later in the 3.x series')
if sysconfig.get_config_var('Py_GIL_DISABLED') or hasattr(sys, 'gettotalrefcount'):
    sys.exit('Use a standard release build of CPython')
print(sysconfig.get_path('include'))
"""
try:
    prefix = subprocess.check_output([python, "-I", "-c", probe], text=True).strip()
except (OSError, subprocess.CalledProcessError) as error:
    Exit(f"Cannot query CPython: {error}")

root = Path(prefix)
if not (root / "Python.h").is_file():
    Exit(f"Missing CPython headers under {root}")
print(f"PythonBridge: Stable ABI 3.11, headers from {root}")

host = {"win32": "windows", "linux": "linux"}.get(sys.platform)
arch = {"amd64": "x86_64", "x86_64": "x86_64", "aarch64": "arm64"}.get(platform.machine().lower())
if (host, arch) not in {("windows", "x86_64"), ("linux", "x86_64"), ("linux", "arm64")}:
    Exit("Supported hosts: Windows x86_64, Linux x86_64 and Linux ARM64")
if ARGUMENTS.setdefault("platform", host) != host or ARGUMENTS.setdefault("arch", arch) != arch:
    Exit("Build on the target platform with native Python headers")
if host == "windows":
    ARGUMENTS.setdefault("use_mingw", "yes")
ARGUMENTS.setdefault("target", "template_release")
ARGUMENTS.setdefault("api_version", "4.3")
ARGUMENTS.setdefault("build_profile", File("build_profile.json").abspath)
env = local_env.Clone()
env = SConscript("godot-cpp/SConstruct", {"env": env, "customs": customs})
env.Append(CPPDEFINES=[("Py_LIMITED_API", "0x030B0000")],
           CPPPATH=["src/", str(root)])
metadata = configparser.ConfigParser()
metadata.read("demo/addons/python_bridge/plugin.cfg", encoding="utf-8")
version = os.getenv("PYTHON_BRIDGE_RELEASE_TAG", "").lstrip("v") or metadata["plugin"]["version"].strip('"')
if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version):
    Exit("Invalid PythonBridge version")
env.Append(CPPDEFINES=[("PYTHON_BRIDGE_VERSION", version)])
sources = Glob("src/*.cpp")
if host == "linux":
    env.Append(LIBS=["dl"])
# The same library serves the editor and exported games.
sources += env.GodotCPPDocData("bin/gen/doc_data.gen.cpp", source=Glob("doc_classes/*.xml"))

suffix = env["suffix"].replace(".dev", "").replace(".universal", "")
filename = env.subst("$SHLIBPREFIX") + libname + suffix + env.subst("$SHLIBSUFFIX")
library = env.SharedLibrary("bin/{}/{}".format(env["platform"], filename), source=sources)

# Keep the path in the .gdextension manifest independent of the build target.
out = f"{projectdir}/addons/{libname}/bin"
binary = f"{libname}.dll" if host == "windows" else f"lib{libname}.{arch}.so"
bridge = env.InstallAs(f"{out}/{binary}", library[0])
Default(library, bridge)
