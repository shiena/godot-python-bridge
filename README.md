# PythonBridge

[日本語](README.ja.md)

PythonBridge is a Windows x64 GDExtension that lets you call Python from GDScript and share NumPy arrays without copying them. Each bridge has its own variables. All bridges in the process share one CPython interpreter and imported modules.

## Build and test

Install Windows x64 CPython with development headers and libraries, `uv`, MinGW-w64, and SCons. Run the commands below in PowerShell from the repository root.

Use the Scoop-installed GodotHub (GOLEM) CLI. Skip `godothub install` if the standard build is already installed. The commands below locate the console executable using `godothub versions`.

`scons` builds the godot-cpp 10.0.0-stable submodule and the extension with `api_version=4.3` and `target=template_release` by default. It installs the extension from `bin/windows` and the CPython DLL into `demo/addons/python_bridge/bin`.

Select the target CPython executable with `python=`. The default is `python` on PATH. A virtual environment uses its base installation for headers, libraries, and the DLL. For example, Python 3.12 links against `python312.lib` and loads `python312.dll`. Switching to 3.13 requires rebuilding and matching both `PYTHONHOME` and the NumPy environment. We tested CPython 3.12 and 3.13 with Godot 4.3 stable and 4.8 stable.

```powershell
git submodule update --init --recursive
godothub install 4.3-stable
$editor = godothub --no-color versions | ForEach-Object {
    if ($_ -match '^\s*4\.3-stable\s+(.+\.exe)$') { $Matches[1] }
}
if (!$editor) { throw "Godot 4.3 stable not found" }
$godot = $editor -replace '\.exe$', '_console.exe'
uv venv --python 3.12 .venv
uv pip install --python .venv/Scripts/python.exe numpy==2.5.5
$env:PYTHONPATH = (Resolve-Path .venv/Lib/site-packages).Path
scons python=.venv/Scripts/python.exe
$env:PYTHONHOME = & .venv/Scripts/python.exe -I -c "import sys; print(sys.base_prefix)"
& $godot --headless --path demo --import
& $godot --headless --path demo --script test.gd
& $godot --headless --path demo --script threads.gd
& $godot --headless --path demo --script bench.gd
```

Look for `PASS` in the test output. The benchmark reports median times in microseconds.

**Before you start Godot**, set `PYTHONHOME` and `PYTHONPATH` in the shell you use to launch it. The add-on omits the Python standard library. An incomplete installation can terminate Godot during initialization.

To use the add-on in another project, copy `demo/addons/python_bridge`, including `bin`, into the project’s `addons` directory. Packaging for distribution is currently unsupported.

## Share a Python byte array

Run only trusted Python code. The bridge evaluates expressions, including function names. Put this example inside a GDScript function.

```gdscript
var py := PythonBridge.new()
if not py.execute("buf = bytearray(1024)") or not py.share("buf"):
    push_error(py.last_error())
    return
py.write_byte(0, 42)
print(py.evaluate("buf[0]"))
print(py.address(), " / ", py.size())
```

`evaluate()` returns a string. If it returns an empty string, check `last_error()`. While `share()` holds a `bytearray`, Python prevents resizing. `read_byte()` returns `-1` for an invalid index. `write_byte()` returns `false` for invalid arguments or a read-only buffer.

## Read a NumPy result

```gdscript
var py := PythonBridge.new()
if not py.execute("""
import numpy as np
def generate(n, scale):
    return np.arange(n, dtype=np.float32) * scale
"""):
    push_error(py.last_error())
    return
if not py.call_array("generate", [8, 0.5]):
    push_error(py.last_error())
    return
print(py.address(), " / ", py.count(), " / ", py.size())
print(py.read_number(3))
```

`call_array()` returns a Boolean and stores the result on the bridge. `call_buffer()` also stores the result and returns a `PythonBuffer`, or `null` on failure. Both accept positional arguments of type `bool`, `int`, `float`, `String`, `Array`, and `PythonBuffer`, as well as `null`. The bridge converts `Array` to a Python list and passes the original Python object for `PythonBuffer`.

Return a one-dimensional, C-contiguous array of native-endian integers, `float32`, or `float64`. Python’s `ravel()` can flatten an array, but it may copy the data. The bridge itself retains the returned buffer without copying it.

The example returns eight elements (32 bytes). `read_number(3)` returns `1.5`.

- `count()` reports elements. `size()` reports bytes. `buffer_format()` returns the Python buffer format, such as `f` for `float32`.
- `read_number()` returns a double or `NaN` for an invalid index. Large integers can lose precision.
- `buffer.copy_float32()` creates an independent `PackedFloat32Array`. Other input types produce an empty array.

**Pointer lifetime.** `share()`, `call_array()`, and `call_buffer()` replace the current buffer on success. Keep a reference to the returned `PythonBuffer` or `py.current_buffer()` while native code uses its `address()` and `size()`. The reference keeps the data valid even after the bridge is freed. Changes to the original array remain visible. Never force a resize while sharing the array.

## Run Python on worker threads

Use the bridge that defines `generate()` in the NumPy example.

```gdscript
func compute(py: PythonBridge) -> PythonBuffer:
    return py.call_buffer("generate", [100000, 0.5])
```

With `Thread`, call `thread.start(compute.bind(py))` and retrieve the result with `thread.wait_to_finish()`. With `WorkerThreadPool`, preallocate an array and give each task a separate index. Read the results after `wait_for_task_completion()`. See [the worker tests](demo/threads.gd) for both patterns.

Each bridge serializes Python calls. Calls on separate bridges can overlap when Python releases the global interpreter lock (GIL). `last_error()` and `current_buffer()` reflect the latest bridge state across all jobs.

`read_number()`, `read_byte()`, `write_byte()`, and `copy_float32()` use the GIL and a lock per buffer. Synchronize access through other views, raw pointers, and NumPy operations that release the GIL. Give each worker its own array and avoid modifying it after handoff.

## Group calls under one GIL scope

`with_gil()` runs a zero-argument `Callable` synchronously on the calling thread and returns its result. Only the outermost scope on that thread acquires and releases the GIL. Individual calls acquire it automatically.

**Avoid deadlocks.** The callback holds the bridge lock. Keep `await`, job waits, and blocking I/O outside the callback. Nested calls to another bridge fail immediately if another thread holds its lock.

```gdscript
var result: PythonBuffer = py.with_gil(func():
    var a := py.call_buffer("generate", [100000, 0.5])
    if a == null:
        return null
    return py.call_buffer("np.sin", [a])
)
```

`np.sin()` creates a new output array. NumPy can release the GIL inside the callback, so the scope alone cannot protect shared data. An invalid `Callable` returns `null`. Check each method’s return value and `last_error()` for Python exceptions.
