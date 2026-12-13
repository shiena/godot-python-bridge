# PythonBridge

[日本語](README.ja.md)

PythonBridge is a Windows x64 GDExtension that lets you call Python from GDScript and share NumPy arrays without copying them. Each bridge has its own variables. All bridges in the process share one CPython interpreter and imported modules.

## Install PythonBridge

Use Windows x64, Godot 4.3 or later, and a standard 64-bit CPython 3.x build with the GIL enabled (3.11 or later). The examples use Python 3.12. NumPy is optional.

1. Locate `demo/addons/python_bridge/bin/python_bridge.dll`. If you have a source checkout, [build the extension](#build-the-extension) first.
2. Copy the entire `demo/addons/python_bridge` folder into your Godot project's `addons` folder.
3. Open the project in Godot. Check that `res://addons/python_bridge/python_bridge.gdextension` and `res://addons/python_bridge/bin/python_bridge.dll` are present.

## Call your first Python function

PythonBridge loads Python inside Godot. Use a trusted Python installation with its standard library. An incomplete installation can stop Godot during initialization.

Run this command in PowerShell to find the Python DLL for your current interpreter.

```powershell
python -I -c "import sys, pathlib; print(pathlib.Path(sys.base_prefix) / ('python%d%d.dll' % sys.version_info[:2]))"
```

Attach this script to a **Node** in a scene. Replace `C:/Python312/python312.dll` with the path you found. Use forward slashes in GDScript.

```gdscript
extends Node

func _ready() -> void:
    OS.set_environment("PYTHONNET_PYDLL", "C:/Python312/python312.dll")
    var py := PythonBridge.new()
    if not py.last_error().is_empty():
        push_error(py.last_error())
        return

    var math_module := py.import_module("math")
    if math_module == null:
        push_error(py.last_traceback())
        return
    var sqrt := math_module.get_attr("sqrt")
    if sqrt == null:
        push_error(py.last_traceback())
        return
    var result := sqrt.invoke([81])
    if result == null:
        push_error(py.last_traceback())
        return
    print(result.as_float())
```

Run the scene. The **Output** panel shows `9` or `9.0`, the result of Python's `math.sqrt(81)`.

## Choose a Python environment

Set the variables in the launching shell or with `OS.set_environment()` before the first `PythonBridge.new()`. Restart the Godot process to switch interpreters. You can reuse the same extension DLL.

| Variable | Purpose |
|---|---|
| `PYTHONNET_PYDLL` | Absolute path to the Python DLL. Takes priority over `PYTHONHOME`. |
| `PYTHONHOME` | Base Python installation. The bridge looks for `python3.dll` here if no DLL path is set. |
| `PYTHONBRIDGE_PATH` | Extra module directories, separated by semicolons. The bridge adds missing entries to the start of `sys.path` after initialization. |
| `PYTHONPATH` | Python's own module search path. A Windows `._pth` file can disable it. |

If neither DLL setting is present, the bridge looks for `python3.dll` beside `python_bridge.dll`.

- **Virtual environment:** Use the base interpreter's DLL. Add the virtual environment's `Lib/site-packages` directory to `PYTHONBRIDGE_PATH`.
- **Windows embeddable package:** Extract the complete package into a directory of your choice. Point `PYTHONNET_PYDLL` to its versioned DLL. Keep the standard library ZIP and `._pth` file together with the DLL. You can use `PYTHONBRIDGE_PATH` without editing `._pth`. Keep the runtime and external modules outside the Godot PCK.

## Import your own Python module

Save this function in `res://python/numbers_demo.py`.

```python
def scale(options):
    return [x * options.factor for x in options.values]
```

In the first example, keep the DLL setting and replace the rest of `_ready()` with this code. Indent it one level. The remaining snippets also go inside a function unless they define one.

```gdscript
OS.set_environment("PYTHONBRIDGE_PATH", ProjectSettings.globalize_path("res://python"))
var py := PythonBridge.new()
var tools := py.import_module("numbers_demo")
if tools == null:
    push_error(py.last_traceback())
    return
var options := py.create_scope({"values": [2, 4, 6], "factor": 3})
var result := tools.get_attr("scale").invoke([options])
if result == null:
    push_error(py.last_traceback())
    return
print(result.as_array()) # [6, 12, 18]
print(result.get_item(1).as_int()) # 12
```

## Work with Python values

| Goal | Method |
|---|---|
| Run statements in the bridge's namespace | `execute(code)` returns a Boolean |
| Get the text of an expression | `evaluate(expression)` returns a string |
| Keep a Python value for later use | `evaluate_object(expression)` returns a `PythonObject` |
| Call a function in the bridge's namespace | `call_object("len", [[1, 2]])` |
| Call a function from an imported module | `module.get_attr("function_name").invoke([arg])` |

Only evaluate trusted code. Function names passed to `call_object()`, `call_array()`, and `call_buffer()` are Python expressions. Pass user data as arguments.

A failed object lookup or call returns Godot `null`. A successful call returning Python `None` gives you a `PythonObject` whose `is_none()` returns true.

- `create_scope(dict)` constructs a `types.SimpleNamespace`. Pass it as `fn.invoke([args])` when Python expects attributes like `args.value`. Read and write them with `get_attr()` and `set_attr()`. A directly supplied `Dictionary` becomes a Python dict.
- `get_item(key)` accepts indices and dictionary keys. Inspect `type_name()` or convert values with `as_int()`, `as_float()`, `as_bool()` and `as_string()`. Use `as_array()` for nested lists and tuples of numbers, booleans, strings and None. Failed conversions return a default value, so check `py.last_error()` immediately.
- `as_buffer()` also retains multidimensional C-contiguous numeric arrays without copying. Inspect `ndim()` and `shape()`. Indices for `read_number()` are flat. Use `copy_bytes()` for an independent `PackedByteArray`.
- `invoke_captured(args)` returns a dictionary containing `result`, `stdout` and `stderr`. Setup failure returns an empty dictionary. A Python exception leaves `result` null. Read `last_traceback()` before the next operation. Python streams are shared across threads, so concurrent output can appear in the same capture.
- A `PythonObject` retains its originating bridge and uses its lock. Keep the receiver alive until completion when passing a method to `Thread.start()`. See [object tests](demo/objects.gd).

## Call functions in both directions

Pass keyword arguments in the final dictionary. Iterating a Python iterable in GDScript yields a `PythonObject` for each element.

```gdscript
var py := PythonBridge.new()
var values := py.call_object("sorted", [[1, 3, 2]], {"reverse": true})
for item in values:
    print(item.as_int())

py.set_var("double_it", func(x): return x * 2)
print(py.evaluate("double_it(21)"))
var triple := py.evaluate_object("lambda x: x * 3").as_callable()
print(triple.call(7))
```

Pass and use Godot objects and signals on the main thread. After `py.set_var("node", node)`, Python can use `node.get("name")`, `node.set("name", "NewName")` and `node.call("get_child_count")`. The Python proxy does not keep the object alive.

Signals support `event.connect(fn)`, `event.emit(value)` and `event.disconnect(fn)`. Disconnect with the same function when finished to release the function and bridge. See the [interop tests](demo/interop.gd).

Use `to_variant()` to convert Python lists and dictionaries recursively. After a failure, save `py.last_exception()` before the next operation to inspect the exception type, message and traceback later.

Python receives a read-only, zero-copy `memoryview` for `PackedByteArray`, `PackedFloat32Array`, `PackedFloat64Array` and `PackedVector3Array`. Vector components appear in a flat sequence. Later writes in Godot leave existing views unchanged.

## Share a Python byte array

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

Install NumPy in the selected Python environment. For a virtual environment, set `PYTHONBRIDGE_PATH` before creating the first bridge.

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

`call_array()` returns a Boolean and stores the result on the bridge. `call_buffer()` also stores the result and returns a `PythonBuffer`, or `null` on failure. Both accept positional arguments of type `bool`, `int`, `float`, `String`, `Array`, `Dictionary`, `PythonObject`, and `PythonBuffer`, as well as `null`. The bridge converts `Array` to a Python list and passes the original Python object for `PythonBuffer`.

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

## Troubleshoot common errors

| Symptom | What to check |
|---|---|
| Godot can't find `PythonBridge` | Check the add-on folder and DLL location. Reopen the project after building. |
| `Cannot load` | Check the absolute DLL path and confirm that Godot and Python both use Windows x64. |
| `ModuleNotFoundError` | Check `py.evaluate("__import__('sys').path")`. Add the directory containing your module to `PYTHONBRIDGE_PATH` before initialization. |
| A call returns `null` | Read `py.last_traceback()` immediately. The next call can clear the error. |

## Build the extension

Install Git, MinGW-w64 (C++ compiler), SCons (build tool), and CPython with development headers. Run these commands in PowerShell from the repository root.

```powershell
git submodule update --init --recursive
scons
```

SCons builds godot-cpp 10.0.0-stable and the extension with `api_version=4.3` and `target=template_release`. It installs `python_bridge.dll` in `demo/addons/python_bridge/bin`. The build uses the CPython 3.11 Limited API. To select the headers, pass `scons python=C:/Python312/python.exe`. This setting only affects the build.

## Run the tests

Use `uv` to prepare NumPy for the tests. Set the Godot console executable path to match your installation. Run the commands in a fresh PowerShell session from the repository root.

```powershell
$godot = "C:/Godot/Godot_v4.3-stable_win64_console.exe"
uv venv --python 3.12 .venv
uv pip install --python .venv/Scripts/python.exe numpy==2.3.5
$env:PYTHONPATH = (Resolve-Path .venv/Lib/site-packages).Path
$env:PYTHONHOME = & .venv/Scripts/python.exe -I -c "import sys; print(sys.base_prefix)"
& $godot --headless --path demo --import
& $godot --headless --path demo --script test.gd
& $godot --headless --path demo --script objects.gd
& $godot --headless --path demo --script interop.gd
& $godot --headless --path demo --script threads.gd
& $godot --headless --path demo --script bench.gd
```

Check for `PASS` in the test output. The benchmark reports median times in microseconds.

### Test multiple Python versions with GodotHub

Use the Scoop installation of the GodotHub CLI. Skip the install command for any version you already have. The script compares the bridge SHA-256 before each test and uses NumPy 2.3.5 with CPython 3.11, 3.12 and 3.13. For the optional embedded run, supply the extracted directories.

```powershell
godothub install 4.3-stable
godothub install 4.8-stable
./test_abi.ps1
./test_abi.ps1 -Embedded @{'3.11'='bin/embedded-3.11.9'; '3.12'='bin/embedded-3.12.10'; '3.13'='bin/embedded-3.13.9'}
```
