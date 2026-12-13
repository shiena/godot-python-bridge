extends SceneTree

var py := PythonBridge.new()
var records := []

func receive(level: int, logger: String, message: String):
	assert(OS.get_thread_caller_id() == OS.get_main_thread_id())
	records.append([level, logger, message])
	if message == "worker 7":
		assert(py.execute("log.error('recursive')"))

func _initialize():
	quit(1)
	py.log_received.connect(receive)
	assert(py.execute("""
import logging, threading
log = logging.getLogger("bridge.test")
log.setLevel(logging.DEBUG)
log.propagate = False
original = list(log.handlers)
"""))
	assert(not py.enable_logging("bridge.test", 20, 0))
	assert(py.enable_logging("bridge.test", PythonBridge.LOG_INFO, 2), py.last_traceback())
	assert(py.execute("log.warning('stale')"))
	assert(py.enable_logging("bridge.test", PythonBridge.LOG_INFO, 2))
	assert(py.execute("""
assert len(log.handlers) == len(original) + 1
log.warning("overwritten")
log.debug("below threshold")
t = threading.Thread(target=lambda: log.info("worker %d", 7))
t.start()
t.join()
try:
    raise ValueError("detail")
except ValueError:
    log.exception("failure")
"""), py.last_traceback())
	assert(records.is_empty())
	assert(py.memory_stats().dropped_notifications == 1)
	verify.call_deferred()

func verify():
	quit(1)
	assert(records.size() == 2)
	assert(records[0] == [PythonBridge.LOG_INFO, "bridge.test", "worker 7"])
	assert(records[1][0] == PythonBridge.LOG_ERROR and "ValueError: detail" in records[1][2])
	assert(py.memory_stats().pending_notifications == 0)
	assert(py.disable_logging() and py.disable_logging())
	assert(py.execute("assert log.handlers == original and log.level == logging.DEBUG"))
	var second := PythonBridge.new()
	assert(second.enable_logging("bridge.test"))
	second = null
	assert(py.execute("assert log.handlers == original"))
	print("PASS Python logging from workers and handler cleanup")
	quit(0)
