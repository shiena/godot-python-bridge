extends SceneTree

func _initialize():
	quit(1)
	var py := PythonBridge.new()
	var math_module := py.import_module("math")
	assert(math_module != null, py.last_traceback())
	assert(math_module.get_attr("sqrt").invoke([9]).as_float() == 3.0)
	var args := py.create_scope({"value": 41, "name": "日本語", "extra": null})
	assert(args.type_name() == "SimpleNamespace")
	assert(args.get_attr("name").as_string() == "日本語")
	assert(args.get_attr("extra").is_none())
	assert(args.set_attr("value", 42))
	assert(args.get_attr("value").as_int() == 42)
	assert(py.create_scope().set_attr("flag", true))
	assert(py.call_object("lambda d: d", [{"a": true}]).get_item("a").as_bool())
	assert(py.evaluate_object("(1, [2.5, 'a', None])").as_array() == [1, [2.5, "a", null]])
	assert(py.execute("""
import numpy as np
def process(args):
    return (args, np.arange(6, dtype=np.uint8).reshape(2, 3), None)
"""))
	var result := py.call_object("process", [args])
	assert(result.get_item(0).get_attr("value").as_int() == 42)
	assert(result.get_item(-1).is_none())
	var rgb := result.get_item(1).as_buffer()
	assert(rgb.ndim() == 2 and rgb.shape() == PackedInt64Array([2, 3]))
	assert(rgb.copy_bytes() == PackedByteArray([0, 1, 2, 3, 4, 5]))
	assert(py.call_object("lambda a: a", [rgb]).as_buffer().address() == rgb.address())
	assert(py.evaluate_object("np.arange(8)[::2]").as_buffer() == null)
	assert(not py.last_error().is_empty())
	assert(args.get_attr("missing") == null)
	assert("AttributeError" in py.last_traceback())
	assert(py.evaluate_object("lambda: 1/0").invoke() == null)
	assert("ZeroDivisionError" in py.last_traceback())
	assert("Traceback" in py.last_traceback())
	assert(result.get_item(9) == null)
	assert(result.get_item(2).is_none() and py.last_error().is_empty())
	assert(py.execute("""
import sys
streams = (sys.stdout, sys.stderr)
def log_message(fail):
    print("output")
    print("warning", file=sys.stderr)
    if fail:
        raise RuntimeError("failed")
    return 7
"""))
	var log_message := py.evaluate_object("log_message")
	var log := log_message.invoke_captured([false])
	assert(log.result.as_int() == 7 and log.stdout == "output\n" and log.stderr == "warning\n")
	log = log_message.invoke_captured([true])
	assert(log.result == null and log.stdout == "output\n" and "RuntimeError" in py.last_traceback())
	assert(py.evaluate_object("streams == (sys.stdout, sys.stderr)").as_bool())
	log_message = null
	assert(py.call_object("sorted", [[1, 3, 2]], {"reverse": true}).as_array() == [3, 2, 1])
	var items := py.call_object("dict", [], {"x": 1})
	assert(items.set_item("y", 2) and items.contains("y") and items.length() == 2)
	assert(items.del_item("x") and items.repr() == "{'y': 2}")
	assert(items.invoke_method("get", ["y"]).as_int() == 2)
	assert(args.has_attr("value") and args.del_attr("value") and not args.has_attr("value"))
	assert(py.last_error().is_empty())
	assert(py.call_buffer("np.zeros", [4], {"dtype": "float32"}).size() == 16)
	assert(py.call_array("np.ones", [3], {"dtype": "uint8"}))
	assert(py.evaluate_object("dict").invoke([], {"key": 9}).get_item("key").as_int() == 9)
	assert(py.evaluate_object("dict").invoke_captured([], {"k": 3}).result.contains("k"))
	assert(py.call_object("dict", [], {1: true}) == null)
	assert(py.set_var("data", {"nested": [1, {"flag": true}]}))
	assert(py.has_var("data") and py.get_var("data").as_dictionary().nested[1].flag)
	assert(py.get_var("data").is_instance(py.evaluate_object("dict")))
	assert(py.get_var("data").is_iterable() and py.evaluate_object("len").is_callable())
	assert(py.remove_var("data") and not py.has_var("data"))
	assert(py.get_var("data") == null)
	var saved := py.last_exception()
	assert(saved.type_name() == "KeyError" and "data" in saved.message())
	assert(py.evaluate_object("b'abc'").to_variant() == "abc".to_utf8_buffer())
	assert(py.last_exception() == null and "KeyError" in saved.traceback())
	assert(py.evaluate_object("np.arange(4)").to_variant().count() == 4)
	assert(py.evaluate_object("object()").to_variant() is PythonObject)
	assert(py.execute("cycle = []; cycle.append(cycle)"))
	assert(py.get_var("cycle").to_variant() == null and "depth" in py.last_error())
	var total := 0
	for item in py.evaluate_object("(i * i for i in range(4))"):
		total += item.as_int()
	assert(total == 14, py.last_error())
	var options := py.evaluate_object("[1, 2]")
	var pairs := 0
	for x in options:
		for y in options:
			pairs += x.as_int() * y.as_int()
	assert(pairs == 9)
	var stream := py.import_module("io").invoke_method("StringIO", ["text"])
	var text: String = py.with_context(stream, func(f): return f.invoke_method("read").as_string())
	assert(text == "text" and stream.get_attr("closed").as_bool())
	assert(py.set_var("vec", Vector3(1, 2, 3)))
	assert(py.get_var("vec").as_array() == [1.0, 2.0, 3.0])
	var packed := PackedFloat32Array([2, 4, 6])
	var view := py.call_object("lambda x: x", [packed])
	assert(view != null, py.last_error())
	assert(view.get_attr("readonly").as_bool())
	assert(view.as_buffer().address() == py.call_buffer("lambda x: x", [packed]).address())
	packed[0] = 42
	assert(view.as_buffer().read_number(0) == 2)
	assert(not view.set_item(1, 5.0))
	assert(py.call_buffer("lambda x: x", [PackedFloat64Array([1.25])]).read_number(0) == 1.25)
	assert(py.call_buffer("lambda x: x", [PackedVector3Array([Vector3.ONE])]).count() == 3)
	assert(py.call_buffer("lambda x: x", [PackedByteArray([7])]).read_byte(0) == 7)
	assert(py.call_buffer("lambda x: x", [PackedFloat32Array()]).size() == 0)
	check_buffers(py, rgb, view)
	view = null
	options = null
	stream = null
	items = null
	var worker := Thread.new()
	var sqrt := math_module.get_attr("sqrt")
	assert(worker.start(sqrt.invoke.bind([16])) == OK)
	var number: PythonObject = worker.wait_to_finish()
	assert(number.as_float() == 4.0)
	result = null
	args = null
	math_module = null
	sqrt = null
	py = null
	assert(number.as_float() == 4.0)
	number = null
	assert(rgb.read_number(5) == 5)
	print("PASS PythonObject, multidimensional buffers and tracebacks")
	quit(0)

func check_buffers(py: PythonBridge, rgb: PythonBuffer, view: PythonObject):
	assert(rgb.dtype() == "uint8" and rgb.itemsize() == 1)
	assert(rgb.strides() == PackedInt64Array([3, 1]))
	assert(rgb.read_at([1, -1]) == 5 and is_nan(rgb.read_at([2, 0])))
	assert(is_nan(rgb.read_at([1])) and not rgb.is_readonly())
	assert(view.as_buffer().is_readonly())
	var sliced := py.evaluate_object("np.arange(12, dtype='int32').reshape(3,4)[:,::2]")
	assert(sliced.as_buffer() == null)
	var dense := sliced.as_contiguous_buffer()
	assert(dense.shape() == PackedInt64Array([3, 2]))
	assert(dense.copy_int32() == PackedInt32Array([0, 2, 4, 6, 8, 10]))
	assert(dense.copy_int64().is_empty() and dense.copy_vector3().is_empty())
	var large := PackedInt64Array([9007199254740993, -2])
	assert(py.call_buffer("lambda a: a", [large]).copy_int64() == large)
	assert(py.call_buffer("lambda a: a", [dense.copy_int32()]).copy_int32() == dense.copy_int32())
	var points := py.evaluate_object("np.arange(6, dtype='float64').reshape(2,3)").as_buffer()
	assert(points.copy_float64()[5] == 5.0)
	assert(points.copy_vector3() == PackedVector3Array([Vector3(0, 1, 2), Vector3(3, 4, 5)]))
	var pixels := py.evaluate_object("np.arange(6, dtype='uint8').reshape(1,2,3)").as_buffer()
	var image := pixels.to_image(Image.FORMAT_RGB8)
	assert(image.get_size() == Vector2i(2, 1) and image.get_data() == pixels.copy_bytes())
	assert(pixels.to_image(Image.FORMAT_RGBA8) == null)
	assert(points.to_image(Image.FORMAT_RF) == null)
	print("PASS multidimensional indexing, typed copies and images")
