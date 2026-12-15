extends SceneTree
## Headless entry point for wrapper generation and CI checks.

func _initialize() -> void:
	var args := OS.get_cmdline_user_args()
	var index := args.find("--config")
	if index < 0 or index + 1 >= args.size():
		printerr("Expected --config res://python_bridge.json [--check]")
		quit(2)
		return
	var path := args[index + 1]
	var config = JSON.parse_string(FileAccess.get_file_as_string(path))
	if not config is Dictionary:
		printerr("Cannot parse " + path)
		quit(2)
		return
	if config.has("runtime"):
		if not config.runtime is Dictionary or not PythonRuntime.configure(config.runtime):
			printerr("Invalid runtime: " + PythonRuntime.last_error())
			quit(2)
			return
	var py := PythonBridge.new()
	if not py.is_initialized():
		printerr(py.last_error())
		quit(1)
		return
	var generator := preload("res://addons/python_bridge/wrapper_generator.gd").new()
	var check := args.has("--check")
	var result := generator.generate_config(py, path, check)
	if result.is_empty():
		printerr(generator.last_error)
		quit(1)
		return
	print(("Checked " if check else "Generated ") + result)
	quit(0)
