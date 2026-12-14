#include "python_bridge.hpp"
#include "gil.hpp"
#include "packed_view.hpp"
#include "godot_proxy.hpp"
#include "python_object.hpp"
#include "python_job.hpp"
#include "python_deferred.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <cmath>
#include <cstring>

using namespace godot;

// Never block on another session while holding the interpreter lock.
std::unique_lock<std::recursive_mutex> PythonBridge::enter() const {
    std::unique_lock guard(session, std::defer_lock);
    if (Gil::depth) return std::unique_lock(session, std::try_to_lock);
    guard.lock();
    return guard;
}

Ref<PythonBuffer> PythonBridge::retain_buffer(const Py_buffer &next) {
    Ref<PythonBuffer> buffer;
    buffer.instantiate();
    buffer->view = next;
    buffer->stats = stats;
    ++stats->buffers;
    stats->bytes += next.len;
    return buffer;
}

void PythonBridge::clear_error() {
    error = "";
    exception.unref();
}

String PythonBridge::last_traceback() const {
    auto guard = enter();
    if (!guard) return "Bridge busy in another GIL scope";
    return exception.is_valid() ? exception->trace : error;
}

Ref<PythonException> PythonBridge::last_exception() const {
    auto guard = enter();
    return guard ? exception : Ref<PythonException>();
}

bool PythonBridge::fail() {
    PyObject *type, *exc, *traceback;
    py::PyErr_Fetch(&type, &exc, &traceback);
    if (type) py::PyErr_NormalizeException(&type, &exc, &traceback);
    exception.unref();
    if (type && exc) {
        exception.instantiate();
        py::Owned name(py::PyObject_GetAttrString(type, "__name__"));
        const char *n = name ? py::PyUnicode_AsUTF8AndSize(name.get(), nullptr) : nullptr;
        if (n) exception->name = String::utf8(n);
        py::PyErr_Clear();
        py::Owned module(py::PyImport_ImportModule("traceback"));
        py::Owned format(module ? py::PyObject_GetAttrString(module.get(), "format_exception") : nullptr);
        py::Owned none(py::Py_BuildValue(""));
        py::Owned lines(format && none ? py::PyObject_CallFunctionObjArgs(format.get(), type, exc,
                traceback ? traceback : none.get(), nullptr) : nullptr);
        py::Owned sep(lines ? py::PyUnicode_FromStringAndSize("", 0) : nullptr);
        py::Owned text(sep ? py::PyUnicode_Join(sep.get(), lines.get()) : nullptr);
        const char *utf8 = text ? py::PyUnicode_AsUTF8AndSize(text.get(), nullptr) : nullptr;
        if (utf8) exception->trace = String::utf8(utf8);
        py::PyErr_Clear();
    }
    py::Py_DecRef(type);
    py::Py_DecRef(traceback);
    PyObject *msg = exc ? py::PyObject_Str(exc) : nullptr;
    const char *s = msg ? py::PyUnicode_AsUTF8AndSize(msg, nullptr) : nullptr;
    error = s ? String::utf8(s) : String("Python error");
    if (exception.is_valid()) {
        exception->detail = error;
        if (exception->trace.is_empty()) exception->trace = error;
    }
    py::Py_DecRef(msg);
    py::Py_DecRef(exc);
    py::PyErr_Clear();
    return false;
}

void PythonBridge::clear_compiled_names() {
    std::vector<std::pair<String, PyObject *>> previous;
    previous.swap(compiled_names);
    for (const auto &entry : previous) py::Py_DecRef(entry.second);
}

void PythonBridge::set_cache_function_lookups(bool enabled) {
    auto guard = enter();
    if (!guard || !scope || enabled == cache_lookups) return;
    Gil gil;
    cache_lookups = enabled;
    if (!enabled) clear_compiled_names();
}

bool PythonBridge::get_cache_function_lookups() const {
    auto guard = enter();
    return guard && cache_lookups;
}

// Limit caching to short identifiers and dotted names. Never retain a resolved
// function here: module attributes and globals can change between calls.
static bool simple_name(const String &code) {
    if (code.length() > 256) return false;
    bool start = true;
    for (int i = 0; i < code.length(); ++i) {
        char32_t c = code[i];
        if (!start && c == '.') {
            start = true;
            continue;
        }
        if (c != '_' && !(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z') &&
                (start || c < '0' || c > '9')) return false;
        start = false;
    }
    return !start;
}

PyObject *PythonBridge::run(String code, int mode, bool lookup) {
    clear_error();
    if (code.is_empty() && mode == Py_eval_input) {
        py::PyErr_SetString(*py::PyExc_ValueError, "Empty expression");
        return nullptr;
    }
    const bool cache = lookup && cache_lookups && simple_name(code);
    PyObject *compiled = nullptr;
    if (cache) {
        for (const auto &entry : compiled_names) {
            if (entry.first == code) {
                compiled = entry.second;
                py::Py_IncRef(compiled);
                break;
            }
        }
    }
    if (!compiled) {
        compiled = py::Py_CompileString(code.utf8().get_data(), "<string>", mode);
        if (!compiled) return nullptr;
        if (cache && cache_lookups) {
            py::Py_IncRef(compiled);
            compiled_names.emplace_back(code, compiled);
            if (compiled_names.size() > 16) {
                auto *oldest = compiled_names.front().second;
                compiled_names.erase(compiled_names.begin());
                py::Py_DecRef(oldest);
            }
        }
    }
    PyObject *result = py::PyEval_EvalCode(compiled, scope, scope);
    py::Py_DecRef(compiled);
    return result;
}

PyObject *PythonBridge::argument(const Variant &v, int depth) {
    if (depth > 32) {
        py::PyErr_SetString(*py::PyExc_ValueError, "Nested argument exceeds depth limit");
        return nullptr;
    }
    switch (v.get_type()) {
        case Variant::NIL: return py::Py_BuildValue("");
        case Variant::OBJECT: {
            auto *object = Object::cast_to<PythonObject>(static_cast<Object *>(v));
            if (object && object->value) {
                py::Py_IncRef(object->value);
                return object->value;
            }
            auto *buffer = Object::cast_to<PythonBuffer>(static_cast<Object *>(v));
            if (buffer && buffer->view.obj) {
                py::Py_IncRef(buffer->view.obj);
                return buffer->view.obj;
            }
            return GodotProxy::create(this, v);
        }
        case Variant::CALLABLE:
        case Variant::SIGNAL:
            return GodotProxy::create(this, v);
        case Variant::VECTOR2: {
            Vector2 a = v;
            return py::Py_BuildValue("(dd)", a.x, a.y);
        }
        case Variant::VECTOR3: {
            Vector3 a = v;
            return py::Py_BuildValue("(ddd)", a.x, a.y, a.z);
        }
        case Variant::VECTOR4: {
            Vector4 a = v;
            return py::Py_BuildValue("(dddd)", a.x, a.y, a.z, a.w);
        }
        case Variant::QUATERNION: {
            Quaternion a = v;
            return py::Py_BuildValue("(dddd)", a.x, a.y, a.z, a.w);
        }
        case Variant::COLOR: {
            Color a = v;
            return py::Py_BuildValue("(dddd)", a.r, a.g, a.b, a.a);
        }
        case Variant::PACKED_INT32_ARRAY:
        case Variant::PACKED_INT64_ARRAY:
        case Variant::PACKED_BYTE_ARRAY:
        case Variant::PACKED_FLOAT32_ARRAY:
        case Variant::PACKED_FLOAT64_ARRAY:
        case Variant::PACKED_VECTOR3_ARRAY:
            return py::packed_view(v);
        case Variant::BOOL: return py::PyBool_FromLong(bool(v));
        case Variant::INT: return py::PyLong_FromLongLong(int64_t(v));
        case Variant::FLOAT: return py::PyFloat_FromDouble(double(v));
        case Variant::STRING_NAME:
        case Variant::STRING: {
            auto bytes = String(v).utf8();
            return py::PyUnicode_FromStringAndSize(bytes.get_data(), bytes.length());
        }
        case Variant::DICTIONARY: {
            Dictionary dict = v;
            py::Owned result(py::PyDict_New());
            if (!result) return nullptr;
            Array keys = dict.keys();
            for (int i = 0; i < keys.size(); ++i) {
                py::Owned key(argument(keys[i], depth + 1));
                if (!key) return nullptr;
                py::Owned item(argument(dict[keys[i]], depth + 1));
                if (!item || py::PyDict_SetItem(result.get(), key.get(), item.get()) < 0) return nullptr;
            }
            return result.release();
        }
        case Variant::ARRAY: {
            Array a = v;
            PyObject *list = py::PyList_New(a.size());
            if (!list) return nullptr;
            for (int i = 0; i < a.size(); ++i) {
                PyObject *item = argument(a[i], depth + 1);
                if (!item || py::PyList_SetItem(list, i, item) < 0) {
                    py::Py_DecRef(list);
                    return nullptr;
                }
            }
            return list;
        }
        default:
            py::PyErr_SetString(*py::PyExc_TypeError, "Unsupported GDScript argument");
            return nullptr;
    }
}

Ref<PythonObject> PythonBridge::wrap(PyObject *owned) {
    if (!owned) {
        fail();
        return {};
    }
    Ref<PythonObject> result;
    result.instantiate();
    result->bridge = Ref<PythonBridge>(this);
    result->value = owned;
    ++stats->objects;
    return result;
}

Ref<PythonObject> PythonBridge::import_module(String name) {
    auto guard = enter();
    if (!guard || !scope) return {};
    Gil lock;
    clear_error();
    return wrap(py::PyImport_ImportModule(name.utf8().get_data()));
}

Ref<PythonObject> PythonBridge::create_scope(Dictionary values) {
    auto guard = enter();
    if (!guard || !scope) return {};
    Gil lock;
    clear_error();
    py::Owned types(py::PyImport_ImportModule("types"));
    py::Owned constructor(types ? py::PyObject_GetAttrString(types.get(), "SimpleNamespace") : nullptr);
    py::Owned result(constructor ? py::PyObject_CallObject(constructor.get(), nullptr) : nullptr);
    if (!result) return wrap(nullptr);
    Array keys = values.keys();
    for (int i = 0; i < keys.size(); ++i) {
        if (keys[i].get_type() != Variant::STRING && keys[i].get_type() != Variant::STRING_NAME) {
            error = "Scope keys must be strings";
            return {};
        }
        py::Owned item(argument(values[keys[i]]));
        if (!item || py::PyObject_SetAttrString(result.get(), String(keys[i]).utf8().get_data(), item.get()) < 0)
            return wrap(nullptr);
    }
    return wrap(result.release());
}

Ref<PythonObject> PythonBridge::get_function(String expression) {
    auto guard = enter();
    if (!guard || !scope) return {};
    Gil gil;
    py::Owned fn(run(expression, Py_eval_input, true));
    if (fn && !py::PyCallable_Check(fn.get())) {
        py::PyErr_SetString(*py::PyExc_TypeError, "Expected a Python callable");
        fail();
        return {};
    }
    return wrap(fn.release());
}

Ref<PythonObject> PythonBridge::evaluate_object(String expression) {
    auto guard = enter();
    if (!guard || !scope) return {};
    Gil lock;
    return wrap(run(expression, Py_eval_input));
}

PyObject *PythonBridge::call(PyObject *fn, const Array &args, const Dictionary &kwargs) {
    py::Owned tuple(py::PyTuple_New(args.size()));
    if (!tuple) return nullptr;
    for (int i = 0; i < args.size(); ++i) {
        PyObject *item = argument(args[i]);
        if (!item || py::PyTuple_SetItem(tuple.get(), i, item) < 0) return nullptr;
    }
    if (kwargs.is_empty()) return py::PyObject_CallObject(fn, tuple.get());
    py::Owned keywords(argument(kwargs));
    return keywords ? py::PyObject_Call(fn, tuple.get(), keywords.get()) : nullptr;
}

Ref<PythonObject> PythonBridge::call_object(String function, Array args, Dictionary kwargs) {
    auto guard = enter();
    if (!guard || !scope) return {};
    Gil lock;
    py::Owned fn(run(function, Py_eval_input, true));
    return wrap(fn ? call(fn.get(), args, kwargs) : nullptr);
}

bool PythonBridge::invoke(String function, Array args, Dictionary kwargs) {
    Gil lock;
    py::Owned fn(run(function, Py_eval_input, true));
    py::Owned result(fn ? call(fn.get(), args, kwargs) : nullptr);
    if (!result) return fail();
    auto buffer = buffer_from(result.get(), true);
    if (buffer.is_null()) return false;
    current = buffer;
    return true;
}

Ref<PythonBuffer> PythonBridge::buffer_from(PyObject *value, bool flat, bool report) {
    Py_buffer next{};
    if (py::PyObject_GetBuffer(value, &next, PyBUF_FORMAT | PyBUF_C_CONTIGUOUS) < 0) {
        if (report) fail();
        else py::PyErr_Clear();
        return {};
    }

    // Accept only native numeric formats with a matching byte width.
    const char *fmt = next.format;
    if (fmt && (*fmt == '@' || *fmt == '=')) ++fmt;
    const char *types = "bBhHiIlLqQfd";
    const char *pos = fmt && fmt[0] && !fmt[1] ? std::strchr(types, fmt[0]) : nullptr;
    const size_t widths[] = {1,1,2,2,4,4,sizeof(long),sizeof(long),8,8,4,8};
    if ((flat && next.ndim != 1) || !pos || next.itemsize != Py_ssize_t(widths[pos - types])) {
        py::PyBuffer_Release(&next);
        if (!report) return {};
        error = "Expected a contiguous native numeric buffer";
        if (flat) error += " with one dimension";
        return {};
    }
    return retain_buffer(next);
}

bool PythonBridge::set_var(String name, Variant value) {
    auto guard = enter();
    if (!guard || !scope) return false;
    Gil lock;
    clear_error();
    py::Owned key(argument(name));
    if (!key) return fail();
    py::Owned item(argument(value));
    if (!item || py::PyDict_SetItem(scope, key.get(), item.get()) < 0) return fail();
    return true;
}

Ref<PythonObject> PythonBridge::get_var(String name) {
    auto guard = enter();
    if (!guard || !scope) return {};
    Gil lock;
    clear_error();
    py::Owned key(argument(name));
    return wrap(key ? py::PyObject_GetItem(scope, key.get()) : nullptr);
}

bool PythonBridge::has_var(String name) {
    auto guard = enter();
    if (!guard || !scope) return false;
    Gil lock;
    clear_error();
    py::Owned key(argument(name));
    int found = key ? py::PyDict_Contains(scope, key.get()) : -1;
    return found < 0 ? fail() : found != 0;
}

bool PythonBridge::remove_var(String name) {
    auto guard = enter();
    if (!guard || !scope) return false;
    Gil lock;
    clear_error();
    py::Owned key(argument(name));
    if (!key || py::PyDict_DelItem(scope, key.get()) < 0) return fail();
    return true;
}

void PythonBridge::_bind_methods() {
    ClassDB::bind_method(D_METHOD("check_requirements", "path"), &PythonBridge::check_requirements);
    ClassDB::bind_method(D_METHOD("check_packages", "requirements"), &PythonBridge::check_packages);
    ClassDB::bind_method(D_METHOD("check_imports", "names"), &PythonBridge::check_imports);
    ClassDB::bind_method(D_METHOD("installed_packages"), &PythonBridge::installed_packages);
    ClassDB::bind_method(D_METHOD("diagnostics", "redact_paths"), &PythonBridge::diagnostics, DEFVAL(true));
    ClassDB::bind_method(D_METHOD("get_function", "expression"), &PythonBridge::get_function);
    ClassDB::bind_method(D_METHOD("set_cache_function_lookups", "enabled"), &PythonBridge::set_cache_function_lookups);
    ClassDB::bind_method(D_METHOD("get_cache_function_lookups"), &PythonBridge::get_cache_function_lookups);
    ADD_PROPERTY(PropertyInfo(Variant::BOOL, "cache_function_lookups"),
            "set_cache_function_lookups", "get_cache_function_lookups");
    ClassDB::bind_method(D_METHOD("memory_stats"), &PythonBridge::memory_stats);
    ClassDB::bind_method(D_METHOD("clear_buffer"), &PythonBridge::clear_buffer);
    ClassDB::bind_method(D_METHOD("clear_scope"), &PythonBridge::clear_scope);
    ClassDB::bind_method(D_METHOD("collect_garbage"), &PythonBridge::collect_garbage);
    ClassDB::bind_method(D_METHOD("call_async", "function", "args", "kwargs", "with_context"),
            &PythonBridge::call_async, DEFVAL(Array()), DEFVAL(Dictionary()), DEFVAL(false));
    ClassDB::bind_method(D_METHOD("pending_job_count"), &PythonBridge::pending_job_count);
    ClassDB::bind_method(D_METHOD("dropped_job_count"), &PythonBridge::dropped_job_count);
    ClassDB::bind_method(D_METHOD("is_busy"), &PythonBridge::is_busy);
    ClassDB::bind_method(D_METHOD("set_max_pending_jobs", "limit"), &PythonBridge::set_max_pending_jobs);
    ClassDB::bind_method(D_METHOD("get_max_pending_jobs"), &PythonBridge::get_max_pending_jobs);
    ClassDB::bind_method(D_METHOD("set_job_queue_policy", "policy"), &PythonBridge::set_job_queue_policy);
    ClassDB::bind_method(D_METHOD("get_job_queue_policy"), &PythonBridge::get_job_queue_policy);
    ADD_PROPERTY(PropertyInfo(Variant::INT, "max_pending_jobs", PROPERTY_HINT_RANGE, "0,65536,1,or_greater"),
            "set_max_pending_jobs", "get_max_pending_jobs");
    ADD_PROPERTY(PropertyInfo(Variant::INT, "job_queue_policy", PROPERTY_HINT_ENUM, "All,Keep Latest,Drop Oldest,Drop Newest"),
            "set_job_queue_policy", "get_job_queue_policy");
    BIND_ENUM_CONSTANT(LOG_DEBUG);
    BIND_ENUM_CONSTANT(LOG_INFO);
    BIND_ENUM_CONSTANT(LOG_WARNING);
    BIND_ENUM_CONSTANT(LOG_ERROR);
    BIND_ENUM_CONSTANT(LOG_CRITICAL);
    ClassDB::bind_method(D_METHOD("enable_logging", "logger", "level", "capacity"), &PythonBridge::enable_logging,
            DEFVAL(String()), DEFVAL(LOG_DEBUG), DEFVAL(256));
    ClassDB::bind_method(D_METHOD("disable_logging"), &PythonBridge::disable_logging);
    ADD_SIGNAL(MethodInfo("log_received", PropertyInfo(Variant::INT, "level"),
            PropertyInfo(Variant::STRING, "logger"), PropertyInfo(Variant::STRING, "message")));
    BIND_ENUM_CONSTANT(QUEUE_ALL);
    BIND_ENUM_CONSTANT(QUEUE_KEEP_LATEST);
    BIND_ENUM_CONSTANT(QUEUE_DROP_OLDEST);
    BIND_ENUM_CONSTANT(QUEUE_DROP_NEWEST);
    ClassDB::bind_method(D_METHOD("deferred_callable", "callback", "policy", "capacity", "copy_args"),
            &PythonBridge::deferred_callable, DEFVAL(QUEUE_ALL), DEFVAL(64), DEFVAL(false));
    ClassDB::bind_method(D_METHOD("is_initialized"), &PythonBridge::is_initialized);
    ClassDB::bind_method(D_METHOD("python_version"), &PythonBridge::python_version);
    ClassDB::bind_method(D_METHOD("python_home"), &PythonBridge::python_home);
    ClassDB::bind_method(D_METHOD("python_library"), &PythonBridge::python_library);
    ClassDB::bind_method(D_METHOD("sys_path"), &PythonBridge::sys_path);
    ClassDB::bind_method(D_METHOD("platform"), &PythonBridge::platform);
    ClassDB::bind_method(D_METHOD("architecture"), &PythonBridge::architecture);
    ClassDB::bind_method(D_METHOD("runtime_info"), &PythonBridge::runtime_info);
    ClassDB::bind_method(D_METHOD("has_module", "name"), &PythonBridge::has_module);
    ClassDB::bind_method(D_METHOD("module_version", "name"), &PythonBridge::module_version);
    ClassDB::bind_method(D_METHOD("with_context", "manager", "callback"), &PythonBridge::with_context);
    ClassDB::bind_method(D_METHOD("last_exception"), &PythonBridge::last_exception);
    ClassDB::bind_method(D_METHOD("set_var", "name", "value"), &PythonBridge::set_var);
    ClassDB::bind_method(D_METHOD("get_var", "name"), &PythonBridge::get_var);
    ClassDB::bind_method(D_METHOD("has_var", "name"), &PythonBridge::has_var);
    ClassDB::bind_method(D_METHOD("remove_var", "name"), &PythonBridge::remove_var);
    ClassDB::bind_method(D_METHOD("last_traceback"), &PythonBridge::last_traceback);
    ClassDB::bind_method(D_METHOD("import_module", "name"), &PythonBridge::import_module);
    ClassDB::bind_method(D_METHOD("create_scope", "values"), &PythonBridge::create_scope, DEFVAL(Dictionary()));
    ClassDB::bind_method(D_METHOD("evaluate_object", "expression"), &PythonBridge::evaluate_object);
    ClassDB::bind_method(D_METHOD("call_object", "function", "args", "kwargs"), &PythonBridge::call_object, DEFVAL(Array()), DEFVAL(Dictionary()));
    ClassDB::bind_method(D_METHOD("with_gil", "callback"), &PythonBridge::with_gil);
    ClassDB::bind_method(D_METHOD("call_buffer", "function", "args", "kwargs"), &PythonBridge::call_buffer, DEFVAL(Array()), DEFVAL(Dictionary()));
    ClassDB::bind_method(D_METHOD("current_buffer"), &PythonBridge::current_buffer);
    ClassDB::bind_method(D_METHOD("call_array", "function", "args", "kwargs"), &PythonBridge::call_array, DEFVAL(Array()), DEFVAL(Dictionary()));
    ClassDB::bind_method(D_METHOD("count"), &PythonBridge::count);
    ClassDB::bind_method(D_METHOD("buffer_format"), &PythonBridge::buffer_format);
    ClassDB::bind_method(D_METHOD("read_number", "index"), &PythonBridge::read_number);
    ClassDB::bind_method(D_METHOD("execute", "code"), &PythonBridge::execute);
    ClassDB::bind_method(D_METHOD("evaluate", "expression"), &PythonBridge::evaluate);
    ClassDB::bind_method(D_METHOD("share", "expression"), &PythonBridge::share);
    ClassDB::bind_method(D_METHOD("address"), &PythonBridge::address);
    ClassDB::bind_method(D_METHOD("size"), &PythonBridge::size);
    ClassDB::bind_method(D_METHOD("read_byte", "index"), &PythonBridge::read_byte);
    ClassDB::bind_method(D_METHOD("write_byte", "index", "value"), &PythonBridge::write_byte);
    ClassDB::bind_method(D_METHOD("last_error"), &PythonBridge::last_error);
}

PythonBridge::PythonBridge() {
    error = py::initialize();
    if (error.is_empty()) initialized = replace_scope();
}

bool PythonBridge::clear_scope() {
    auto guard = enter();
    return guard && initialized && replace_scope();
}

bool PythonBridge::replace_scope() {
    Gil lock;
    py::Owned fresh(py::PyDict_New());
    if (!fresh || py::PyDict_SetItemString(fresh.get(), "__builtins__", py::PyEval_GetBuiltins()) < 0)
        return fail();
    auto *previous = scope;
    scope = fresh.release();
    clear_compiled_names();
    clear_error();
    if (previous) py::Py_DecRef(previous);
    return true;
}

bool PythonBridge::clear_buffer() {
    auto guard = enter();
    if (!guard || !scope) return false;
    current.unref();
    return true;
}

int64_t PythonBridge::collect_garbage() {
    auto guard = enter();
    if (!guard || !scope) return -1;
    Gil lock;
    return py::PyGC_Collect();
}

Dictionary PythonBridge::memory_stats() const {
    Dictionary result;
    result["live_objects"] = stats->objects.load();
    result["live_buffers"] = stats->buffers.load();
    result["retained_buffer_bytes"] = stats->bytes.load();
    result["dropped_jobs"] = dropped_job_count();
    result["pending_jobs"] = stats->pending_jobs.load();
    result["active_jobs"] = stats->active_jobs.load();
    result["pending_notifications"] = stats->pending_notifications.load();
    result["undeliverable_notifications"] = stats->undeliverable_notifications.load();
    result["dropped_notifications"] = stats->dropped_notifications.load();
    return result;
}

PythonBridge::~PythonBridge() {
    if (!scope) return;
    Gil lock;
    clear_compiled_names();
    if (!remove_handler()) py::PyErr_Clear();
    // Python functions can keep the entire globals dictionary alive in a cycle.
    for (auto &slot : notifications) {
        if (auto owner = slot.lock()) owner->unref();
    }
    py::Py_DecRef(scope);
}

Variant PythonBridge::with_gil(Callable callback) {
    auto guard = enter();
    if (!guard || !scope) return Variant();
    clear_error();
    if (!callback.is_valid()) {
        error = "Invalid callback";
        return Variant();
    }
    Gil lock;
    return callback.call();
}

String PythonBridge::last_error() const {
    auto guard = enter();
    if (!guard) return "Bridge busy in another GIL scope";
    return error;
}

bool PythonBridge::execute(String code) {
    auto guard = enter();
    if (!guard || !scope) return false;
    Gil lock;
    PyObject *result = run(code, Py_file_input);
    if (!result) return fail();
    py::Py_DecRef(result);
    return true;
}

String PythonBridge::evaluate(String expression) {
    auto guard = enter();
    if (!guard || !scope) return {};
    Gil lock;
    PyObject *result = run(expression, Py_eval_input);
    PyObject *msg = result ? py::PyObject_Str(result) : nullptr;
    const char *s = msg ? py::PyUnicode_AsUTF8AndSize(msg, nullptr) : nullptr;
    String value;
    if (s) value = String::utf8(s);
    else fail();
    if (exception.is_valid()) {
        exception->detail = error;
        if (exception->trace.is_empty()) exception->trace = error;
    }
    py::Py_DecRef(msg);
    py::Py_DecRef(result);
    return value;
}

Ref<PythonBuffer> PythonBridge::current_buffer() const {
    auto guard = enter();
    if (!guard) return {};
    return current;
}

Ref<PythonBuffer> PythonBridge::call_buffer(String function, Array args, Dictionary kwargs) {
    auto guard = enter();
    if (!guard || !scope) return {};
    return invoke(function, args, kwargs) ? current : Ref<PythonBuffer>();
}

bool PythonBridge::call_array(String function, Array args, Dictionary kwargs) {
    return call_buffer(function, args, kwargs).is_valid();
}

bool PythonBridge::share(String expression) {
    auto guard = enter();
    if (!guard || !scope) return false;
    Gil lock;
    PyObject *obj = run(expression, Py_eval_input);
    if (!obj) return fail();
    Py_buffer next{};
    bool ok = py::PyType_IsSubtype(Py_TYPE(obj), py::PyByteArray_Type) && py::PyObject_GetBuffer(obj, &next, PyBUF_WRITABLE) == 0;
    py::Py_DecRef(obj);
    if (!ok) {
        if (!py::PyErr_Occurred()) py::PyErr_SetString(*py::PyExc_TypeError, "Expected bytearray");
        return fail();
    }
    current = retain_buffer(next);
    return true;
}

int64_t PythonBridge::count() const {
    auto buffer = current_buffer();
    return buffer.is_valid() ? buffer->count() : 0;
}

String PythonBridge::buffer_format() const {
    auto buffer = current_buffer();
    return buffer.is_valid() ? buffer->buffer_format() : String();
}

double PythonBridge::read_number(int64_t index) const {
    auto buffer = current_buffer();
    return buffer.is_valid() ? buffer->read_number(index) : NAN;
}

int64_t PythonBridge::address() const {
    auto buffer = current_buffer();
    return buffer.is_valid() ? buffer->address() : 0;
}

int64_t PythonBridge::size() const {
    auto buffer = current_buffer();
    return buffer.is_valid() ? buffer->size() : 0;
}

int64_t PythonBridge::read_byte(int64_t index) const {
    auto buffer = current_buffer();
    return buffer.is_valid() ? buffer->read_byte(index) : -1;
}

bool PythonBridge::write_byte(int64_t index, int64_t value) {
    auto buffer = current_buffer();
    return buffer.is_valid() ? buffer->write_byte(index, value) : false;
}

Variant PythonBridge::with_context(const Ref<PythonObject> &manager, Callable callback) {
    auto guard = enter();
    if (!guard || !scope) return {};
    clear_error();
    if (manager.is_null() || manager->bridge.ptr() != this || !callback.is_valid()) {
        error = "Expected a context manager from this bridge and a valid callback";
        return {};
    }
    Gil lock;
    py::Owned exit_fn(py::PyObject_GetAttrString(manager->value, "__exit__"));
    py::Owned enter_fn(exit_fn ? py::PyObject_GetAttrString(manager->value, "__enter__") : nullptr);
    if (!enter_fn) {
        fail();
        return {};
    }
    auto resource = wrap(py::PyObject_CallObject(enter_fn.get(), nullptr));
    if (resource.is_null()) return {};
    Variant result = callback.call(resource);
    // GDScript callbacks return normally; bridge failures are reported separately.
    py::Owned none(py::Py_BuildValue(""));
    py::Owned exit_result(py::PyObject_CallFunctionObjArgs(exit_fn.get(), none.get(), none.get(), none.get(), nullptr));
    if (!exit_result) {
        fail();
        return {};
    }
    return result;
}
