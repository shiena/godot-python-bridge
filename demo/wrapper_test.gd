extends SceneTree

func _initialize():
	_run.call_deferred()

func _run():
	create_timer(15).timeout.connect(func(): quit(1))
	var py := PythonBridge.new()
	assert(py.execute("""
import sys, types
sample = types.ModuleType("wrapper_sample")
sys.modules[sample.__name__] = sample
exec("def add(a, b): return a + b", sample.__dict__)
exec("def scale(x: float, /, *, factor: int = 2) -> float: return x * factor", sample.__dict__)
exec("def join(*args, **kw): return kw['sep'].join(args)", sample.__dict__)
exec("def greet(who: str = 'World') -> str: return who", sample.__dict__)
exec("import numpy as np", sample.__dict__)
exec("def points() -> np.ndarray: return np.arange(6, dtype=np.float32).reshape(2, 3)", sample.__dict__)
sample.__doc__ = "Math helpers."
sample.add.__doc__ = "Add values.\\n\\nArgs:\\n    a: First value.\\nReturns:\\n    Sum."
sample.scale.__doc__ = "Parameters\\n----------\\nx : float"
sample.greet.__doc__ = ":param who: Name"
exec("def fail(): raise ValueError('worker error')", sample.__dict__)
exec('''
from dataclasses import dataclass
from typing import Self
@dataclass
class WrapperSample:
    reading: 'Reading'
    def same(self) -> Self:
        return self

@dataclass(frozen=True)
class Reading:
    count: int

class Sensor:
    def __init__(self, *, scale: float = 1.0):
        self._scale = scale
    @property
    def scale(self) -> float:
        return self._scale
    @scale.setter
    def scale(self, value: float):
        self._scale = value
    @property
    def reading(self) -> Reading:
        return Reading(int(self.scale * 10))
    def double(self, value: Reading) -> Reading:
        return Reading(value.count * 2)
    @staticmethod
    def offset(x: int) -> int:
        return x + 1
    @classmethod
    def create(cls) -> 'Sensor':
        return cls(scale=3.0)

def identity(sensor: Sensor) -> Sensor:
    return sensor
''', sample.__dict__)
exec('''
from functools import partial
from typing import Optional, Union
import sys
calls = 0
@dataclass
class Sample:
    amount: Optional[float]
    xyz: np.ndarray
    colors: np.ndarray

def amount(mode: int) -> float | None:
    global calls
    calls += 1
    print("run", calls)
    print("status", file=sys.stderr)
    if mode < 0:
        raise ValueError("invalid sample")
    return None if mode == 1 else float(mode)

def sample(mode: int) -> Union[Sample, None]:
    if mode == 1:
        return None
    return Sample(float(mode), np.arange(6, dtype=np.float32).reshape(2,3),
                  np.array([[1, 2, 3, 255]], dtype=np.uint8))

def echo(value: Optional[Sample] = None) -> Optional[Sample]:
    return value

def pair(mode: int) -> tuple[Sample, Sample, float | None]:
    return sample(2), sample(3), amount(mode)

def prepare(mode: int):
    return partial(pair, mode)

def mixed(mode: int):
    return [sample(0), sample(mode)]

def choose(mode: int) -> Union[Sample, str, int, None]:
    return [sample(0), "text", 0, None][mode]

def annotated() -> Optional["Sample"]:
    return sample(2)

def invalid() -> Optional[float]:
    return "invalid"

def groups() -> dict[str, list[Sample | None]]:
    return {"set": [sample(0), None]}
''', sample.__dict__)
"""))
	var generator := preload("res://addons/python_bridge/wrapper_generator.gd").new()
	assert(generator.render(py, "../bad").is_empty())
	var path := generator.generate_module(py, "wrapper_sample", "user://wrapper_test")
	assert(not path.is_empty(), generator.last_error)
	assert(generator.render(py, "wrapper_sample") == FileAccess.get_file_as_string(path))
	var api = load(path).new(py)
	assert(api.add(2, 3) == 5)
	assert(api.scale(3.0) == 6.0 and api.scale(3.0, 4) == 12.0)
	assert(api.join(["a", "b"], {"sep": "/"}) == "a/b")
	assert(api.greet() == "World")
	assert(api.points().copy_vector3()[1] == Vector3(3, 4, 5))
	var config := "user://wrapper_test/wrapper.json"
	var file := FileAccess.open(config, FileAccess.WRITE)
	file.store_string(JSON.stringify({"module": "wrapper_sample", "output": "user://wrapper_test/mapped",
		"functions": {"points": {"return": "PackedVector3Array"},
		"fail": {"async": true}, "scale": {"async": true},
		"add": {"async": true, "rename": "sum_values", "parameters": {"a": "int"}, "return": "int"}}}))
	file.close()
	var mapped := generator.generate_config(py, config)
	assert(not mapped.is_empty(), generator.last_error)
	assert(generator.generate_config(py, config, true) == mapped)
	var typed = load(mapped).new(py)
	assert(typed.sum_values(4, 5) == 9 and not typed.has_method("greet"))
	assert(typed.points()[1] == Vector3(3, 4, 5))
	generator.functions = {"bad": {}}
	assert(generator.render(py, "wrapper_sample").is_empty())
	var source := FileAccess.get_file_as_string(path)
	assert(source.contains("## Math helpers.") and source.contains("## [param a]: First value."))
	assert(source.contains("## [param x] : float") and source.contains("## [param who]: Name"))
	generator.functions = {}
	generator.documentation = false
	assert(not generator.render(py, "wrapper_sample").contains("##"))
	assert(not typed.has_method("points_async"))
	var job: PythonJob = typed.sum_values_async(6, 7)
	await job.completed
	assert(job.is_success() and job.result().as_int() == 13)
	job = typed.scale_async(5.0, 3)
	await job.completed
	assert(job.is_success() and job.result().as_float() == 15.0)
	job = typed.fail_async()
	await job.completed
	assert(not job.is_success() and "worker error" in job.error_message())
	file = FileAccess.open(config, FileAccess.WRITE)
	file.store_string(JSON.stringify({"module": "wrapper_sample", "output": "user://wrapper_test/classes",
		"classes": ["Sensor", "Reading", "WrapperSample"], "functions": {"identity": {}}}))
	file.close()
	var class_path := generator.generate_config(py, config)
	assert(not class_path.is_empty(), generator.last_error)
	var devices = load(class_path).new(py)
	var record = devices.new_wrapper_sample(devices.new_reading(3))
	assert(record.same().reading.count == 3)
	record.reading = devices.new_reading(5)
	assert(record.reading.count == 5)
	var sensor = devices.new_sensor()
	assert(sensor.scale == 1.0)
	devices.identity(sensor).scale = 2.5
	assert(sensor.scale == 2.5 and sensor.reading.count == 25)
	assert(sensor.double(devices.new_reading(4)).count == 8)
	assert(devices.sensor_offset(4) == 5 and devices.sensor_create().scale == 3.0)
	assert(sensor.python_object().get_attr("scale").as_float() == 2.5)
	assert(FileAccess.get_file_as_string(class_path).contains("Read-only Python attribute: count"))
	assert(generator.generate_config(py, config, true) == class_path)
	assert(FileAccess.get_file_as_string(class_path).contains("class_name WrapperSampleModule"))
	generator.classes = ["Missing"]
	assert(generator.render(py, "wrapper_sample").is_empty())
	file = FileAccess.open(config, FileAccess.WRITE)
	file.store_string(JSON.stringify({"module": "wrapper_sample", "output": "user://wrapper_test/nullable",
		"classes": ["Sample"],
		"fields": {"Sample": {"xyz": "PackedVector3Array", "colors": "PackedByteArray"},
			"Summary": {"amount": "typing.Optional[float]"}},
		"functions": {"amount": {"captured": true}, "sample": {"captured": true},
			"echo": {}, "pair": {}, "choose": {}, "annotated": {}, "invalid": {"captured": true}, "prepare": {"return": "PythonObject"}, "groups": {},
			"mixed": {"return": "tuple[Sample, Summary | None]"}},
		"converters": {"pair": "tuple[Sample, Sample, typing.Union[float, None]]"}}))
	file.close()
	var nullable_path := generator.generate_config(py, config)
	assert(not nullable_path.is_empty(), generator.last_error)
	var data = load(nullable_path).new(py)
	var zero = data.amount_captured(0)
	assert(zero.ok and typeof(zero.value) == TYPE_FLOAT and zero.value == 0.0)
	assert(zero.stdout == "run 1\n" and zero.stderr == "status\n")
	var empty = data.amount_captured(1)
	assert(empty.ok and empty.value == null and empty.result.is_none())
	var failed = data.amount_captured(-1)
	assert(not failed.ok and failed.value == null and failed.exception.type_name() == "ValueError")
	assert(failed.stdout == "run 3\n" and failed.stderr == "status\n" and "invalid sample" in failed.traceback)
	assert(data.echo() == null and data.sample(1) == null and data.sample_captured(1).ok)
	var item = data.echo(data.sample_captured(0).value)
	assert(item.amount == 0.0 and typeof(item.amount) == TYPE_FLOAT)
	item.amount = null
	assert(item.amount == null)
	assert(item.xyz == PackedVector3Array([Vector3(0, 1, 2), Vector3(3, 4, 5)]))
	assert(item.colors == PackedByteArray([1, 2, 3, 255]))
	var raw := (data.prepare(1) as PythonObject).invoke_captured()
	var converted = data.convert_pair(raw)
	assert(converted.ok and raw.result == converted.result and not raw.has("value"))
	assert(converted.stdout == "run 4\n" and converted.stderr == "status\n")
	assert(converted.value[0].amount == 2.0 and converted.value[1].amount == 3.0 and converted.value[2] == null)
	assert(data.convert_pair(data.prepare(0).invoke_captured()).value[2] == 0.0)
	var error_log = data.prepare(-1).invoke_captured()
	assert(data.pair(2)[2] == 2.0)
	var failure = data.convert_pair(error_log)
	assert(not failure.ok and failure.exception.type_name() == "ValueError" and "invalid sample" in failure.traceback)
	assert(failure.stdout == "run 6\n" and failure.stderr == "status\n")
	assert(py.evaluate("sample.calls") == "7")
	assert(data.mixed(1)[1] == null and data.mixed(2)[1].amount == 2.0)
	var groups = data.groups()
	assert(groups["set"][0].amount == 0.0 and groups["set"][1] == null)
	assert(not data.convert_pair(zero).ok)
	assert(data.choose(0).amount == 0.0 and data.choose(1) == "text")
	assert(data.choose(2) == 0 and data.choose(3) == null)
	assert(data.annotated().amount == 2.0)
	var invalid = data.invalid_captured()
	assert(not invalid.ok and invalid.value == null and invalid.exception.type_name() == "TypeError")
	generator.converters = {"ambiguous": "Union[list[int], list[str]]"}
	assert(generator.render(py, "wrapper_sample").is_empty())
	print("PASS wrapper generation")
	quit(0)
