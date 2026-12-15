class_name PythonWrapperGenerator
extends RefCounted
## Generates GDScript wrappers for public Python module functions and selected classes.

## Reason for the last generation failure.
var last_error := ""

func _fail(message: String) -> String:
	last_error = message
	return ""

func _reserved(id: String) -> bool:
	var words := "if elif else for while match when break continue pass return class class_name extends is in as self signal func static const enum var breakpoint preload await yield assert void true false null super trait namespace abstract and or not PI TAU INF NAN"
	return not id.is_valid_identifier() or ClassDB.class_has_method("RefCounted", id) or id in words.split(" ")

## Emit module and function docstrings as Godot documentation comments.
var documentation := true

func _comments(doc: String, params := "") -> String:
	if not documentation or doc.is_empty():
		return ""
	var lines := doc.replace("\r", "\n").split("\n")
	var section := ""
	var result := ""
	for i in lines.size():
		var line := lines[i].strip_edges()
		if line in ["Args:", "Arguments:", "Parameters:", "Returns:", "Raises:"]:
			section = line.trim_suffix(":")
		elif i + 1 < lines.size() and lines[i + 1].begins_with("---"):
			section = line
		elif line.begins_with("---"):
			continue
		elif line.begins_with(":return:") or line.begins_with(":returns:"):
			line = "Returns: " + line.get_slice(":", 2).strip_edges()
		elif line.begins_with(":raises "):
			line = "Raises " + line.trim_prefix(":raises ")
		elif line.begins_with(":param ") or section in ["Args", "Arguments", "Parameters"]:
			line = line.trim_prefix(":param ")
			var key := line.get_slice(":", 0).strip_edges().get_slice(" ", 0)
			if ":" in line and key.is_valid_identifier() and (key + ": ") in params:
				line = "[param " + key + "]" + line.substr(key.length())
		result += "##" + ("" if line.is_empty() else " " + line) + "\n"
	return result

## Set [code]"captured": true[/code] for a method returning ok, value and the original capture.
## Set [code]"async": true[/code] on a worker-safe function to add an async method returning [PythonJob].
## Per-function overrides keyed by Python name. Only listed functions are exported when nonempty.
var functions: Dictionary = {}

## Python class names to expose as nested wrappers. Use new_class_name() on the module
## wrapper to construct an instance and python_object() to access its underlying object.
var classes: Array = []
## Named result types for convert_name(execution). Accepts Python annotation strings.
var converters: Dictionary = {}
## Explicit read-only attribute mappings by class. Names outside classes create structural wrappers.
var fields: Dictionary = {}
var _registered: Array = []
var _current_class: String

func _wrapper_name(module_name: String) -> String:
	var id := module_name.replace(".", "_").to_pascal_case()
	return id + "Module" if id in _registered else id

## Reads module, output, functions, classes, fields, converters and documentation. Returns the generated path.
## With [param check], fails if the script is absent or outdated without writing a file.
## The editor menu and generate.gd also support a runtime configuration before initialization.
func generate_config(py: PythonBridge, path: String, check := false) -> String:
	var settings = JSON.parse_string(FileAccess.get_file_as_string(path))
	if not settings is Dictionary or not settings.get("module") is String or not settings.get("output") is String or not settings.get("functions", {}) is Dictionary:
		return _fail("Invalid wrapper configuration: " + path)
	if not settings.get("documentation", true) is bool:
		return _fail("Expected a boolean documentation option")
	if not settings.get("classes", []) is Array:
		return _fail("Expected an array of class names")
	if not settings.get("converters", {}) is Dictionary or not settings.get("fields", {}) is Dictionary:
		return _fail("Expected dictionaries for converters and fields")
	converters = settings.get("converters", {})
	fields = settings.get("fields", {})
	classes = settings.get("classes", [])
	documentation = settings.get("documentation", true)
	functions = settings.get("functions", {})
	return generate_module(py, settings.module, settings.output, check)

const COPIES := {"PackedByteArray": "copy_bytes", "PackedFloat32Array": "copy_float32",
	"PackedFloat64Array": "copy_float64", "PackedInt32Array": "copy_int32",
	"PackedInt64Array": "copy_int64", "PackedVector3Array": "copy_vector3"}

const TYPES := {"int": "int", "bool": "bool", "float": "float", "str": "String",
	"list": "Array", "dict": "Dictionary", "None": "void"}

func _literal(value: String) -> String:
	if value in ["True", "False"]:
		return value.to_lower()
	if value == "None":
		return "null"
	if value.is_valid_float():
		return value
	if value.length() >= 2 and value[0] in ["'", '"'] and not "\\" in value:
		return JSON.stringify(value.substr(1, value.length() - 2))
	return ""

# Split only at top level so nested tuples, dictionaries and unions stay intact.
func _split(text: String, separator: String) -> Array:
	var parts := []
	var depth := 0
	var start := 0
	for i in text.length():
		if text[i] == "[":
			depth += 1
		elif text[i] == "]":
			depth -= 1
		elif depth == 0 and text[i] == separator:
			parts.append(text.substr(start, i - start).strip_edges())
			start = i + 1
	parts.append(text.substr(start).strip_edges())
	return parts

func _spec(text: String, strict := false) -> Array:
	text = text.strip_edges()
	if text.begins_with("ForwardRef(") and text.ends_with(")"):
		text = text.trim_prefix("ForwardRef(").trim_suffix(")")
	if text.length() >= 2 and text[0] in ["'", '"'] and text[-1] == text[0]:
		text = text.substr(1, text.length() - 2)
	var parts := _split(text, "|")
	var base := text.get_slice("[", 0).trim_prefix("typing.")
	if parts.size() == 1 and text.ends_with("]") and "[" in text:
		var start := text.find("[") + 1
		var args := _split(text.substr(start, text.length() - start - 1), ",")
		if base == "Optional" and args.size() == 1:
			return ["?", _spec(args[0], strict)]
		if base == "Union":
			parts = args
		elif base in ["tuple", "Tuple"] and not "..." in args:
			var sequence := ["tuple"]
			for arg in args:
				sequence.append(_spec(arg, strict))
			return sequence
		elif base in ["list", "List"] and args.size() == 1:
			return ["list", _spec(args[0], strict)]
		elif base in ["dict", "Dict"] and args.size() == 2 and args[0] == "str":
			return ["dict", _spec(args[1], strict)]
	for i in parts.size():
		if parts[i] in ["NoneType", "types.NoneType"]:
			parts[i] = "None"
	if parts.size() == 2 and "None" in parts:
		parts.erase("None")
		return ["?", _spec(parts[0], strict)]
	if parts.size() > 1:
		var alternatives := {}
		for part in parts:
			var branch := _spec(part, strict)
			var kind: String = branch[0]
			var tag: String = {"String": "str", "void": "NoneType"}.get(kind, kind)
			if tag in alternatives or (not kind in _registered and not kind in ["int", "float", "bool", "String", "void", "tuple", "list", "dict"]):
				if strict:
					_fail("Ambiguous or unsupported union: " + text)
				return ["Variant"]
			alternatives[tag] = branch
		return ["union", alternatives]
	if text in COPIES:
		return [text, COPIES[text]]
	if text in ["Variant", "PythonObject", "PythonBuffer", "Array", "Dictionary", "String", "void"]:
		return [text]
	var kind := _simple_type(text)
	if strict and kind == "Variant":
		_fail("Unsupported conversion: " + text)
	return [kind]

func _hint(spec: Array) -> String:
	match spec[0]:
		"union":
			return "Variant"
		"?":
			var inner := _hint(spec[1])
			return inner if inner in _registered or inner in ["PythonObject", "PythonBuffer"] else "Variant"
		"tuple", "list":
			return "Array"
		"dict":
			return "Dictionary"
	return spec[0]

func _type(annotation: String) -> String:
	return _hint(_spec(annotation))

func _context() -> String:
	var entries := []
	for id in _registered:
		entries.append(JSON.stringify(id) + ": " + id)
	return 'preload("res://addons/python_bridge/wrapper_conversion.gd").new(_py, {%s})' % ", ".join(entries)

func _converter(id: String, spec: Array) -> String:
	if not id.is_valid_identifier():
		return _fail("Invalid converter name: " + id)
	var source := ""
	if documentation:
		source += "## Converts an existing capture without repeating the call. Check ok before reading value.\n"
	source += "func convert_%s(execution: Dictionary) -> Dictionary:\n" % id
	source += "\treturn %s.captured(execution, %s)\n" % [_context(), JSON.stringify(spec)]
	return source

func _simple_type(annotation: String) -> String:
	if annotation.length() >= 2 and annotation[0] in ["'", '"'] and annotation[-1] == annotation[0]:
		annotation = annotation.substr(1, annotation.length() - 2)
	if not _current_class.is_empty() and annotation in ["Self", "typing.Self"]:
		return _current_class
	var local := annotation.rsplit(".", true, 1)[-1]
	if local in _registered:
		return local
	if annotation.begins_with("numpy.ndarray") or annotation.begins_with("np.ndarray") or annotation.begins_with("npt.NDArray"):
		return "PythonBuffer"
	return TYPES.get(annotation, "Variant")

func _unwrap(id: String, hint: String) -> String:
	if hint in _registered:
		return "(%s.python_object() if %s != null else null)" % [id, id]
	return id

func _arguments(sig: Dictionary, overrides: Dictionary) -> Array:
	var generic := ["args: Array = [], kwargs: Dictionary = {}", "args", "kwargs"]
	if not sig.available:
		return generic
	var params := []
	var args := []
	var kwargs := []
	var optional := false
	for p in sig.parameters:
		if p.kind in ["VAR_POSITIONAL", "VAR_KEYWORD"] or (optional and not p.has_default):
			return generic
		var id: String = p.name
		if _reserved(id) or id in ["_module", "_py", "_result", "_buffer", "_fn"]:
			id = "arg_" + id
		var hint: String = overrides.get(p.name, _type(p.annotation))
		var suffix := ""
		if p.has_default:
			optional = true
			var literal := _literal(p.default)
			if literal.is_empty():
				return generic
			if literal == "null" and not hint in _registered:
				hint = "Variant"
			suffix = " = " + literal
		params.append(id + ": " + hint + suffix)
		id = _unwrap(id, hint)
		if p.kind == "KEYWORD_ONLY":
			kwargs.append(JSON.stringify(p.name) + ": " + id)
		else:
			args.append(id)
	return [", ".join(params), "[" + ", ".join(args) + "]", "{" + ", ".join(kwargs) + "}"]

func _body(hint: String, spec: Array = []) -> String:
	if not spec.is_empty() and spec[0] in ["?", "tuple", "list", "dict", "union"]:
		var fallback := "null"
		if hint == "Array":
			fallback = "[]"
		elif hint == "Dictionary":
			fallback = "{}"
		return "\treturn %s.value_or(_result, %s, %s)\n" % [_context(), JSON.stringify(spec), fallback]
	if hint in _registered:
		return "\treturn %s.new(_result, _py) if _result != null and not _result.is_none() else null\n" % hint
	if hint == "void":
		return ""
	if hint == "PythonObject":
		return "\treturn _result\n"
	if hint == "PythonBuffer":
		return "\treturn _result.as_contiguous_buffer() if _result != null else null\n"
	if hint in COPIES:
		return "\tvar _buffer := _result.as_contiguous_buffer() if _result != null else null\n\treturn _buffer.%s() if _buffer != null else %s()\n" % [COPIES[hint], hint]
	var fallback: String = {"Variant": "null", "String": '""', "int": "0", "float": "0.0",
		"bool": "false", "Array": "[]", "Dictionary": "{}"}.get(hint, "null")
	return "\treturn _result.to_variant() if _result != null else " + fallback + "\n"

func _method(row: Dictionary, module_name: String, receiver := "_module", method_id := "") -> String:
	var config = functions.get(row.name, {}) if method_id.is_empty() else {"rename": method_id}
	if not config is Dictionary or not config.get("parameters", {}) is Dictionary:
		return _fail("Invalid settings for " + row.name)
	var id = config.get("rename", row.name)
	if not id is String or not id.is_valid_identifier():
		return _fail("Invalid function name for " + row.name)
	if _reserved(id):
		id = "py_" + id
	var overrides: Dictionary = config.get("parameters", {})
	var names := []
	for param in row.signature.parameters:
		names.append(param.name)
	for key in overrides:
		if not key in names or (not overrides[key] in _registered and not overrides[key] in [
			"int", "float", "bool", "String", "Array", "Dictionary", "Variant", "PythonObject"]):
			return _fail("Invalid parameter mapping for " + row.name)
	var parts := _arguments(row.signature, overrides)
	var annotation: String = row.signature.return_annotation
	if not config.get("return", annotation) is String:
		return _fail("Invalid return type for " + row.name)
	var spec := _spec(config.get("return", annotation), config.has("return"))
	var hint := _hint(spec)
	if not last_error.is_empty():
		return ""
	var head := "func %s(%s) -> %s:\n" % [id, parts[0], hint]
	var call := receiver + ".invoke_method(%s, %s, %s)\n" % [JSON.stringify(row.name), parts[1], parts[2]]
	var source := head + "\t" + ("" if hint == "void" else "var _result := ") + call + _body(hint, spec)
	if not config.get("captured", false) is bool:
		return _fail("Expected boolean captured for " + row.name)
	if config.get("captured", false):
		source += "\n" + _converter(id, spec)
		source += "\nfunc %s_captured(%s) -> Dictionary:\n" % [id, parts[0]]
		source += "\tvar _fn := _module.get_attr(%s)\n" % JSON.stringify(row.name)
		source += "\treturn convert_%s(_fn.invoke_captured(%s, %s) if _fn != null else {})\n" % [id, parts[1], parts[2]]
	if not config.get("async", false) is bool:
		return _fail("Expected boolean async for " + row.name)
	if config.get("async", false):
		var target := "getattr(__import__(%s, fromlist=['__name__']), %s)" % [JSON.stringify(module_name), JSON.stringify(row.name)]
		if documentation:
			source += "\n## Queues [method %s] on a worker. Await [signal PythonJob.completed] before reading the result." % id
		source += "\nfunc %s_async(%s) -> PythonJob:\n" % [id, parts[0]]
		source += "\treturn _py.call_async(%s, %s, %s)\n" % [JSON.stringify(target), parts[1], parts[2]]
	return source

func _field(field: Dictionary) -> String:
	var id: String = field.name
	if _reserved(id) or id == "python_object":
		id = "py_" + id
	var spec := _spec(field.annotation, field.get("explicit", false))
	var hint := _hint(spec)
	var source := _comments(field.get("docstring", ""))
	source += "var %s: %s:\n" % [id, hint]
	source += "\tget:\n\t\tvar _result := _module.get_attr(%s)\n" % JSON.stringify(field.name)
	source += _body(hint, spec).indent("\t")
	if field.writable:
		source += "\tset(value):\n\t\t_module.set_attr(%s, %s)\n" % [JSON.stringify(field.name), _unwrap("value", hint)]
	else:
		source += '\tset(_value):\n\t\tpush_error("Read-only Python attribute: %s")\n' % field.name
	return source

func _class_source(module: PythonObject, id: String) -> String:
	var info := {"docstring": "", "fields": [], "properties": [], "methods": []}
	var outer := ""
	if id in classes:
		var cls := module.get_attr(id)
		if cls == null or not cls.is_python_class():
			return _fail("Expected a Python class: " + id)
		info = cls.describe()
		if not info.has("fields"):
			return _fail("Cannot inspect class: " + id)
		var parts := _arguments(info.signature, {})
		var factory := "new_" + id.to_snake_case()
		outer = "func %s(%s) -> %s:\n" % [factory, parts[0], id]
		outer += "\tvar _result := _module.invoke_method(%s, %s, %s)\n" % [JSON.stringify(id), parts[1], parts[2]]
		outer += _body(id)
	var inner := """var _module: PythonObject

var _py: PythonBridge

func _init(instance: PythonObject, py: PythonBridge = null) -> void:
	_module = instance
	_py = py

func python_object() -> PythonObject:
	return _module
"""
	var seen := {}
	var mappings = fields.get(id, {})
	if not mappings is Dictionary:
		return _fail("Invalid fields for " + id)
	for key in mappings:
		if not key is String or not key.is_valid_identifier() or key.begins_with("_") or not mappings[key] is String:
			return _fail("Invalid field on " + id)
		seen[key] = true
		inner += "\n" + _field({"name": key, "annotation": mappings[key], "explicit": true, "writable": false})
	for field in info.properties + info.fields:
		if not seen.has(field.name) and field.get("readable", true):
			seen[field.name] = true
			inner += "\n" + _field(field)
	for row in info.methods:
		if row.binding != "static" and row.signature.available:
			if row.signature.parameters.is_empty():
				continue
			row.signature.parameters.pop_front()
		var receiver := "_module"
		var method_id: String = row.name
		if row.binding != "instance":
			receiver += '.get_attr("%s")' % id
			method_id = id.to_snake_case() + "_" + method_id
		elif method_id == "python_object":
			method_id = "py_python_object"
		var method := _method(row, "", receiver, method_id)
		if not last_error.is_empty():
			return ""
		method = _comments(row.docstring, method.get_slice("\n", 0)) + method
		if row.binding == "instance":
			inner += "\n" + method
		else:
			outer += "\n" + method
	return _comments(info.docstring) + "class " + id + ":\n" + inner.indent("\t") + "\n" + outer

## Maps basic annotations and defaults. Variadic and unsupported signatures take args and kwargs.
## Previews the source. Importing a module runs its initialization code.
func render(py: PythonBridge, module_name: String) -> String:
	last_error = ""
	for part in module_name.split("."):
		if not part.is_valid_identifier():
			return _fail("Invalid module name: " + module_name)
	var module := py.import_module(module_name)
	if module == null:
		return _fail(py.last_traceback())
	_registered = classes.duplicate()
	for id in fields:
		if not id in _registered:
			_registered.append(id)
	var wrapper := _wrapper_name(module_name)
	if wrapper.is_empty() or ClassDB.class_exists(wrapper):
		return _fail("Invalid wrapper name: " + wrapper)
	var source := """# Generated by PythonBridge. Do not edit.
%sclass_name %s
extends RefCounted

var _py: PythonBridge
var _module: PythonObject

func _init(py: PythonBridge) -> void:
	_py = py
	_module = py.import_module("%s")
""" % [_comments(module.get_docstring()), wrapper, module_name]
	var seen := {}
	for id in _registered:
		if not id is String or _reserved(id) or id in seen or id == wrapper or ClassDB.class_exists(id) or id in ["Variant", "String", "Array", "Dictionary"] or id in COPIES:
			return _fail("Invalid or duplicate class: " + str(id))
		seen[id] = true
	for id in _registered:
		_current_class = id
		source += "\n" + _class_source(module, id)
		_current_class = ""
		if not last_error.is_empty():
			return ""
	for key in converters:
		if not key is String or not converters[key] is String:
			return _fail("Expected converter names and type strings")
		source += "\n" + _converter(key, _spec(converters[key], true))
		if not last_error.is_empty():
			return ""
	var rows := module.get_methods()
	if rows.is_empty() and _registered.is_empty() and converters.is_empty():
		return _fail("No public functions in " + module_name + " " + py.last_error())
	var missing := functions.keys()
	for row in rows:
		if not functions.is_empty() and not functions.has(row.name):
			continue
		missing.erase(row.name)
		var method := _method(row, module_name)
		if not last_error.is_empty():
			return ""
		if documentation:
			var fn := module.get_attr(row.name)
			if fn != null:
				method = _comments(fn.get_docstring(), method.get_slice("\n", 0)) + method
		source += "\n" + method
	if not missing.is_empty():
		return _fail("Unknown functions: " + str(missing))
	var script := GDScript.new()
	# A cached global class would collide with this temporary script.
	script.source_code = source.replace("class_name " + wrapper + "\n", "")
	if script.reload() != OK:
		return _fail("Cannot compile wrapper for " + module_name)
	return source

## Writes a generated script and returns its path, or an empty string on failure.
func generate_module(py: PythonBridge, module_name: String, output: String, check := false) -> String:
	var source := render(py, module_name)
	if source.is_empty():
		return ""
	var path := output.path_join(module_name.replace(".", "_") + ".gd")
	var wrapper := _wrapper_name(module_name)
	for entry in ProjectSettings.get_global_class_list():
		if entry["class"] == wrapper and entry.path != path:
			return _fail("Class already defined in " + entry.path)
	if check:
		if FileAccess.file_exists(path) and FileAccess.get_file_as_string(path) == source:
			return path
		return _fail("Missing or outdated wrapper: " + path)
	if FileAccess.file_exists(path):
		var old := FileAccess.get_file_as_string(path)
		if old == source:
			return path
		if not old.begins_with("# Generated by PythonBridge. Do not edit.\n"):
			return _fail("Refusing to overwrite " + path)
	if DirAccess.make_dir_recursive_absolute(output) != OK:
		return _fail("Cannot create " + output)
	var file := FileAccess.open(path, FileAccess.WRITE)
	if file == null:
		return _fail("Cannot write " + path)
	file.store_string(source)
	file.close()
	if FileAccess.get_file_as_string(path) != source:
		return _fail("Incomplete write: " + path)
	return path
