extends SceneTree

signal sample(value: int)

func double_it(value):
	return value * 2

func _initialize():
	quit(1)
	var py := PythonBridge.new()
	assert(py.set_var("double_it", double_it))
	assert(py.evaluate("double_it(21)") == "42", py.last_traceback())
	var node := Node.new()
	assert(py.set_var("node", node))
	assert(py.execute("node.set('name', 'Renamed')"), py.last_traceback())
	assert(node.name == &"Renamed")
	assert(py.evaluate("node.get('name')") == "Renamed", py.last_traceback())
	assert(py.evaluate("node.call('get_child_count')") == "0")
	node.free()
	assert(not py.execute("node.get('name')"))
	assert(py.last_exception().type_name() == "ReferenceError")
	var cb := py.evaluate_object("lambda v: v * 3").as_callable()
	assert(cb.call(7) == 21)
	assert(py.set_var("event", sample))
	assert(py.execute("""
events = []
def receive(x):
    events.append(x)
event.connect(receive)
"""), py.last_traceback())
	sample.emit(9)
	assert(py.execute("event.emit(3)"), py.last_traceback())
	assert(py.evaluate("events") == "[9, 3]")
	assert(py.execute("event.disconnect(receive)"), py.last_traceback())
	sample.emit(4)
	assert(py.evaluate("events") == "[9, 3]")
	var worker := Thread.new()
	assert(worker.start(py.execute.bind("double_it(4)")) == OK)
	assert(worker.wait_to_finish() == false)
	assert("main thread" in py.last_error())
	print("PASS Godot callbacks, objects and signals")
	quit(0)
