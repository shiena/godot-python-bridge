# PythonBridge

[日本語](README.ja.md)

PythonBridge is a GDExtension that lets you call Python from GDScript and share NumPy arrays without copying them. Each bridge has its own variables. All bridges in the process share one CPython interpreter and imported modules.

## Install PythonBridge

Use Godot 4.3 or later, and a standard 64-bit CPython 3.x build with the GIL enabled (3.11 or later). The examples use Python 3.12. NumPy is optional.

Use the same CPU architecture for Python and Godot. The release ZIP contains all three libraries listed below. Godot selects the library for the running process.

| Platform | File in the add-on’s `bin/` directory |
|---|---|
| Windows x86_64 | `python_bridge.dll` |
| Linux x86_64 (glibc) | `libpython_bridge.x86_64.so` |
| Linux ARM64 (glibc) | `libpython_bridge.arm64.so` |

### Install from GitHub Releases

1. Open the version you want on [GitHub Releases](https://github.com/shiena/godot-python-bridge/releases).
2. Under **Assets**, download `godot-python-bridge-vX.Y.Z.zip`, where `X.Y.Z` is the version number. **Source code (zip)** omits the compiled libraries.
3. Extract only `addons/python_bridge/` to the project root (the directory containing `project.godot`). Preserve the directory structure.
4. Verify that `addons/python_bridge/python_bridge.gdextension` exists relative to the project root.
5. Open or reopen the project in Godot. Godot loads the GDExtension automatically.

To install from source, [build the extension](#build-the-extension) and copy `demo/addons/python_bridge/` into your project’s `addons/` directory.

## Call your first Python function

PythonBridge loads Python inside Godot. Use a trusted Python installation with its standard library. An incomplete installation can stop Godot during initialization.

### Windows

Run this command in PowerShell to find the Python DLL for your current interpreter.

```powershell
python -I -c "import sys, pathlib; print(pathlib.Path(sys.base_prefix) / ('python%d%d.dll' % sys.version_info[:2]))"
```

### Linux

Use a CPython installation with a shared library. Set both paths in the shell you use to launch Godot.

```bash
export PYTHONNET_PYDLL="$(python3 -I -c 'import os, sysconfig as s; print(os.path.join(s.get_config_var("LIBDIR"), s.get_config_var("INSTSONAME")))')"
export PYTHONHOME="$(python3 -I -c 'import sys; print(sys.base_prefix)')"
test -f "$PYTHONNET_PYDLL" && echo "$PYTHONNET_PYDLL"
```

If no path appears, set `PYTHONNET_PYDLL` to the absolute path of your shared library, for example `/usr/lib/x86_64-linux-gnu/libpython3.12.so.1.0` on Ubuntu 24.04 x86_64.

### GDScript

Attach this script to a **Node** in a scene. On Windows, replace `C:/Python312/python312.dll` with the path you found. Use forward slashes in GDScript.

```gdscript
extends Node

func _ready() -> void:
    if OS.get_name() == "Windows":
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

Set the variables in the launching shell or with `OS.set_environment()` before the first `PythonBridge.new()`. Restart the Godot process to switch interpreters. You can reuse the same extension binary on that platform.

| Variable | Purpose |
|---|---|
| `PYTHONNET_PYDLL` | Absolute path to the Python DLL or Linux libpython shared library. Required on Linux. |
| `PYTHONHOME` | Python prefix. Linux expects `lib/python3.X/encodings` under this directory. Windows looks for `python3.dll` here if no DLL path is set. |
| `PYTHONBRIDGE_PATH` | Extra module directories, separated by `;` on Windows or `:` on Linux. The bridge adds missing entries to the start of `sys.path` after initialization. |
| `PYTHONPATH` | Python's own module search path. A Windows `._pth` file can disable it. |

On Windows, if neither DLL setting is present, the bridge looks for `python3.dll` beside `python_bridge.dll`.

- **Virtual environment:** Use the base interpreter's shared library. Add the virtual environment's `Lib/site-packages` (Windows) or `lib/python3.X/site-packages` (Linux) directory to `PYTHONBRIDGE_PATH`.
- **Windows embeddable package:** Extract the complete package into a directory of your choice. Point `PYTHONNET_PYDLL` to its versioned DLL. Keep the standard library ZIP and `._pth` file together with the DLL. You can use `PYTHONBRIDGE_PATH` without editing `._pth`. Keep the runtime and external modules outside the Godot PCK.

### Configure Python from GDScript

Call `PythonRuntime.configure()` before creating the first bridge. Use absolute paths on disk. For a standard installation, a Conda prefix or a Windows embeddable package, use `home`. For a venv or uv environment, use `venv` instead. The bridge reads `pyvenv.cfg` and adds the environment’s site-packages after your extra paths.

```gdscript
if not PythonRuntime.configure({"venv": "C:/MyApp/.venv", "paths": ["C:/MyApp/scripts"]}):
    push_error(PythonRuntime.last_error())
    return
var py := PythonBridge.new()
```

Use `PythonRuntime.detect(path)` to inspect a directory without starting Python. Check `valid` and read `error` on failure. If detection finds multiple libraries, specify the absolute path to a versioned DLL or libpython in `library`. Explicit settings take precedence over the bridge’s environment variables. `get_config()` returns a copy. `validate()` checks the explicit paths and library header. A failed configuration leaves the last valid settings intact. Once `is_initialized()` returns true, restart the game process to switch environments.

### Check the runtime

Call `py.runtime_info()` for the bridge version, platform, CPU architecture, Python version, library, base prefix and search paths. Check `py.is_initialized()` first. If initialization failed, `runtime_info()` preserves `py.last_error()`.

Use `py.has_module("numpy")` to check whether Python can locate a module. To test the actual import, use `py.import_module("numpy")`. The `py.module_version("numpy")` method imports the module and looks up its version.

## Import your own Python module

Save this function in `res://python/numbers_demo.py`.

```python
def scale(options):
    return [x * options.factor for x in options.values]
```

In the first example, keep the runtime settings and replace the rest of `_ready()` with this code. Indent it one level. The remaining snippets also go inside a function unless they define one.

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
| Reuse a callable | Save `var fn := py.get_function("process")`, then call `fn.invoke([arg])`. |

Each bridge caches up to 16 compiled lookups for short ASCII identifiers and dotted names such as `np.sum`. Each call resolves the current binding. Set `py.cache_function_lookups = false` to clear and disable the cache. A handle from `get_function()` keeps calling the original function after rebinding.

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

### Copy arrays into Godot

Use `as_buffer()` for zero-copy access. Use `as_contiguous_buffer()` to allow a copy of a strided slice. Inspect `shape()`, `strides()` (bytes), `dtype()`, `itemsize()` and `is_readonly()`. The following examples assume `py.execute("import numpy as np")` succeeded.

```gdscript
var points := py.evaluate_object("np.arange(12, dtype='float32').reshape(4,3)").as_buffer()
print(points.read_at([-1, 2]))
var vertices := points.copy_vector3()
var pixels := py.evaluate_object("np.zeros((480,640,3), dtype='uint8')").as_buffer()
var image := pixels.to_image(Image.FORMAT_RGB8)
```

Use `copy_vector3()` for N × 3 float32 or float64 arrays. The methods `copy_float32()`, `copy_float64()`, `copy_int32()` and `copy_int64()` require matching native types. They return an empty array on a mismatch. Use `copy_int64()` to preserve integers above 2⁵³. For images, match the channel order and count to the format. An incompatible format returns null.

## Run Python on worker threads

Use the bridge that defines `generate()` in the NumPy example.

```gdscript
func compute(py: PythonBridge) -> PythonBuffer:
    return py.call_buffer("generate", [100000, 0.5])
```

With `Thread`, call `thread.start(compute.bind(py))` and retrieve the result with `thread.wait_to_finish()`. With `WorkerThreadPool`, preallocate an array and give each task a separate index. Read the results after `wait_for_task_completion()`. See [the worker tests](demo/threads.gd) for both patterns.

Each bridge serializes Python calls. Calls on separate bridges can overlap when Python releases the global interpreter lock (GIL). `last_error()` and `current_buffer()` reflect the latest bridge state across all jobs.

`read_number()`, `read_byte()`, `write_byte()`, and `copy_float32()` use the GIL and a lock per buffer. Synchronize access through other views, raw pointers, and NumPy operations that release the GIL. Give each worker its own array and avoid modifying it after handoff.

### Receive notifications from Python threads

Create a deferred callback on the main thread. Keep the bridge alive through delivery. Python can call `on_frame(array)` from any thread. The example assumes a method named `_on_frame(frame: PythonBuffer)`.

```gdscript
var post := py.deferred_callable(_on_frame, PythonBridge.QUEUE_KEEP_LATEST, 1, true)
py.set_var("on_frame", post)
```

The final argument enables Python's `copy.deepcopy` for reusable arrays. With the default `false`, keep the original data unchanged until delivery. Pass positional arguments only. Each callback has its own queue (default capacity 64). `QUEUE_ALL` raises Python's `BufferError` when full. `QUEUE_KEEP_LATEST` keeps one pending event. `QUEUE_DROP_OLDEST` replaces the oldest event when full. `QUEUE_DROP_NEWEST` returns `False` to reject a new event when full. See [notification tests](demo/deferred.gd).

### Receive Python logs

Enable logging on the main thread. Python loggers are shared by all bridges. The handler respects the Python logger’s level and filters by its own threshold. At capacity it discards the oldest pending record. Call `py.disable_logging()` to detach it. Avoid synchronous calls on a busy bridge from the signal listener.

```gdscript
py.log_received.connect(func(level, logger, message):
    print(level, " ", logger, " ", message)
)
py.enable_logging("processing", PythonBridge.LOG_INFO, 256)
py.execute("""
import logging
log = logging.getLogger("processing")
log.setLevel(logging.INFO)
log.info("Processed %d frames", 10)
""")
```

### Await a Python job

Call `call_async()` on the main thread. Jobs on one bridge run in submission order. A synchronous call on the same bridge may block the UI until the current job finishes.

```gdscript
py.execute("""
def process(values, *, job):
    total = 0
    for i, value in enumerate(values):
        if job.cancelled():
            return
        total += value
        job.progress((i + 1) / len(values))
    return total
""")
var task := py.call_async("process", [[1, 2, 3]], {}, true)
task.progress_changed.connect(func(fraction): print(fraction))
await task.completed
if task.is_cancelled():
    print("Cancelled")
elif task.is_success():
    print(task.result().as_int())
elif task.exception() != null:
    push_error(task.exception().traceback())
else:
    push_error(task.error_message())
```

Set the fourth argument to `true` to pass the `job` keyword. Progress values range from 0 to 1. Rapid updates can be combined. Use `task.cancel()` on the main thread to skip a queued call or request cooperative cancellation. Running code must check `job.cancelled()`. Cancellation discards the return value and cannot forcibly stop a native call. Wait for completion before closing the application.

Arrays and dictionaries are duplicated at submission. Keep shared Python objects and buffers unchanged until completion. Do not pass scene objects, signals or Godot callables. See [job tests](demo/jobs.gd).

### Limit waiting jobs and inspect resource usage

By default, each bridge accepts 64 waiting jobs plus one dispatched job. Set `max_pending_jobs` and `job_queue_policy` on the main thread before queuing jobs. Set `max_pending_jobs` to `0` to allow unlimited waiting jobs. Regardless of this limit, `QUEUE_KEEP_LATEST` keeps only the most recent waiting job.

```gdscript
py.max_pending_jobs = 4
py.job_queue_policy = PythonBridge.QUEUE_DROP_OLDEST
print(py.pending_job_count(), py.dropped_job_count(), py.is_busy())
print(py.memory_stats())
```

At capacity, `QUEUE_ALL` returns a failed job. `QUEUE_DROP_NEWEST` rejects the new job. The other drop policies displace waiting jobs. Dropped jobs still emit `completed` and report `is_dropped()`. Check `is_completed()` before awaiting a job that may already have finished.

`memory_stats()` samples per-bridge wrapper counts, retained buffer bytes, and queue counters. Two views of the same memory count twice. Use `clear_buffer()` to release the current view and `clear_scope()` to replace the namespace. Other handles remain valid. `collect_garbage()` runs cyclic garbage collection across the shared interpreter and can cause pauses.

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

## Generate module wrappers

Run this during development with an initialized `PythonBridge` named `py`. Only import trusted modules. Regenerate when the API changes.

```gdscript
var generator := PythonWrapperGenerator.new()
var path := generator.generate_module(py, "scanner", "res://generated")
if path.is_empty():
    push_error(generator.last_error)
```

Basic annotations and simple defaults become GDScript signatures. Pass keyword-only values in declaration order. Variadic, unavailable or unsupported signatures accept `args: Array` and `kwargs: Dictionary`. Check `py.last_error()` after a call because failures return a type default.

Use `generator.generate_config(py, "res://python_bridge.json")` with the following format. A nonempty `functions` map selects the functions to export. NumPy ndarray annotations default to `PythonBuffer`. Use `PackedVector3Array` to copy N × 3 float32 or float64 coordinates. Other shapes or types produce an empty array.

```json
{
  "module": "scanner",
  "output": "res://generated",
  "functions": {
    "connect": {"rename": "connect_device", "parameters": {"port": "int"}, "return": "bool"},
    "get_points": {"return": "PackedVector3Array"}
  }
}
```

Generated `##` comments expose module and function docstrings to Godot. The generator recognizes common Google, NumPy and Sphinx parameter sections. Set `documentation` to `false` in JSON to omit comments.

Enable PythonBridge in Project Settings → Plugins. Choose Project → Tools → Generate Python wrappers and select the JSON file. A separate Godot process runs the command below. The optional `runtime` object accepts `PythonRuntime.configure` options. Use absolute paths. Append `--check` for a read-only CI check that exits with a nonzero status on drift.

```sh
godot --headless --path . --script res://addons/python_bridge/generate.gd -- --config res://python_bridge.json
```

Set `"async": true` inside the `get_points` entry above only if it can run on a worker thread. Call the generated method on the main thread. The job returns a `PythonObject`. Apply conversions after completion.

```gdscript
var scanner := Scanner.new(py)
var job := scanner.get_points_async()
if job != null:
    await job.completed
    if job.is_success():
        var points := job.result().as_contiguous_buffer().copy_vector3()
        print(points.size())
    else:
        push_error(job.error_message())
```

### Wrap Python classes

List the Python classes you need in `classes` and generate the module using the same command. Omitting `classes` keeps function-only generation. The following example uses a Python module on the configured search path.

```json
{
  "module": "devices",
  "output": "res://generated",
  "classes": ["Sensor", "Reading"]
}
```

```python
# devices.py
from dataclasses import dataclass

@dataclass(frozen=True)
class Reading:
    count: int

class Sensor:
    def __init__(self, scale: float = 1.0):
        self._scale = scale

    @property
    def scale(self) -> float:
        return self._scale

    @scale.setter
    def scale(self, value: float):
        self._scale = value

    def measure(self) -> Reading:
        return Reading(int(10 * self.scale))
```

```gdscript
var devices := Devices.new(py)
var sensor := devices.new_sensor()
sensor.scale = 2.5
var reading: Devices.Reading = sensor.measure()
print(reading.count) # 25
```

The generated file contains nested types and `new_<class>()` factories. If the module and a class would both be called `Sensor`, the module wrapper becomes `SensorModule`. Call static and class methods such as `Sensor.create()` through `devices.sensor_create()`. Instance methods, readable properties and public dataclass fields are exposed on the instance. Getter-only properties and frozen fields reject writes.

Use direct annotations for selected classes in parameters, fields and return values. The wrapper passes the same Python object through, including for `Self`. Use `sensor.python_object()` for unwrapped access. Async generation applies to module functions only.

### Convert captured results and preserve None

Use `captured: true` for a module function. For a callable such as `functools.partial`, add a named `converters` entry and pass the existing `invoke_captured()` dictionary to `convert_<name>()`. Both paths keep the raw `result`, `stdout` and `stderr` and add `ok` and `value` to a copy. They never repeat the call. On failure check `error`, `exception` and `traceback`. A conversion failure can have a non-null raw result.

Place the following module on the Python path, generate the wrapper with the JSON configuration and run the GDScript with an initialized `py`.

```python
# measurements.py
from dataclasses import dataclass
from functools import partial
import sys
import numpy as np

@dataclass
class Frame:
    xyz: np.ndarray
    rgba: np.ndarray

def measure(mode: int) -> float | None:
    print("measuring")
    if mode < 0:
        print("bad input", file=sys.stderr)
        raise ValueError("negative mode")
    return None if mode == 1 else float(mode)

def pair(mode: int):
    a = Frame(np.zeros((1, 3), np.float32), np.array([1, 2, 3, 255], np.uint8))
    b = Frame(np.ones((1, 3), np.float32), a.rgba)
    return a, b, measure(mode)

def prepare(mode: int):
    return partial(pair, mode)
```

```json
{
  "module": "measurements",
  "output": "res://generated",
  "classes": ["Frame"],
  "fields": {"Frame": {"xyz": "PackedVector3Array", "rgba": "PackedByteArray"}},
  "functions": {
    "measure": {"captured": true},
    "prepare": {"return": "PythonObject"}
  },
  "converters": {"pair": "tuple[Frame, Frame, float | None]"}
}
```

```gdscript
var api := Measurements.new(py)
var zero := api.measure_captured(0)
assert(zero.ok and zero.value == 0.0)
var missing := api.measure_captured(1)
assert(missing.ok and missing.value == null)
var failed := api.measure_captured(-1)
assert(not failed.ok and failed.exception.type_name() == "ValueError")
print(failed.stderr, failed.traceback)

var work := api.prepare(1)
var execution := work.invoke_captured()
var report := api.convert_pair(execution)
if report.ok:
    var frame: Measurements.Frame = report.value[0]
    print(frame.xyz, frame.rgba, report.value[2])
else:
    push_error(report.error)
```

- `Optional[T]`, `Union[T, None]` and `T | None` preserve null. Nullable numbers use `Variant`. Registered classes keep their wrapper type. Check `ok` before using `value`.
- `fields` exposes read-only attributes, including attributes created in `__init__`. Omit a name from `classes` and list it only in `fields` to wrap returned objects by attribute name without importing their class. Each access copies packed data. Use N × 3 float32 or float64 for vectors and uint8 for raw color bytes.
- Results support fixed positional `tuple[...]` (also accepts a list of the same length), `list[T]` and `dict[str, T]`. A general union selects by exact Python type name. Ambiguous cases such as `Union[list[int], list[str]]` fall back to `Variant` in annotations and are rejected in explicit settings. Nested input collections do not automatically unwrap class instances.
- Keep `wrapper_conversion.gd` in the add-on when exporting. Use the matching native library to retain exception details after subsequent calls.

## Inspect Python objects

Use `is_python_class()` and `is_module()` to identify classes and modules. Use `get_members()` to list public names and kinds without reading property values. `get_methods()` and `get_classes()` include signatures. `describe()` collects these lists, properties, documentation and annotations. Only inspect trusted objects because Python can run custom hooks.

For a bound method, `get_signature()` omits `self`. Some native functions return `available = false`. Annotations and defaults are display strings. Check `has_default` to distinguish a missing default from `None`. Use `get_docstring()` and `get_annotations()` for individual fields.

```gdscript
var py := PythonBridge.new()
var math_module := py.import_module("math")
if math_module != null and math_module.is_module():
    var sqrt_fn := math_module.get_attr("sqrt")
    print(sqrt_fn.get_docstring())
    var sig := sqrt_fn.get_signature()
    if sig.available:
        for param in sig.parameters:
            print(param.name, " ", param.kind)
```

## Check Python dependencies

Install `packaging` in the selected Python environment to use `check_packages` or `check_requirements`. Both check distribution metadata without installing anything. Use one requirement per line. Version constraints, environment markers and comments are supported. URLs, extras and pip options are unsupported.

`check_imports` runs module code, so only pass trusted import names. `installed_packages()` maps distribution names to versions. `diagnostics()` omits the Python home, library and search paths by default. Review the package list before sharing the report. Use `diagnostics(false)` for local debugging.

```gdscript
var py := PythonBridge.new()
var report := py.check_packages(["numpy>=2,<3"])
# Alternatively, use py.check_requirements("res://requirements.txt").
if report.ok:
    report = py.check_imports(["numpy"])
for problem in report.problems:
    push_error(problem.message)
print(JSON.stringify(py.diagnostics()))
```

## Troubleshoot common errors

| Symptom | What to check |
|---|---|
| Godot can't find `PythonBridge` | Check the add-on folder and library location. Reopen the project after building. |
| `Cannot load` | Verify the absolute library path and CPU architecture. On Linux, check dependencies with `ldd` on the trusted library. |
| `ModuleNotFoundError` | Check `py.evaluate("__import__('sys').path")`. Add the directory containing your module to `PYTHONBRIDGE_PATH` before initialization. |
| A call returns `null` | Read `py.last_traceback()` immediately. The next call can clear the error. |

## Build the extension

Build on the target OS and CPU. Install Git, SCons, CPython development headers and a C++ compiler (MinGW-w64 on Windows or GCC on Linux). Run these commands from the repository root.

```sh
git submodule update --init --recursive
scons
```

SCons builds godot-cpp 10.0.0-stable and the extension with `api_version=4.3` and `target=template_release`. It installs the platform library in `demo/addons/python_bridge/bin`. The build uses the CPython 3.11 Limited API. To select the headers, pass `scons python=C:/Python312/python.exe` or `scons python=/usr/bin/python3.12`. This setting only affects the build.

## Run the tests

### Linux

Install Godot 4.3, Godot 4.8, and `uv`. Pass the paths to the Godot 4.3 and 4.8 editor executables to `test_abi.sh` in that order.

```bash
bash test_abi.sh /opt/godot/4.3/godot /opt/godot/4.8/godot
```

PR and release workflows test one binary per platform with Python 3.11, 3.12 and 3.13 and NumPy 2.3.5. The package job combines all three binaries in one ZIP after all tests pass.

### Windows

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
& $godot --headless --path demo --script deferred.gd
& $godot --headless --path demo --script logging_test.gd
& $godot --headless --path demo --script jobs.gd
& $godot --headless --path demo --script threads.gd
& $godot --headless --path demo --script bench.gd
```

Check for `PASS` in the test output. The benchmark reports median times in microseconds.

### Test multiple Python versions on Windows

Install Godot 4.3, Godot 4.8, and `uv`. Set `$editors` to the paths of the Godot console executables. The script tests the same DLL with CPython 3.11, 3.12, and 3.13 using NumPy 2.3.5. It checks the DLL’s SHA-256 hash before each test.

```powershell
$editors = @{
    '4.3' = 'C:/Godot/Godot_v4.3-stable_win64_console.exe'
    '4.8' = 'C:/Godot/Godot_v4.8-stable_win64_console.exe'
}
./test_abi.ps1 -GodotEditors $editors
```

To test the Windows embeddable packages, pass the extracted directories to `-Embedded`.

```powershell
./test_abi.ps1 -GodotEditors $editors -Embedded @{
    '3.11' = 'bin/embedded-3.11.9'
    '3.12' = 'bin/embedded-3.12.10'
    '3.13' = 'bin/embedded-3.13.9'
}
```

### Streaming and function call benchmarks

Run the headless streaming benchmark from the repository root after building. Use Python 3.11 or later with NumPy. The test copies RGB images and up to ten million XYZ points. It measures notification latency at a 60 FPS cap and reports intentional drops separately. The example uses Linux paths. On Windows, pass the editor executable without the console wrapper.

```sh
python3 tests/soak/benchmark.py --godot /opt/godot/4.8/godot --python .venv/bin/python --script stream_bench
python3 tests/soak/benchmark.py --godot /opt/godot/4.8/godot --python .venv/bin/python --script call_bench
```

`call_bench` compares compiling each call, reusing compiled lookups, invoking a saved callable and batching 256 items. It reports median microseconds per item across nine checksum-verified rounds. See [sample results for Windows and Linux](tests/soak/RESULTS.md) for timings, queue drops and memory use.

### Run a continuous load test on a dedicated Linux host

After building the extension, prepare a Python 3.11 or later environment with NumPy. This example uses [systemd-inhibit](https://www.freedesktop.org/software/systemd/man/latest/systemd-inhibit.html) to block sleep for the duration of the test. Your account needs permission to acquire the sleep inhibitor.

```bash
python3 tests/soak/prepare.py bin/soak-project
systemd-inhibit --what=sleep --mode=block --why="PythonBridge soak test" \
  python3 tests/soak/run.py --godot /opt/godot/4.8/godot --python .venv/bin/python \
  --project bin/soak-project --seconds 28800 --out bin/soak-8h
```

For a 24-hour test, reuse the staged project and pass `--seconds 86400 --out bin/soak-24h`. Use a new output directory for each run. Check `status` in `summary.json` for the final verdict.

On Linux, the supervisor compares elapsed [CLOCK_BOOTTIME](https://docs.python.org/3.11/library/time.html#time.CLOCK_BOOTTIME) and monotonic time to estimate cumulative time spent suspended. It records the estimate in `suspend_ms` and fails the run with `system_suspend` at 1 ms or more. Windows skips this check and reports `null`.

## License

PythonBridge uses the [MIT License](LICENSE). The release ZIP includes the licenses for PythonBridge and godot-cpp in `addons/python_bridge/`.
