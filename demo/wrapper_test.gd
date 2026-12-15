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
	print("PASS wrapper generation")
	quit(0)
