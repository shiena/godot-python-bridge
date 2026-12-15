extends RefCounted
## Conversion context for a single generated call. Never calls the original callable again.

var _py: PythonBridge
var _types: Dictionary
var _error := ""

func _init(py: PythonBridge, types: Dictionary) -> void:
	_py = py
	_types = types

func _fail(message: String) -> Variant:
	_error = message
	return null

func captured(execution: Dictionary, spec: Array) -> Dictionary:
	var report := execution.duplicate()
	var raw: PythonObject = report.get("result")
	report.ok = false
	report.value = null
	if raw == null:
		if not report.has("error"):
			report.error = _py.last_error()
			report.exception = _py.last_exception()
			report.traceback = _py.last_traceback()
		return report
	var value = decode(raw, spec)
	if not _error.is_empty() or not _py.last_error().is_empty():
		report.error = _error if not _error.is_empty() else _py.last_error()
		report.exception = _py.last_exception()
		report.traceback = _py.last_traceback()
		return report
	report.value = value
	report.ok = true
	return report

func value_or(raw: PythonObject, spec: Array, fallback: Variant) -> Variant:
	if raw == null:
		return fallback
	var value = decode(raw, spec)
	return fallback if _failed() else value

func decode(raw: PythonObject, spec: Array) -> Variant:
	if raw == null:
		return _fail("Missing Python value")
	var kind: String = spec[0]
	if kind == "PythonObject":
		return raw
	if kind == "union":
		var tag := raw.type_name()
		if not spec[1].has(tag):
			return _fail("No union alternative for " + tag)
		return decode(raw, spec[1][tag])
	if raw.is_none():
		if kind in ["?", "Variant", "void"]:
			return null
		return _fail("Unexpected None for " + kind)
	if kind == "?":
		return decode(raw, spec[1])
	if kind == "tuple" or kind == "list":
		if not raw.type_name() in ["tuple", "list"]:
			return _fail("Expected a tuple or list")
		var size := raw.length()
		if size < 0 or (kind == "tuple" and size != spec.size() - 1):
			return _fail("Unexpected sequence length for " + kind)
		var items := []
		for i in size:
			items.append(decode(raw.get_item(i), spec[i + 1 if kind == "tuple" else 1]))
			if _failed():
				return null
		return items
	if kind == "dict":
		if raw.type_name() != "dict":
			return _fail("Expected a dictionary")
		var items := {}
		for key in raw:
			if key.type_name() != "str":
				return _fail("Expected string keys")
			var name: String = key.as_string()
			items[name] = decode(raw.get_item(name), spec[1])
			if _failed():
				return null
		return items
	if kind in _types:
		return _types[kind].new(raw, _py)
	match kind:
		"float":
			return raw.as_float()
		"int":
			return raw.as_int()
		"bool":
			return raw.as_bool()
		"String":
			return raw.as_string()
		"Variant", "Array", "Dictionary":
			return raw.to_variant()
		"void":
			return null
	var buffer := raw.as_contiguous_buffer()
	if buffer == null:
		return _fail("Expected a buffer for " + kind)
	if kind == "PythonBuffer":
		return buffer
	var copied = buffer.call(spec[1])
	if copied.is_empty() and buffer.count() > 0:
		return _fail("Buffer shape or format does not match " + kind)
	return copied

func _failed() -> bool:
	return not _error.is_empty() or (_py != null and not _py.last_error().is_empty())
