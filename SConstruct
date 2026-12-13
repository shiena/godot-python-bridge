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
opts.Add("python", "Target CPython executable (Windows x64)", "python")
opts.Update(local_env)
Help(opts.GenerateHelpText(local_env))
python = local_env["python"]
ARGUMENTS.pop("python", None)

probe = """
import sys, sysconfig
if sys.implementation.name != 'cpython' or sysconfig.get_platform() != 'win-amd64':
    sys.exit('Expected Windows x64 CPython')
if sysconfig.get_config_var('Py_GIL_DISABLED') or hasattr(sys, 'gettotalrefcount'):
    sys.exit('Use a standard release build of CPython')
print(sys.base_prefix)
print('python%d%d' % sys.version_info[:2])
"""
try:
    prefix, abi = subprocess.check_output([python, "-I", "-c", probe], text=True).splitlines()
except (OSError, subprocess.CalledProcessError) as error:
    Exit(f"Cannot query CPython: {error}")

root = Path(prefix)
lib = root / "libs" / (abi + ".lib")
dll = root / (abi + ".dll")
for path in (root / "include" / "Python.h", lib, dll):
    if not path.is_file():
        Exit(f"Missing CPython development file: {path}")
print(f"PythonBridge: {abi} from {root}")

ARGUMENTS.setdefault("platform", "windows")
ARGUMENTS.setdefault("arch", "x86_64")
ARGUMENTS.setdefault("use_mingw", "yes")
ARGUMENTS.setdefault("target", "template_release")
ARGUMENTS.setdefault("api_version", "4.3")
ARGUMENTS.setdefault("build_profile", File("build_profile.json").abspath)
env = local_env.Clone()
env = SConscript("godot-cpp/SConstruct", {"env": env, "customs": customs})
env.Append(CPPPATH=["src/", str(root / "include")], LIBS=[File(str(lib))])
sources = Glob("src/*.cpp")

suffix = env["suffix"].replace(".dev", "").replace(".universal", "")
filename = env.subst("$SHLIBPREFIX") + libname + suffix + env.subst("$SHLIBSUFFIX")
library = env.SharedLibrary("bin/{}/{}".format(env["platform"], filename), source=sources)

# Keep the path in the .gdextension manifest independent of the build target.
out = f"{projectdir}/addons/{libname}/bin"
bridge = env.InstallAs(f"{out}/{libname}.dll", library[0])
runtime = env.Install(out, File(str(dll)))
Default(library, bridge, runtime)
