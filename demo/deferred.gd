extends SceneTree

var py := PythonBridge.new()
var received := {}
var frames := []

func receive(value: int, key: String):
	assert(OS.get_thread_caller_id() == OS.get_main_thread_id())
	received[key].append(value)

func frame(value: PythonBuffer):
	frames.append(value.read_number(0))

func _initialize():
	quit(1)
	var other := PythonBridge.new()
	assert(py.set_var("expired", other.deferred_callable(frame)))
	other = null
	assert(not py.execute("expired(123)"))
	assert(py.last_exception().type_name() == "ReferenceError")
	assert(py.deferred_callable(Callable()) == null)
	assert(py.deferred_callable(frame, PythonBridge.QUEUE_ALL, 0) == null)
	var policies := {
		"all_events": PythonBridge.QUEUE_ALL,
		"latest": PythonBridge.QUEUE_KEEP_LATEST,
		"oldest": PythonBridge.QUEUE_DROP_OLDEST,
		"newest": PythonBridge.QUEUE_DROP_NEWEST,
	}
	for key in policies:
		received[key] = []
		assert(py.set_var(key, py.deferred_callable(receive.bind(key), policies[key], 2)))
	assert(py.set_var("frame", py.deferred_callable(frame, PythonBridge.QUEUE_ALL, 2, true)))
	assert(py.execute("""
import threading
import numpy as np
def produce():
    for i in range(3):
        latest(i)
        oldest(i)
        assert newest(i) == (i < 2)
    all_events(0)
    all_events(1)
    try:
        all_events(2)
    except BufferError:
        a = np.array([42], dtype=np.int32)
        frame(a)
        a[0] = 0
t = threading.Thread(target=produce)
t.start()
t.join()
"""), py.last_traceback())
	assert(frames.is_empty())
	assert(py.memory_stats().pending_notifications == 8)
	assert(py.memory_stats().dropped_notifications == 5)
	quit(0)
	verify.call_deferred()

func verify():
	quit(1)
	assert(received.all_events == [0, 1])
	assert(received.latest == [2])
	assert(received.oldest == [1, 2])
	assert(received.newest == [0, 1])
	assert(frames == [42.0])
	assert(py.memory_stats().pending_notifications == 0)
	print("PASS deferred notifications and bounded queues")
	quit(0)
