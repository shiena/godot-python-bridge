#include "python_bridge.hpp"
#include "gil.hpp"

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

void PythonBridge::publish(Py_buffer &next) {
    Ref<PythonBuffer> buffer;
    buffer.instantiate();
    buffer->view = next;
    current = buffer;
}

bool PythonBridge::fail() {
    PyObject *exc = PyErr_GetRaisedException();
    PyObject *msg = exc ? PyObject_Str(exc) : nullptr;
    const char *s = msg ? PyUnicode_AsUTF8(msg) : nullptr;
    error = s ? String::utf8(s) : String("Python error");
    Py_XDECREF(msg);
    Py_XDECREF(exc);
    PyErr_Clear();
    return false;
}

PyObject *PythonBridge::run(String code, int mode) {
    error = "";
    if (code.is_empty() && mode == Py_eval_input) {
        PyErr_SetString(PyExc_ValueError, "Empty expression");
        return nullptr;
    }
    return PyRun_String(code.utf8().get_data(), mode, scope, scope);
}

PyObject *PythonBridge::argument(const Variant &v, int depth) {
    if (depth > 32) {
        PyErr_SetString(PyExc_ValueError, "Nested argument exceeds depth limit");
        return nullptr;
    }
    switch (v.get_type()) {
        case Variant::NIL: Py_RETURN_NONE;
        case Variant::OBJECT: {
            auto *buffer = Object::cast_to<PythonBuffer>(static_cast<Object *>(v));
            if (buffer && buffer->view.obj) return Py_NewRef(buffer->view.obj);
            PyErr_SetString(PyExc_TypeError, "Expected an initialized PythonBuffer");
            return nullptr;
        }
        case Variant::BOOL: return PyBool_FromLong(bool(v));
        case Variant::INT: return PyLong_FromLongLong(int64_t(v));
        case Variant::FLOAT: return PyFloat_FromDouble(double(v));
        case Variant::STRING: {
            auto bytes = String(v).utf8();
            return PyUnicode_FromStringAndSize(bytes.get_data(), bytes.length());
        }
        case Variant::ARRAY: {
            Array a = v;
            PyObject *list = PyList_New(a.size());
            if (!list) return nullptr;
            for (int i = 0; i < a.size(); ++i) {
                PyObject *item = argument(a[i], depth + 1);
                if (!item) {
                    Py_DECREF(list);
                    return nullptr;
                }
                PyList_SET_ITEM(list, i, item);
            }
            return list;
        }
        default:
            PyErr_SetString(PyExc_TypeError, "Unsupported GDScript argument");
            return nullptr;
    }
}

bool PythonBridge::invoke(String function, Array args) {
    Gil lock;
    PyObject *fn = run(function, Py_eval_input);
    if (!fn) return fail();
    PyObject *tuple = PyTuple_New(args.size());
    if (!tuple) {
        Py_DECREF(fn);
        return fail();
    }
    for (int i = 0; i < args.size(); ++i) {
        PyObject *item = argument(args[i]);
        if (!item) {
            Py_DECREF(tuple);
            Py_DECREF(fn);
            return fail();
        }
        PyTuple_SET_ITEM(tuple, i, item);
    }
    PyObject *result = PyObject_CallObject(fn, tuple);
    Py_DECREF(tuple);
    Py_DECREF(fn);
    if (!result) return fail();
    Py_buffer next{};
    int status = PyObject_GetBuffer(result, &next, PyBUF_FORMAT | PyBUF_C_CONTIGUOUS);
    Py_DECREF(result);
    if (status < 0) return fail();

    // Accept only native numeric formats with a matching byte width.
    const char *fmt = next.format;
    if (fmt && (*fmt == '@' || *fmt == '=')) ++fmt;
    const char *types = "bBhHiIlLqQfd";
    const char *pos = fmt && fmt[0] && !fmt[1] ? std::strchr(types, fmt[0]) : nullptr;
    const size_t widths[] = {1,1,2,2,4,4,sizeof(long),sizeof(long),8,8,4,8};
    if (next.ndim != 1 || !pos || next.itemsize != Py_ssize_t(widths[pos - types])) {
        PyBuffer_Release(&next);
        error = "Expected a flat contiguous native integer or float32/float64 buffer";
        return false;
    }
    publish(next);
    return true;
}

void PythonBridge::_bind_methods() {
    ClassDB::bind_method(D_METHOD("with_gil", "callback"), &PythonBridge::with_gil);
    ClassDB::bind_method(D_METHOD("call_buffer", "function", "args"), &PythonBridge::call_buffer);
    ClassDB::bind_method(D_METHOD("current_buffer"), &PythonBridge::current_buffer);
    ClassDB::bind_method(D_METHOD("call_array", "function", "args"), &PythonBridge::call_array);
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
    static std::once_flag initialized;
    std::call_once(initialized, [] {
        if (!Py_IsInitialized()) {
            Py_InitializeEx(0);
            PyEval_SaveThread();
        }
    });
    Gil lock;
    scope = PyDict_New();
    if (scope) PyDict_SetItemString(scope, "__builtins__", PyEval_GetBuiltins());
}

PythonBridge::~PythonBridge() {
    Gil lock;
    Py_XDECREF(scope);
}

Variant PythonBridge::with_gil(Callable callback) {
    auto guard = enter();
    if (!guard) return Variant();
    if (!callback.is_valid()) {
        error = "Invalid callback";
        return Variant();
    }
    error = "";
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
    if (!guard) return false;
    Gil lock;
    PyObject *result = run(code, Py_file_input);
    if (!result) return fail();
    Py_DECREF(result);
    return true;
}

String PythonBridge::evaluate(String expression) {
    auto guard = enter();
    if (!guard) return {};
    Gil lock;
    PyObject *result = run(expression, Py_eval_input);
    PyObject *msg = result ? PyObject_Str(result) : nullptr;
    const char *s = msg ? PyUnicode_AsUTF8(msg) : nullptr;
    String value;
    if (s) value = String::utf8(s);
    else fail();
    Py_XDECREF(msg);
    Py_XDECREF(result);
    return value;
}

Ref<PythonBuffer> PythonBridge::current_buffer() const {
    auto guard = enter();
    if (!guard) return {};
    return current;
}

Ref<PythonBuffer> PythonBridge::call_buffer(String function, Array args) {
    auto guard = enter();
    if (!guard) return {};
    return invoke(function, args) ? current : Ref<PythonBuffer>();
}

bool PythonBridge::call_array(String function, Array args) {
    return call_buffer(function, args).is_valid();
}

bool PythonBridge::share(String expression) {
    auto guard = enter();
    if (!guard) return false;
    Gil lock;
    PyObject *obj = run(expression, Py_eval_input);
    if (!obj) return fail();
    Py_buffer next{};
    bool ok = PyByteArray_Check(obj) && PyObject_GetBuffer(obj, &next, PyBUF_WRITABLE) == 0;
    Py_DECREF(obj);
    if (!ok) {
        if (!PyErr_Occurred()) PyErr_SetString(PyExc_TypeError, "Expected bytearray");
        return fail();
    }
    publish(next);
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
