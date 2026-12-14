extends SceneTree

func _initialize():
	quit(1)
	var args := OS.get_cmdline_user_args()
	var path := args[-1]
	var info := PythonRuntime.detect(path)
	assert(info.valid, str(info))
	assert(not PythonRuntime.is_initialized())
	assert(not PythonRuntime.configure({"home": "relative"}))
	assert(not PythonRuntime.last_error().is_empty())
	var options := {"venv": path} if info.type == "venv" else {"home": path, "paths": [args[-2]]}
	assert(PythonRuntime.configure(options), PythonRuntime.last_error())
	assert(PythonRuntime.validate())
	assert(not PythonRuntime.configure({"home": path, "venv": path}))
	assert(PythonRuntime.get_config().library == info.library)
	OS.set_environment("PYTHONNET_PYDLL", "ignored")
	var py := PythonBridge.new()
	assert(py.is_initialized(), py.last_error())
	assert(PythonRuntime.is_initialized() and not PythonRuntime.configure(options))
	assert(py.python_version().begins_with(info.version + "."))
	assert(py.has_module("numpy"), py.last_traceback())
	print("PASS runtime configuration ", info.type, " ", py.python_version())
	quit(0)
