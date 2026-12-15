extends SceneTree

func _initialize():
	quit(1)
	var py := PythonBridge.new()
	assert(py.execute("""
import sys, types
sample = types.ModuleType("wrapper_sample")
sys.modules[sample.__name__] = sample
exec("def add(a, b): return a + b", sample.__dict__)
exec("def scale(x: float, /, *, factor: int = 2) -> float: return x * factor", sample.__dict__)
exec("def join(*args, **kw): return kw['sep'].join(args)", sample.__dict__)
exec("def greet(who: str = 'World') -> str: return who", sample.__dict__)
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
	print("PASS wrapper generation")
	quit(0)
