extends SceneTree

func measure(buffer: PythonBuffer):
	var timings := []
	for run in 7:
		var start := Time.get_ticks_usec()
		var total := 0.0
		for i in 100000:
			total += buffer.read_number(i)
		timings.append(Time.get_ticks_usec() - start)
		assert(total == 4999950000.0)
	timings.sort()
	print("100k reads median us ", timings[3])

	timings.clear()
	for run in 7:
		var start := Time.get_ticks_usec()
		var data := buffer.copy_float32()
		timings.append(Time.get_ticks_usec() - start)
		assert(data.size() == 100000 and data[99999] == 99999.0)
	timings.sort()
	print("100k bulk copy median us ", timings[3])

func worker(py: PythonBridge, buffer: PythonBuffer):
	print("automatic")
	measure(buffer)
	print("with_gil")
	py.with_gil(measure.bind(buffer))

func _initialize():
	var py := PythonBridge.new()
	assert(py.execute("import numpy as np"))
	var buffer := py.call_buffer("lambda: np.arange(100000, dtype=np.float32)", [])
	var thread := Thread.new()
	assert(thread.start(worker.bind(py, buffer)) == OK)
	thread.wait_to_finish()
	quit()
