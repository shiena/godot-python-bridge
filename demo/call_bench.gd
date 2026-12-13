extends SceneTree

const COUNT := 16384
const WIDTH := 256
const ROUNDS := 9
const MODES := ["uncached", "compiled", "invoke", "batch"]
var py := PythonBridge.new()
var scalar: PythonObject
var batch: PythonObject
var chunks := []

func measure(mode: String) -> int:
	py.cache_function_lookups = mode == "compiled"
	var total := 0
	var start := Time.get_ticks_usec()
	match mode:
		"uncached", "compiled":
			for i in COUNT:
				total += py.call_object("scalar", [i]).as_int()
		"invoke":
			for i in COUNT:
				total += scalar.invoke([i]).as_int()
		"batch":
			for chunk in chunks:
				for value in batch.invoke([chunk]).as_array():
					total += value
	var elapsed := Time.get_ticks_usec() - start
	if total != (COUNT * (COUNT - 1) * 3 >> 1) + COUNT:
		printerr("FAIL checksum ", mode, " ", total)
		return -1
	return elapsed

func _initialize():
	quit(1)
	if not py.execute("""
def scalar(i):
    return 3 * i + 1
def batch(values):
    return [scalar(i) for i in values]
"""):
		printerr(py.last_traceback())
		return
	scalar = py.get_function("scalar")
	batch = py.get_function("batch")
	for i in range(0, COUNT, WIDTH):
		chunks.append(range(i, i + WIDTH))
	var times := {}
	for mode in MODES:
		times[mode] = []
		if measure(mode) < 0: return
	for trial in ROUNDS:
		for i in MODES.size():
			var mode: String = MODES[(trial + i) % MODES.size()]
			var elapsed := measure(mode)
			if elapsed < 0: return
			times[mode].append(elapsed)
	print("CALL ", JSON.stringify({"godot": Engine.get_version_info().string, "python": py.python_version(),
		"values": COUNT, "batch_size": WIDTH, "rounds": ROUNDS}))
	for mode in MODES:
		var samples: Array = times[mode]
		samples.sort()
		print("CALL ", JSON.stringify({"mode": mode, "median_us_per_item": samples[ROUNDS >> 1] / float(COUNT), "rounds_us": samples}))
	print("PASS four lookup modes")
	quit(0)
