extends SceneTree

# Run with a 60 FPS headless editor. Timings exclude array construction.
var py := PythonBridge.new()
var latency: Array[int] = []
var last_id := -1
var delivered := 0
var clock_offset := 0
var frames := 0
var failed := false

func _initialize():
	run.call_deferred()

func check(ok: bool, label: String) -> bool:
	if not ok:
		failed = true
		printerr("FAIL ", label, " ", py.last_traceback())
		quit(1)
	return ok

func percentile(samples: Array[int], fraction: float) -> int:
	samples.sort()
	return samples[ceili(samples.size() * fraction) - 1]

func measure(shape: String, points: bool, n: int) -> bool:
	var kind := "float32" if points else "uint8"
	var obj := py.evaluate_object("np.ones(" + shape + ", dtype=np." + kind + ")")
	if not check(obj != null, "allocation"): return false
	var address := obj.get_attr("ctypes").get_attr("data").as_int()
	var acquire: Array[int] = []
	var copies: Array[int] = []
	var size := 0
	for i in n + 1:
		var t := Time.get_ticks_usec()
		var view := obj.as_buffer()
		var acquired := Time.get_ticks_usec() - t
		if not check(view != null and view.address() == address, "shared address"): return false
		size = view.size()
		t = Time.get_ticks_usec()
		var copied: int
		if points:
			var vertices := view.copy_vector3()
			copied = Time.get_ticks_usec() - t
			if not check(vertices.size() * 12 == size and vertices[-1] == Vector3.ONE, "point copy"): return false
		else:
			var image := view.to_image(Image.FORMAT_RGB8)
			copied = Time.get_ticks_usec() - t
			if not check(image != null and image.get_width() * image.get_height() * 3 == size and image.get_pixel(0, 0).r8 == 1, "RGB copy"): return false
		if i > 0:
			acquire.append(acquired)
			copies.append(copied)
	print("STREAM ", JSON.stringify({"rss_with_input": py.call_object("process_rss").as_int(), "shape": shape, "bytes": size, "samples": n,
		"view_median_us": percentile(acquire, 0.5), "copy_median_us": percentile(copies, 0.5),
		"copy_p95_us": percentile(copies, 0.95)}))
	return true

func receive(seq: int, sent: int, pixels):
	var now := Time.get_ticks_usec()
	if not check(seq > last_id and OS.get_thread_caller_id() == OS.get_main_thread_id(), "delivery"): return
	last_id = seq
	delivered += 1
	latency.append(now - sent - clock_offset)
	if pixels != null:
		var img := (pixels as PythonBuffer).to_image(Image.FORMAT_RGB8)
		if not check(img != null and img.get_pixel(0, 0).r8 == seq % 256, "frame contents"): return

func stream(hz: int, images: bool) -> bool:
	last_id = -1
	delivered = 0
	latency.clear()
	var before: int = py.memory_stats().dropped_notifications
	var count := hz * 2 if hz else 1000
	var policy := PythonBridge.QUEUE_KEEP_LATEST if images else PythonBridge.QUEUE_DROP_OLDEST
	if not check(py.set_var("post", py.deferred_callable(receive, policy, 8, images)), "register"): return false
	var t := Time.get_ticks_usec()
	if not check(py.call_object("launch", [hz, count, images]) != null, "launch"): return false
	frames = 0
	while true:
		await process_frame
		frames += 1
		if failed or not check(Time.get_ticks_usec() - t < 15000000, "producer timeout"): return false
		if py.evaluate("thread.is_alive()") == "False": break
	# Let the engine drain submissions that raced with the final frame.
	await process_frame
	await process_frame
	var dropped: int = py.memory_stats().dropped_notifications - before
	if not check(py.evaluate("produced") == str(count) and delivered > 0 and delivered + dropped == count and last_id == count - 1 and py.memory_stats().pending_notifications == 0, "missing event"): return false
	var duration: float = py.evaluate_object("duration").as_float()
	print("STREAM ", JSON.stringify({"target_hz": hz, "images": images, "sent": count,
		"actual_hz": snappedf(count / duration, 0.1), "received": delivered, "policy_drops": dropped,
		"frames": frames, "median_us": percentile(latency, 0.5), "p95_us": percentile(latency, 0.95),
		"p99_us": percentile(latency, 0.99), "max_us": latency.back()}))
	return true

func run():
	if not check(py.execute("""
import numpy as np, time, threading, os
from run import rss
def process_rss():
    return rss(os.getpid())
def slow(i):
    time.sleep(0.033)
    return i
def launch(hz, count, images):
    global thread, produced, duration
    produced = 0
    duration = 0
    def produce():
        global produced, duration
        frame = np.ones((1080,1920,3), dtype=np.uint8) if images else None
        start = time.perf_counter()
        for i in range(count):
            if images:
                frame[0,0,0] = i % 256
            post(i, time.perf_counter_ns() // 1000, frame)
            produced += 1
            if hz:
                delay = start + (i + 1) / hz - time.perf_counter()
                if delay > 0:
                    time.sleep(delay)
        duration = time.perf_counter() - start
    thread = threading.Thread(target=produce)
    thread.start()
"""), "setup"): return
	print("STREAM ", JSON.stringify({"godot": Engine.get_version_info().string, "python": py.python_version(), "numpy": py.module_version("numpy")}))
	print("STREAM ", JSON.stringify({"rss_before": py.call_object("process_rss").as_int()}))
	for shape in ["(1080,1920,3)", "(2160,3840,3)"]:
		if not measure(shape, false, 30): return
	for shape in ["(1000000,3)", "(10000000,3)"]:
		if not measure(shape, true, 20): return
	if not check(py.memory_stats().live_buffers == 0, "buffer release"): return
	print("STREAM ", JSON.stringify({"rss_after_release": py.call_object("process_rss").as_int()}))
	var packed := PackedVector3Array()
	packed.resize(1000000)
	packed.fill(Vector3.ONE)
	var convert := py.evaluate_object("lambda a: np.frombuffer(a, dtype=np.float32).reshape(-1,3)")
	var timings: Array[int] = []
	for i in 101:
		var start := Time.get_ticks_usec()
		var result := convert.invoke([packed])
		var elapsed := Time.get_ticks_usec() - start
		if not check(result != null and result.as_buffer().read_at([-1, 2]) == 1, "packed input"): return
		if i: timings.append(elapsed)
	print("STREAM ", JSON.stringify({"packed_points": packed.size(), "to_numpy_median_us": percentile(timings, 0.5)}))
	var best := 1000000
	var timer := py.evaluate_object("lambda: time.perf_counter_ns() // 1000")
	for i in 50:
		var start := Time.get_ticks_usec()
		var stamp := timer.invoke().as_int()
		var elapsed := Time.get_ticks_usec() - start
		if elapsed < best:
			best = elapsed
			clock_offset = start + (elapsed >> 1) - stamp
	for hz in [30, 60, 120, 1000, 0]:
		if not await stream(hz, false): return
	for hz in [30, 60]:
		if not await stream(hz, true): return
	if not check(py.memory_stats().live_buffers == 0, "frame release"): return
	py.job_queue_policy = PythonBridge.QUEUE_KEEP_LATEST
	var jobs: Array[PythonJob] = []
	var peak := 0
	for i in 120:
		jobs.append(py.call_async("slow", [i]))
		peak = maxi(peak, py.pending_job_count())
		await process_frame
	var dropped_jobs := 0
	for job in jobs:
		if not job.is_completed(): await job.completed
	for i in jobs.size():
		var job := jobs[i]
		if job.is_dropped(): dropped_jobs += 1
		elif not check(job.is_success() and job.result().as_int() == i, "job contents"): return
	if not check(peak <= 1 and jobs[-1].is_success() and dropped_jobs == py.dropped_job_count(), "job backpressure"): return
	print("STREAM ", JSON.stringify({"jobs": jobs.size(), "dropped_jobs": dropped_jobs, "peak_pending": peak}))
	print("PASS streaming")
	quit(0)
