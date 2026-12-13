extends SceneTree

const JOBS := 32
var results: Array[PythonBuffer] = []
var gate := Semaphore.new()
var ready_gate := Semaphore.new()

func first_use(index: int):
	ready_gate.post()
	gate.wait()
	var py := PythonBridge.new()
	if py.execute("import threading"):
		results[index] = py.call_buffer("lambda: bytearray([7])", [])

func compute(py: PythonBridge, index: int):
	results[index] = py.with_gil(func():
		var buf := py.call_buffer("make", [index])
		if buf == null:
			return null
		var same: PythonBuffer = py.with_gil(func():
			return py.call_buffer("lambda a: a", [buf])
		)
		if same == null or same.address() != buf.address():
			return null
		return same
	)

func _initialize():
	quit(1)
	results.resize(JOBS)
	var thread := Thread.new()
	assert(thread.start(first_use.bind(0)) == OK)
	var task := WorkerThreadPool.add_task(first_use.bind(1))
	ready_gate.wait()
	ready_gate.wait()
	gate.post()
	gate.post()
	thread.wait_to_finish()
	assert(WorkerThreadPool.wait_for_task_completion(task) == OK)
	assert(results[0].read_byte(0) == 7 and results[1].read_byte(0) == 7)
	print("PASS concurrent first use")

	var py := PythonBridge.new()
	assert(py.execute("""
import numpy as np, time, threading
active = 0
ids = set()
def make(i):
    global active
    active += 1
    ids.add(threading.get_ident())
    time.sleep(0.001)
    assert active == 1
    active -= 1
    return np.arange(256, dtype=np.float32) + i
"""), py.last_error())
	assert(thread.start(compute.bind(py, 0)) == OK)
	var tasks := []
	for i in range(1, JOBS):
		tasks.append(WorkerThreadPool.add_task(compute.bind(py, i)))
	thread.wait_to_finish()
	for job in tasks:
		assert(WorkerThreadPool.wait_for_task_completion(job) == OK)
	assert(int(py.evaluate("len(ids)")) >= 2)
	assert(py.call_buffer("np.arange", [1]) != null)
	py = null
	for i in JOBS:
		assert(results[i] != null and results[i].read_number(255) == 255 + i)
	print("PASS shared bridge and retained buffers ", JOBS)

	var a := PythonBridge.new()
	assert(a.with_gil(Callable()) == null)
	assert(a.last_error() == "Invalid callback")
	assert(a.with_gil(func(): return a.execute("1/0")) == false)
	assert(a.evaluate("6*7") == "42")
	print("PASS nested scopes, buffer arguments and recovery")
	var b := PythonBridge.new()
	assert(a.execute("""
import builtins, threading
builtins.test_gate = threading.Barrier(2, timeout=5)
"""))
	for bridge in [a, b]:
		assert(bridge.execute("def make(i):\n    test_gate.wait()\n    return bytearray([i])"))
	assert(thread.start(compute.bind(a, 0)) == OK)
	task = WorkerThreadPool.add_task(compute.bind(b, 1))
	thread.wait_to_finish()
	assert(WorkerThreadPool.wait_for_task_completion(task) == OK)
	assert(results[0].read_byte(0) == 0 and results[1].read_byte(0) == 1)
	print("PASS independent bridges Thread + WorkerThreadPool")
	quit(0)
