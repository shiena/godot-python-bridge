import os
from pathlib import Path
import subprocess

if not Path("godot-cpp/SConstruct").is_file():
    Exit("Run git submodule update --init --recursive first.")

# SCons probes this variable when detecting Windows toolchains.
os.environ.setdefault("PROCESSOR_ARCHITECTURE", "AMD64")
libname = "python_bridge"
projectdir = "demo"
local_env = Environment(tools=["default"], PLATFORM="")
customs = [File("custom.py").abspath]
opts = Variables(customs, ARGUMENTS)
opts.Add("python", "CPython build executable (Windows x64)", "python")
opts.Update(local_env)
Help(opts.GenerateHelpText(local_env))
python = local_env["python"]
ARGUMENTS.pop("python", None)

probe = """
import sys, sysconfig
if sys.implementation.name != 'cpython' or sysconfig.get_platform() != 'win-amd64':
    sys.exit('Expected Windows x64 CPython')
if not (3, 11) <= sys.version_info[:2] < (4, 0):
    sys.exit('Expected CPython 3.11 or later in the 3.x series')
if sysconfig.get_config_var('Py_GIL_DISABLED') or hasattr(sys, 'gettotalrefcount'):
    sys.exit('Use a standard release build of CPython')
print(sys.base_prefix)
"""
try:
    prefix = subprocess.check_output([python, "-I", "-c", probe], text=True).strip()
except (OSError, subprocess.CalledProcessError) as error:
    Exit(f"Cannot query CPython: {error}")

root = Path(prefix)
if not (root / "include" / "Python.h").is_file():
    Exit(f"Missing CPython headers under {root}")
print(f"PythonBridge: Stable ABI 3.11, headers from {root}")

ARGUMENTS.setdefault("platform", "windows")
ARGUMENTS.setdefault("arch", "x86_64")
ARGUMENTS.setdefault("use_mingw", "yes")
ARGUMENTS.setdefault("target", "template_release")
ARGUMENTS.setdefault("api_version", "4.3")
ARGUMENTS.setdefault("build_profile", File("build_profile.json").abspath)
env = local_env.Clone()
env = SConscript("godot-cpp/SConstruct", {"env": env, "customs": customs})
env.Append(CPPDEFINES=[("Py_LIMITED_API", "0x030B0000")],
           CPPPATH=["src/", str(root / "include")])
sources = Glob("src/*.cpp")
# The same DLL serves the editor and exported games.
sources += env.GodotCPPDocData("bin/gen/doc_data.gen.cpp", source=Glob("doc_classes/*.xml"))

suffix = env["suffix"].replace(".dev", "").replace(".universal", "")
filename = env.subst("$SHLIBPREFIX") + libname + suffix + env.subst("$SHLIBSUFFIX")
library = env.SharedLibrary("bin/{}/{}".format(env["platform"], filename), source=sources)

# Keep the path in the .gdextension manifest independent of the build target.
out = f"{projectdir}/addons/{libname}/bin"
bridge = env.InstallAs(f"{out}/{libname}.dll", library[0])
Default(library, bridge)
