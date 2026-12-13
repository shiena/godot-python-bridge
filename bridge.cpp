#include <Python.h>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <cstring>
#include <mutex>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <cmath>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/callable.hpp>

using namespace godot;

struct Gil {
    inline static thread_local unsigned depth = 0;
    PyGILState_STATE state{};
    Gil() {
        if (depth++ == 0) state = PyGILState_Ensure();
    }
    ~Gil() {
        if (--depth == 0) PyGILState_Release(state);
    }
    Gil(const Gil &) = delete;
    Gil &operator=(const Gil &) = delete;
};

class PythonBuffer : public RefCounted {
    GDCLASS(PythonBuffer, RefCounted)
    friend class PythonBridge;
    Py_buffer view{};
    mutable std::mutex data_mutex;

    template<class T> double load_number(int64_t i) const {
        T value;
        std::memcpy(&value, static_cast<const char *>(view.buf) + i * view.itemsize, sizeof(T));
        return static_cast<double>(value);
    }

protected:
    static void _bind_methods() {
        ClassDB::bind_method(D_METHOD("copy_float32"), &PythonBuffer::copy_float32);
        ClassDB::bind_method(D_METHOD("count"), &PythonBuffer::count);
        ClassDB::bind_method(D_METHOD("buffer_format"), &PythonBuffer::buffer_format);
        ClassDB::bind_method(D_METHOD("read_number", "index"), &PythonBuffer::read_number);
        ClassDB::bind_method(D_METHOD("address"), &PythonBuffer::address);
        ClassDB::bind_method(D_METHOD("size"), &PythonBuffer::size);
        ClassDB::bind_method(D_METHOD("read_byte", "index"), &PythonBuffer::read_byte);
        ClassDB::bind_method(D_METHOD("write_byte", "index", "value"), &PythonBuffer::write_byte);
    }

public:
    PackedFloat32Array copy_float32() const {
        PackedFloat32Array result;
        if (!view.format || !count() || view.format[std::strlen(view.format) - 1] != 'f')
            return result;
        if (result.resize(count()) != OK) return result;
        Gil lock;
        std::lock_guard guard(data_mutex);
        std::memcpy(result.ptrw(), view.buf, view.len);
        return result;
    }
    ~PythonBuffer() {
        if (view.obj) {
            Gil lock;
            PyBuffer_Release(&view);
        }
    }
    int64_t count() const { return view.itemsize ? view.len / view.itemsize : 0; }
    String buffer_format() const { return view.format ? String::utf8(view.format) : String("B"); }
    double read_number(int64_t index) const {
        if (index < 0 || index >= count()) return NAN;
        Gil lock;
        std::lock_guard guard(data_mutex);
        const char *fmt = view.format ? view.format : "B";
        switch (fmt[std::strlen(fmt) - 1]) {
            case 'b': return load_number<int8_t>(index);
            case 'B': return load_number<uint8_t>(index);
            case 'h': return load_number<int16_t>(index);
            case 'H': return load_number<uint16_t>(index);
            case 'i': return load_number<int32_t>(index);
            case 'I': return load_number<uint32_t>(index);
            case 'l': return load_number<long>(index);
            case 'L': return load_number<unsigned long>(index);
            case 'q': return load_number<int64_t>(index);
            case 'Q': return load_number<uint64_t>(index);
            case 'f': return load_number<float>(index);
            case 'd': return load_number<double>(index);
            default: return NAN;
        }
    }
    int64_t address() const { return reinterpret_cast<int64_t>(view.buf); }
    int64_t size() const { return view.len; }
    int64_t read_byte(int64_t index) const {
        if (index < 0 || index >= view.len) return -1;
        Gil lock;
        std::lock_guard guard(data_mutex);
        return static_cast<uint8_t *>(view.buf)[index];
    }
    bool write_byte(int64_t index, int64_t value) {
        if (view.readonly || index < 0 || index >= view.len || value < 0 || value > 255) return false;
        Gil lock;
        std::lock_guard guard(data_mutex);
        static_cast<uint8_t *>(view.buf)[index] = value;
        return true;
    }
};

class PythonBridge : public RefCounted {
    GDCLASS(PythonBridge, RefCounted)
    PyObject *scope = nullptr;
    mutable std::recursive_mutex session;

    // Never block on another session while holding the interpreter lock.
    std::unique_lock<std::recursive_mutex> enter() const {
        std::unique_lock guard(session, std::defer_lock);
        if (Gil::depth) return std::unique_lock(session, std::try_to_lock);
        guard.lock();
        return guard;
    }
    Ref<PythonBuffer> current;

    void publish(Py_buffer &next) {
        Ref<PythonBuffer> buffer;
        buffer.instantiate();
        buffer->view = next;
        current = buffer;
    }
    String error;

    bool fail() {
        PyObject *exc = PyErr_GetRaisedException();
        PyObject *msg = exc ? PyObject_Str(exc) : nullptr;
        const char *s = msg ? PyUnicode_AsUTF8(msg) : nullptr;
        error = s ? String::utf8(s) : String("Python error");
        Py_XDECREF(msg);
        Py_XDECREF(exc);
        PyErr_Clear();
        return false;
    }

    PyObject *run(String code, int mode) {
        error = "";
        if (code.is_empty() && mode == Py_eval_input) {
            PyErr_SetString(PyExc_ValueError, "Empty expression");
            return nullptr;
        }
        return PyRun_String(code.utf8().get_data(), mode, scope, scope);
    }

    static PyObject *argument(const Variant &v, int depth = 0) {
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

protected:
    static void _bind_methods() {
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

public:
    PythonBridge() {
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
    ~PythonBridge() {
        Gil lock;
        Py_XDECREF(scope);
    }
    Variant with_gil(Callable callback) {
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
    String last_error() const {
        auto guard = enter();
        if (!guard) return "Bridge busy in another GIL scope";
        return error;
    }
    bool execute(String code) {
        auto guard = enter();
        if (!guard) return false;
        Gil lock;
        PyObject *result = run(code, Py_file_input);
        if (!result) return fail();
        Py_DECREF(result);
        return true;
    }
    String evaluate(String expression) {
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
    Ref<PythonBuffer> current_buffer() const {
        auto guard = enter();
        if (!guard) return {};
        return current;
    }
    Ref<PythonBuffer> call_buffer(String function, Array args) {
        auto guard = enter();
        if (!guard) return {};
        return invoke(function, args) ? current : Ref<PythonBuffer>();
    }
    bool call_array(String function, Array args) {
        return call_buffer(function, args).is_valid();
    }

private:
    bool invoke(String function, Array args) {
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
public:
    bool share(String expression) {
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
    int64_t count() const {
        auto buffer = current_buffer();
        return buffer.is_valid() ? buffer->count() : 0;
    }
    String buffer_format() const {
        auto buffer = current_buffer();
        return buffer.is_valid() ? buffer->buffer_format() : String();
    }
    double read_number(int64_t index) const {
        auto buffer = current_buffer();
        return buffer.is_valid() ? buffer->read_number(index) : NAN;
    }
    int64_t address() const {
        auto buffer = current_buffer();
        return buffer.is_valid() ? buffer->address() : 0;
    }
    int64_t size() const {
        auto buffer = current_buffer();
        return buffer.is_valid() ? buffer->size() : 0;
    }
    int64_t read_byte(int64_t index) const {
        auto buffer = current_buffer();
        return buffer.is_valid() ? buffer->read_byte(index) : -1;
    }
    bool write_byte(int64_t index, int64_t value) {
        auto buffer = current_buffer();
        return buffer.is_valid() ? buffer->write_byte(index, value) : false;
    }
};

void initialize_bridge(ModuleInitializationLevel level) {
    if (level == MODULE_INITIALIZATION_LEVEL_SCENE) {
        GDREGISTER_CLASS(PythonBuffer);
        GDREGISTER_CLASS(PythonBridge);
    }
}

extern "C" GDExtensionBool GDE_EXPORT python_bridge_init(
    GDExtensionInterfaceGetProcAddress get_proc, GDExtensionClassLibraryPtr library,
    GDExtensionInitialization *init) {
    GDExtensionBinding::InitObject binding(get_proc, library, init);
    binding.register_initializer(initialize_bridge);
    binding.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
    return binding.init();
}
