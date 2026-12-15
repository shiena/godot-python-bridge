@tool
extends EditorPlugin

const MENU := "Generate Python wrappers..."
var picker: EditorFileDialog
var worker: Thread

func _enter_tree() -> void:
	picker = EditorFileDialog.new()
	picker.file_mode = EditorFileDialog.FILE_MODE_OPEN_FILE
	picker.access = EditorFileDialog.ACCESS_RESOURCES
	picker.add_filter("*.json", "Python wrapper configuration")
	picker.file_selected.connect(_generate)
	get_editor_interface().get_base_control().add_child(picker)
	add_tool_menu_item(MENU, _choose)
	set_process(false)

func _choose() -> void:
	if worker == null:
		picker.popup_centered_ratio(0.6)

func _generate(path: String) -> void:
	var args := PackedStringArray(["--headless", "--path", ProjectSettings.globalize_path("res://"),
		"--script", "res://addons/python_bridge/generate.gd", "--", "--config", path])
	worker = Thread.new()
	if worker.start(_run.bind(OS.get_executable_path(), args)) != OK:
		worker = null
		push_error("Cannot start Python wrapper generation")
		return
	set_process(true)

func _run(executable: String, args: PackedStringArray) -> Dictionary:
	var output := []
	var code := OS.execute(executable, args, output, true)
	return {"code": code, "log": "\n".join(output)}

func _process(_delta: float) -> void:
	if worker == null or worker.is_alive():
		return
	var result: Dictionary = worker.wait_to_finish()
	worker = null
	set_process(false)
	if result.code != 0:
		push_error("Python wrapper generation failed: " + result.log)
	else:
		print(result.log)
		get_editor_interface().get_resource_filesystem().scan()

func _exit_tree() -> void:
	remove_tool_menu_item(MENU)
	picker.queue_free()
	if worker != null:
		worker.wait_to_finish()
		worker = null
