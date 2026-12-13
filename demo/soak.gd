extends Node

signal pulse(value: int)

const PREFIX := "BRIDGE_SOAK "
const CODE := """
import builtins
import numpy as np
import sys
import time
import weakref
sys.dont_write_bytecode = True

def scalar(i):
    return i * 3 + 1

def make(size, offset):
    global last_array
    a = np.arange(size, dtype=np.int32) + offset
    last_array = weakref.ref(a)
    return a

def summ(a):
    return int(np.asarray(a).sum(dtype=np.int64))

def boom():
    raise ValueError('soak synthetic exception')

def producer():
    for i in range(5):
        latest(i)
        oldest(i)
        if newest(i) != (i < 3):
            raise RuntimeError("wrong DROP_NEWEST acknowledgement")
    for i in range(3):
        all_events(i)
    try:
        all_events(3)
    except BufferError:
        a = np.array([42], dtype=np.int32)
        copied(a)
        borrowed(a)
        a[0] = -7
        # The borrowed case deliberately observes aliasing; there is no concurrent reader.
        return True
    return False

def wait_gate(*, job):
    job.progress(0.25)
    deadline = time.monotonic() + 5
    if not builtins.phase64_release.wait(max(0, deadline - time.monotonic())):
        raise RuntimeError("submission gate not released")
    order.append(1)
    job.progress(1.0)
    return 17

def ordered(i):
    order.append(i)
    return i

def active(*, job):
    job.progress(0.5)
    deadline = time.monotonic() + 5
    while not job.cancelled() and time.monotonic() < deadline:
        time.sleep(0.002)
    order.append(4 if job.cancelled() else -4)

def overlap(i):
    builtins.phase64_barrier.wait()
    return i + 100
"""

var py: PythonBridge
var py2: PythonBridge
var options := {"seconds": 0, "iterations": 100000, "size": 1024, "seed": 6420,
	"batch": 256, "sample_ms": 5000, "warmup_ms": 5000}
var fault := ""
var failed := false
var finished := false
var rng := RandomNumberGenerator.new()
var ticks := 0
var iterations := 0
var call_count := 0
var arrays := 0
var packed_exchanges := 0
var timed_index := 0
var start := 0
var last_report := 0
var last_frame := 0
var frame_us: Array[int] = []
var call_us: Array[int] = []
var queue_actual := {}
var queue_expected := 0
var queue_received := 0
var queue_policy_drops := 0
var queue_missing := 0
var queue_cycles := 0
var job_cycles := 0
var progress: Array[float] = []
var receiver_destroyed_calls := 0

func _ready() -> void:
	run.call_deferred()

func _process(_delta: float) -> void:
	var now := Time.get_ticks_usec()
	if last_frame > 0 and not finished:
		frame_us.append(now - last_frame)
	last_frame = now

func emit_record(fields: Dictionary) -> void:
	print(PREFIX + JSON.stringify(fields))

func check(ok: bool, label: String) -> bool:
	if not ok and not failed:
		failed = true
		emit_record({"event": "fail", "check": label, "iteration": iterations,
			"notification_missing": queue_missing, "errors": 1})
		get_tree().quit(1)
	return ok

func parse_args() -> bool:
	var seen := {}
	for arg in OS.get_cmdline_user_args():
		var pair := arg.split("=", false, 1)
		if not check(pair.size() == 2 and pair[0].begins_with("--"), "expected --key=value"): return false
		var key := pair[0].trim_prefix("--")
		if not check(not seen.has(key), "duplicate option " + key): return false
		seen[key] = true
		if key == "fault":
			fault = pair[1]
			if not check(fault in ["mismatch", "stall"], "invalid fault"): return false
		else:
			if not check(options.has(key) and pair[1].is_valid_int(), "invalid option " + key): return false
			options[key] = int(pair[1])
	return check(options.seconds >= 0 and options.seconds <= 172800 and options.iterations >= 1
		and options.size >= 1 and options.size <= 1048576 and options.batch >= 1 and options.batch <= 4096
		and options.sample_ms >= 250 and options.sample_ms <= 60000 and options.warmup_ms >= 0
		and options.warmup_ms <= 600000, "options outside supported bounds")

func run() -> void:
	if not parse_args(): return
	rng.seed = options.seed
	py = PythonBridge.new()
	py2 = PythonBridge.new()
	if not check(py.execute(CODE) and py2.execute(CODE), "Python/NumPy import: " + py.last_traceback()): return
	start = Time.get_ticks_usec()
	last_report = start
	last_frame = start
	emit_record({"event": "start", "pid": OS.get_process_id(), "options": options,
		"godot": Engine.get_version_info().string, "editor": OS.has_feature("editor"),
		"debug_build": OS.is_debug_build(), "python": py.evaluate("sys.version.split()[0]"),
		"numpy": py.evaluate("np.__version__"), "python_runtime": py.runtime_info(),
		"python_executable": py.evaluate("sys.executable"), "numpy_file": py.evaluate("np.__file__")})
	if fault == "stall":
		OS.delay_msec(60000)
	if fault == "mismatch":
		check(false, "synthetic result mismatch")
		return
	while iterations < options.iterations or elapsed_us() < options.seconds * 1000000:
		for i in options.batch:
			if not exercise_scalar(): return
			if iterations % 32 == 0 and not exercise_array(): return
		ticks += 1
		if ticks == 1 or Time.get_ticks_usec() - last_report >= options.sample_ms * 1000:
			if not await queue_test(): return
			if not await job_test(): return
			report("sample")
		await get_tree().process_frame
	# Release all last references before normal Godot shutdown.
	py = null
	py2 = null
	finished = true
	report("pass")
	get_tree().quit(0)

func elapsed_us() -> int:
	return Time.get_ticks_usec() - start

func exercise_scalar() -> bool:
	var v := rng.randi_range(-10000, 10000)
	var bridge := py if iterations % 2 == 0 else py2
	var before := Time.get_ticks_usec()
	var result := bridge.call_object("scalar", [v])
	# A coprime stride samples both bridges without growing with sustained throughput.
	timed_index += 1
	if timed_index % 31 == 1:
		call_us.append(Time.get_ticks_usec() - before)
	call_count += 1
	iterations += 1
	if not check(result != null and result.as_int() == v * 3 + 1, "scalar result: " + bridge.last_error()): return false
	if iterations % 1024 == 1:
		var err := bridge.call_object("boom")
		if not check(err == null and bridge.last_exception() != null
			and bridge.last_exception().type_name() == "ValueError", "synchronous exception"): return false
		var retry := bridge.call_object("scalar", [19])
		call_count += 2
		if not check(retry != null and retry.as_int() == 58 and bridge.last_error().is_empty(), "synchronous recovery"): return false
	return true

func exercise_array() -> bool:
	var n: int = options.size
	var offset := rng.randi_range(0, 127)
	if iterations % 1024 == 0:
		var packed := PackedInt32Array([offset, -offset, 17])
		var packed_total := py.call_object("summ", [packed])
		call_count += 1
		if not check(packed_total != null and packed_total.as_int() == 17, "Godot packed array to NumPy"): return false
		packed_exchanges += 1
	var a := py.call_buffer("make", [n, offset])
	call_count += 1
	if not check(a != null and a.read_number(0) == offset and a.read_number(n - 1) == offset + n - 1 and a.count() == n, "array endpoints / count"): return false
	var same := py2.call_buffer("lambda a: a", [a])
	var total := py2.call_object("summ", [same])
	call_count += 2
	if not check(same != null and same.address() == a.address() and total != null
		and total.as_int() == n * offset + (n * (n - 1) >> 1), "zero-copy address / checksum"): return false
	# call_buffer keeps a current buffer per bridge. Replace those references first.
	if not check(py.clear_buffer() and py2.clear_buffer(), "replace current buffers"): return false
	a = null
	if not check(py.evaluate("last_array() is not None") == "True" and same.read_number(0) == offset, "buffer retention"): return false
	same = null
	arrays += 1
	return check(py.evaluate("last_array() is None") == "True", "buffer release")

func recv(value: int, key: String) -> void:
	if check(OS.get_thread_caller_id() == OS.get_main_thread_id(), "notification on main thread"):
		queue_actual[key].append(value)

func recv_buffer(value: PythonBuffer, key: String) -> void:
	if check(value != null, "received null buffer"):
		recv(int(value.read_number(0)), key)

func recv_disposed(_value: Variant) -> void:
	receiver_destroyed_calls += 1

func queue_test() -> bool:
	queue_actual = {"all_events": [], "latest": [], "oldest": [], "newest": [], "copied": [], "borrowed": []}
	var policies := {"all_events": PythonBridge.QUEUE_ALL, "latest": PythonBridge.QUEUE_KEEP_LATEST,
		"oldest": PythonBridge.QUEUE_DROP_OLDEST, "newest": PythonBridge.QUEUE_DROP_NEWEST}
	for key in policies:
		if not check(py.set_var(key, py.deferred_callable(recv.bind(key), policies[key], 3)),
			"queue registration " + key): return false
	for key in ["copied", "borrowed"]:
		if not check(py.set_var(key, py.deferred_callable(recv_buffer.bind(key),
			PythonBridge.QUEUE_ALL, 3, key == "copied")), "buffer queue registration"): return false
	if not check(py.set_var("pulse", pulse), "signal export"): return false
	if not check(py.execute("events = []\ndef signal_rx(i): events.append(i)\npulse.connect(signal_rx)"), "connect signal"): return false
	pulse.emit(14)
	if not check(py.execute("pulse.disconnect(signal_rx)"), "disconnect signal"): return false
	pulse.emit(99)
	if not check(py.evaluate("events") == "[14]", "signal connected/disconnected delivery"): return false
	if not enqueue_for_destroyed_owners(): return false
	var dead_sender_ok := py.execute("dead_sender(2)")
	if not check(not dead_sender_ok and py.last_exception() != null
		and py.last_exception().type_name() == "ReferenceError", "destroyed sender: " + py.last_traceback()): return false
	if not check(py.execute("import threading\nproduced = []\nt = threading.Thread(target=lambda: produced.append(producer()))\nt.start(); t.join(); t = None")
		and py.evaluate("produced") == "[True]", "Python thread production: " + py.last_traceback()): return false
	await get_tree().process_frame
	await get_tree().process_frame
	if not check(receiver_destroyed_calls == 0, "delivered after sender disposal"): return false
	var expected := {"all_events": [0, 1, 2], "latest": [4], "oldest": [2, 3, 4], "newest": [0, 1, 2], "copied": [42], "borrowed": [-7]}
	for key in expected:
		queue_expected += expected[key].size()
		queue_received += queue_actual[key].size()
		for value in expected[key]:
			if value not in queue_actual[key]: queue_missing += 1
	queue_policy_drops = py.memory_stats().dropped_notifications
	if not check(queue_policy_drops == (queue_cycles + 1) * 9, "notification drop accounting"): return false
	if not check(expected == queue_actual, "notification payload/order: " + str(queue_actual)): return false
	queue_cycles += 1
	return true

func enqueue_for_destroyed_owners() -> bool:
	var sender := PythonBridge.new()
	var victim := Node.new()
	var registered := py.set_var("dead_receiver", py.deferred_callable(victim.set_name)) \
		and py.set_var("dead_sender", sender.deferred_callable(recv_disposed))
	var queued := registered and py.execute("dead_receiver('queued'); dead_sender(1)")
	victim.free()
	sender = null
	return check(queued, "enqueue before destroying owners: " + py.last_traceback())


func on_progress(value: float) -> void:
	check(OS.get_thread_caller_id() == OS.get_main_thread_id(), "progress on main thread")
	progress.append(value)

func job_test() -> bool:
	progress.clear()
	if not check(py.execute("order = []; threading = __import__('threading'); builtins.phase64_release = threading.Event(); builtins.phase64_barrier = threading.Barrier(2, timeout=4)"), "async setup"): return false
	var first := py.call_async("wait_gate", [], {}, true)
	first.progress_changed.connect(on_progress)
	var pending := py.call_async("ordered", [99])
	var second := py.call_async("ordered", [2])
	var bad := py.call_async("boom")
	var final := py.call_async("ordered", [3])
	var is_cancelled := pending.cancel()
	await get_tree().create_timer(0.03).timeout
	var released := py2.execute("builtins.phase64_release.set()")
	if not check(is_cancelled and released, "queued cancellation / gate release"): return false
	for job in [first, pending, second, bad, final]:
		if not job.is_completed(): await job.completed
	if not check(first.is_success() and first.result().as_int() == 17 and not progress.is_empty()
		and progress.back() == 1.0 and pending.is_cancelled() and second.is_success()
		and final.is_success() and bad.exception() != null and bad.exception().type_name() == "ValueError",
		"job order, pending cancellation, progress, or exception"): return false
	var running := py.call_async("active", [], {}, true)
	running.progress_changed.connect(func(_value): check(running.cancel(), "running cancellation request"), CONNECT_ONE_SHOT)
	if not running.is_completed(): await running.completed
	if not check(running.is_cancelled() and running.result() == null and py.evaluate("order") == "[1, 2, 3, 4]",
		"running cancellation, ordering, or recovery"): return false
	var a := py.call_async("overlap", [1])
	var b := py2.call_async("overlap", [2])
	if not a.is_completed(): await a.completed
	if not b.is_completed(): await b.completed
	if not check(a.is_success() and b.is_success() and a.result().as_int() == 101
		and b.result().as_int() == 102, "two bridges must rendezvous concurrently"): return false
	check(py.execute("del builtins.phase64_barrier, builtins.phase64_release"), "barrier cleanup")
	job_cycles += 1
	return not failed

func quantiles(values: Array[int]) -> Dictionary:
	if values.is_empty(): return {"n": 0}
	values.sort()
	return {"n": values.size(), "median": values[ceili(values.size() * 0.5) - 1],
		"p95": values[ceili(values.size() * 0.95) - 1], "p99": values[ceili(values.size() * 0.99) - 1],
		"max": values.back()}

func report(event: String) -> void:
	emit_record({"event": event, "elapsed_s": elapsed_us() / 1000000.0,
		"after_warmup": elapsed_us() >= options.warmup_ms * 1000, "iterations": iterations,
		"counted_bridge_calls": call_count, "arrays_checked": arrays, "packed_exchanges": packed_exchanges, "unintended_notification_missing": queue_missing,
		"expected_notifications": queue_expected, "received_notifications": queue_received,
		"policy_drops_or_rejections": queue_policy_drops, "queue_cycles": queue_cycles,
		"bridge_stats": [py.memory_stats(), py2.memory_stats()] if py != null else [],
		"job_cycles": job_cycles, "errors": int(failed), "scalar_us": quantiles(call_us),
		"main_frame_gap_us": quantiles(frame_us)})
	call_us.clear()
	frame_us.clear()
	last_report = Time.get_ticks_usec()
