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
	print("PASS wrapper generation")
	quit(0)
