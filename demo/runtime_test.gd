extends SceneTree

func _initialize():
	quit(1)
	var args := OS.get_cmdline_user_args()
	assert(args.size() == 2, "Expected a Python shared library and a module directory")
	OS.set_environment("PYTHONNET_PYDLL", args[0] + ".missing")
	var invalid := PythonBridge.new()
	assert(not invalid.execute("pass") and not invalid.last_error().is_empty())
	assert(not invalid.runtime_info().initialized and not invalid.last_error().is_empty())
	print("PASS invalid runtime path")

	OS.set_environment("PYTHONNET_PYDLL", args[0])
	OS.set_environment("PYTHONBRIDGE_PATH", args[1])
	var py := PythonBridge.new()
	assert(py.last_error().is_empty(), py.last_error())
	assert(py.execute("import sys; sys.dont_write_bytecode = True; import numpy as np"), py.last_error())
	assert(py.evaluate("sys.path[0]") == args[1])
	assert(py.call_array("np.arange", [8]))
	assert(py.read_number(7) == 7)
	print("PASS external runtime ", py.evaluate("sys.version.split()[0]"), " NumPy ", py.evaluate("np.__version__"))
	quit(0)
