extends SceneTree

func _initialize():
	var py := PythonBridge.new()
	quit(1)
	print("CPython ", py.evaluate("__import__('sys').version.split()[0]"))
	assert(not py.execute("raise ValueError('テスト')"))
	assert(py.last_error() == "テスト")
	assert(not py.execute("if :"))
	assert(not py.last_error().is_empty())
	assert(py.evaluate("'日本語'") == "日本語")
	assert(py.execute("import ctypes; buf = bytearray(16)"))
	assert(py.share("buf"))
	assert(py.size() == 16)
	assert(py.address() != 0)
	assert(py.address() == int(py.evaluate("ctypes.addressof(ctypes.c_char.from_buffer(buf))")))
	assert(py.write_byte(0, 42))
	assert(py.evaluate("buf[0]") == "42")
	assert(py.execute("buf[1] = 255"))
	assert(py.read_byte(1) == 255)
	assert(not py.execute("buf.append(1)"))
	assert(not py.last_error().is_empty())
	assert(not py.share("bytes(4)"))
	assert(py.read_byte(1) == 255)
	assert(py.read_byte(-1) == -1 and not py.write_byte(16, 0))
	assert(py.execute("del buf"))
	assert(py.read_byte(0) == 42)
	assert(py.share("bytearray(2)"))
	print("PASS shared memory")
	assert(py.execute("""
import numpy as np
def make_array(values, scale, dtype, readonly):
    global ptr
    a = (np.asarray(values, dtype=dtype) * scale).ravel()
    a.flags.writeable = not readonly
    ptr = a.ctypes.data
    return a
"""), py.last_error())
	assert(py.call_array("make_array", [[[1, 2], [3, 4]], 1.5, "float32", true]), py.last_error())
	assert(py.address() == int(py.evaluate("ptr")))
	assert(py.count() == 4 and py.size() == 16 and py.buffer_format() == "f")
	assert(py.read_number(2) == 4.5 and is_nan(py.read_number(4)))
	assert(not py.write_byte(0, 1))
	assert(not py.call_array("np.zeros", [[2, 2]]))
	assert(not py.call_array("lambda: np.arange(8)[::2]", []))
	assert(not py.call_array("np.arange", [{}]))
	assert(not py.call_array("np.arange", [1, 4, 0]))
	assert(py.read_number(2) == 4.5)
	assert(py.call_array("np.arange", [3, 9, 2]))
	assert(py.count() == 3 and py.read_number(2) == 7)
	print("PASS NumPy ", py.evaluate("np.__version__"), " ", py.evaluate("np.__file__"))
	quit(0)
