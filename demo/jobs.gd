extends SceneTree

var py := PythonBridge.new()
var updates := []

func _initialize():
	run.call_deferred()

func progress(value: float):
	assert(OS.get_thread_caller_id() == OS.get_main_thread_id())
	updates.append(value)

func run():
	create_timer(15).timeout.connect(func(): quit(1))
	assert(py.execute("""
import time, threading
main_thread = threading.get_ident()
seen = []
def compute(values, *, scale, job):
    assert threading.get_ident() != main_thread
    job.progress(0.25)
    time.sleep(0.03)
    seen.append(1)
    job.progress(1)
    return values[0] * scale
def stop(*, job):
    job.progress(0.5)
    end = time.monotonic() + 5
    while not job.cancelled() and time.monotonic() < end:
        time.sleep(0.002)
    seen.append(job.cancelled())
def fail():
    raise ValueError("job error")
"""))
	assert(not py.execute("raise KeyError('sync')"))
	var args := [7]
	var job := py.call_async("compute", [args], {"scale": 6}, true)
	job.progress_changed.connect(progress)
	args[0] = 0
	var pending := py.call_async("seen.append", [99])
	assert(py.memory_stats().active_jobs == 1 and py.memory_stats().pending_jobs == 1)
	assert(pending.cancel())
	assert(not job.is_completed() and job.result() == null)
	await job.completed
	assert(OS.get_thread_caller_id() == OS.get_main_thread_id())
	assert(job.is_success() and job.is_completed() and not job.is_running(), job.error_message())
	assert(job.elapsed_time() > 0.0 and not job.cancel())
	assert(updates.back() == 1.0)
	assert(py.last_exception().type_name() == "KeyError")
	assert(job.result().as_int() == 42)
	await pending.completed
	assert(pending.is_cancelled() and not pending.is_success())
	var failed := py.call_async("fail")
	await failed.completed
	assert(not failed.is_success() and failed.result() == null)
	assert(failed.exception().type_name() == "ValueError")
	assert(failed.error_message() == "job error")
	var bad := py.call_async("fail", [], {"job": 1}, true)
	await bad.completed
	assert(not bad.is_success() and "reserved" in bad.error_message())
	var active := py.call_async("stop", [], {}, true)
	active.progress_changed.connect(func(_fraction): active.cancel(), CONNECT_ONE_SHOT)
	await active.completed
	assert(active.is_cancelled() and active.result() == null)
	assert(py.evaluate("seen") == "[1, True]")
	assert("job error" in failed.exception().traceback())
	var rejected := py.call_async("str", [[self]])
	await rejected.completed
	assert(not rejected.is_success() and "Godot objects" in rejected.error_message())
	var recovery := py.call_async("sum", [[1, 2, 3]])
	await recovery.completed
	assert(recovery.result().as_int() == 6)
	await check_policies()
	print("PASS asynchronous jobs, progress, cancellation and error recovery")
	quit(0)

func check_policies():
	var expected := {
		PythonBridge.QUEUE_ALL: [0, 1, 2],
		PythonBridge.QUEUE_KEEP_LATEST: [0, 4],
		PythonBridge.QUEUE_DROP_OLDEST: [0, 3, 4],
		PythonBridge.QUEUE_DROP_NEWEST: [0, 1, 2],
	}
	for policy in expected:
		var bridge := PythonBridge.new()
		bridge.max_pending_jobs = 2
		bridge.job_queue_policy = policy
		assert(bridge.execute("received = []"))
		var jobs: Array[PythonJob] = []
		var completed_ids := []
		for i in 5:
			var item := bridge.call_async("received.append", [i])
			item.completed.connect(func(): completed_ids.append(i), CONNECT_ONE_SHOT)
			jobs.append(item)
		assert(bridge.is_busy() and bridge.pending_job_count() == expected[policy].size() - 1)
		assert(bridge.dropped_job_count() == 5 - expected[policy].size())
		for i in jobs.size():
			var job := jobs[i]
			if not job.is_completed():
				await job.completed
			assert(job.is_dropped() == (i not in expected[policy]))
			assert(job.is_success() == (i in expected[policy]))
			if job.is_dropped():
				assert(job.is_cancelled() == (policy != PythonBridge.QUEUE_ALL))
				assert(job.result() == null and not job.error_message().is_empty())
		completed_ids.sort()
		assert(completed_ids == [0, 1, 2, 3, 4])
		assert(bridge.get_var("received").as_array() == expected[policy])
		assert(not bridge.is_busy() and bridge.memory_stats().pending_jobs == 0)
	print("PASS bounded job policies and completion delivery")
