#include "python_object.hpp"
#include "gil.hpp"

#include <godot_cpp/core/class_db.hpp>

using namespace godot;

namespace {
String string_value(PyObject *value) {
    Py_ssize_t length = 0;
    const char *data = py::PyUnicode_AsUTF8AndSize(value, &length);
    return data ? String::utf8(data, length) : String();
}

bool instance(PyObject *obj, PyTypeObject *type) {
    return py::PyType_IsSubtype(Py_TYPE(obj), type);
}

}

Variant PythonBridge::convert(PyObject *obj, int depth) {
    if (depth > 32) {
        py::PyErr_SetString(*py::PyExc_ValueError, "Nested result exceeds depth limit");
        return {};
    }
    if (instance(obj, py::PyBool_Type)) return py::PyObject_IsTrue(obj) == 1;
    if (instance(obj, py::PyLong_Type)) return int64_t(py::PyLong_AsLongLong(obj));
    if (instance(obj, py::PyFloat_Type)) return py::PyFloat_AsDouble(obj);
    if (instance(obj, py::PyUnicode_Type)) return string_value(obj);
    if (instance(obj, py::PyDict_Type)) {
        Dictionary result;
        py::Owned items(py::PyDict_Items(obj));
        if (!items) return {};
        Py_ssize_t size = py::PySequence_Size(items.get());
        for (Py_ssize_t i = 0; i < size; ++i) {
            py::Owned pair(py::PySequence_GetItem(items.get(), i));
            if (!pair) return {};
            py::Owned key(py::PySequence_GetItem(pair.get(), 0));
            py::Owned item(py::PySequence_GetItem(pair.get(), 1));
            if (!key || !item) return {};
            Variant index = convert(key.get(), depth + 1);
            if (py::PyErr_Occurred()) return {};
            Variant element = convert(item.get(), depth + 1);
            if (py::PyErr_Occurred()) return {};
            result[index] = element;
        }
        return result;
    }
    if (instance(obj, py::PyList_Type) || instance(obj, py::PyTuple_Type)) {
        Array array;
        Py_ssize_t size = py::PySequence_Size(obj);
        if (size < 0) return {};
        for (Py_ssize_t i = 0; i < size; ++i) {
            py::Owned item(py::PySequence_GetItem(obj, i));
            if (!item) return {};
            Variant element = convert(item.get(), depth + 1);
            if (py::PyErr_Occurred()) return {};
            array.push_back(element);
        }
        return array;
    }
    py::Owned none(py::Py_BuildValue(""));
    if (!none || obj == none.get()) return {};
    if (py::PyObject_CheckBuffer(obj)) {
        Ref<PythonBuffer> buffer = buffer_from(obj, false, false);
        if (buffer.is_valid()) {
            if (instance(obj, py::PyBytes_Type) || instance(obj, py::PyByteArray_Type))
                return buffer->copy_bytes();
            return buffer;
        }
        // Unsupported formats are still usable as Python objects.
    }
    py::Py_IncRef(obj);
    return wrap(obj);
}

void PythonObject::_bind_methods() {
    ClassDB::bind_method(D_METHOD("as_callable"), &PythonObject::as_callable);
    ClassDB::bind_method(D_METHOD("_iter_init", "state"), &PythonObject::iter_init);
    ClassDB::bind_method(D_METHOD("_iter_next", "state"), &PythonObject::iter_next);
    ClassDB::bind_method(D_METHOD("_iter_get", "state"), &PythonObject::iter_get);
    ClassDB::bind_method(D_METHOD("to_variant"), &PythonObject::to_variant);
    ClassDB::bind_method(D_METHOD("as_dictionary"), &PythonObject::as_dictionary);
    ClassDB::bind_method(D_METHOD("get_members"), &PythonObject::get_members);
    ClassDB::bind_method(D_METHOD("get_methods"), &PythonObject::get_methods);
    ClassDB::bind_method(D_METHOD("get_classes"), &PythonObject::get_classes);
    ClassDB::bind_method(D_METHOD("get_signature"), &PythonObject::get_signature);
    ClassDB::bind_method(D_METHOD("get_docstring"), &PythonObject::get_docstring);
    ClassDB::bind_method(D_METHOD("get_annotations"), &PythonObject::get_annotations);
    ClassDB::bind_method(D_METHOD("is_python_class"), &PythonObject::is_python_class);
    ClassDB::bind_method(D_METHOD("is_module"), &PythonObject::is_module);
    ClassDB::bind_method(D_METHOD("describe"), &PythonObject::describe);
    ClassDB::bind_method(D_METHOD("is_callable"), &PythonObject::is_callable);
    ClassDB::bind_method(D_METHOD("is_iterable"), &PythonObject::is_iterable);
    ClassDB::bind_method(D_METHOD("is_instance", "type"), &PythonObject::is_instance);
    ClassDB::bind_method(D_METHOD("invoke_method", "name", "args", "kwargs"), &PythonObject::invoke_method, DEFVAL(Array()), DEFVAL(Dictionary()));
    ClassDB::bind_method(D_METHOD("has_attr", "name"), &PythonObject::has_attr);
    ClassDB::bind_method(D_METHOD("del_attr", "name"), &PythonObject::del_attr);
    ClassDB::bind_method(D_METHOD("set_item", "key", "value"), &PythonObject::set_item);
    ClassDB::bind_method(D_METHOD("del_item", "key"), &PythonObject::del_item);
    ClassDB::bind_method(D_METHOD("length"), &PythonObject::length);
    ClassDB::bind_method(D_METHOD("contains", "item"), &PythonObject::contains);
    ClassDB::bind_method(D_METHOD("repr"), &PythonObject::repr);
    ClassDB::bind_method(D_METHOD("get_attr", "name"), &PythonObject::get_attr);
    ClassDB::bind_method(D_METHOD("set_attr", "name", "value"), &PythonObject::set_attr);
    ClassDB::bind_method(D_METHOD("get_item", "key"), &PythonObject::get_item);
    ClassDB::bind_method(D_METHOD("invoke", "args", "kwargs"), &PythonObject::invoke, DEFVAL(Array()), DEFVAL(Dictionary()));
    ClassDB::bind_method(D_METHOD("invoke_captured", "args", "kwargs"), &PythonObject::invoke_captured, DEFVAL(Array()), DEFVAL(Dictionary()));
    ClassDB::bind_method(D_METHOD("as_contiguous_buffer"), &PythonObject::as_contiguous_buffer);
    ClassDB::bind_method(D_METHOD("as_buffer"), &PythonObject::as_buffer);
    ClassDB::bind_method(D_METHOD("as_int"), &PythonObject::as_int);
    ClassDB::bind_method(D_METHOD("as_float"), &PythonObject::as_float);
    ClassDB::bind_method(D_METHOD("as_bool"), &PythonObject::as_bool);
    ClassDB::bind_method(D_METHOD("as_string"), &PythonObject::as_string);
    ClassDB::bind_method(D_METHOD("as_array"), &PythonObject::as_array);
    ClassDB::bind_method(D_METHOD("is_none"), &PythonObject::is_none);
    ClassDB::bind_method(D_METHOD("type_name"), &PythonObject::type_name);
}

PythonObject::~PythonObject() {
    if (!value) return;
    Gil lock;
    --bridge->stats->objects;
    py::Py_DecRef(value);
}

template<class Result, class Operation>
Result PythonObject::access(Operation operation) const {
    if (!value) return {};
    auto guard = bridge->enter();
    if (!guard) return {};
    Gil lock;
    bridge->clear_error();
    Result result = operation();
    if (py::PyErr_Occurred()) {
        bridge->fail();
        return {};
    }
    return result;
}

Ref<PythonObject> PythonObject::get_attr(String name) const {
    return access<Ref<PythonObject>>([&] {
        return bridge->wrap(py::PyObject_GetAttrString(value, name.utf8().get_data()));
    });
}

bool PythonObject::set_attr(String name, Variant item) {
    return access<bool>([&] {
        py::Owned arg(bridge->argument(item));
        return arg && py::PyObject_SetAttrString(value, name.utf8().get_data(), arg.get()) == 0;
    });
}

Ref<PythonObject> PythonObject::get_item(Variant key) const {
    return access<Ref<PythonObject>>([&] {
        py::Owned arg(bridge->argument(key));
        return bridge->wrap(arg ? py::PyObject_GetItem(value, arg.get()) : nullptr);
    });
}

Ref<PythonObject> PythonObject::invoke(Array args, Dictionary kwargs) const {
    return access<Ref<PythonObject>>([&] { return bridge->wrap(bridge->call(value, args, kwargs)); });
}

Dictionary PythonObject::invoke_captured(Array args, Dictionary kwargs) const {
    return access<Dictionary>([&] {
        // sys.stdout and sys.stderr are shared even while Python releases the GIL.
        static std::recursive_mutex capture_mutex;
        std::unique_lock capture(capture_mutex, std::try_to_lock);
        Dictionary output;
        if (!capture) {
            bridge->error = "Another thread is capturing Python output";
            return output;
        }
        py::Owned io(py::PyImport_ImportModule("io"));
        py::Owned factory(io ? py::PyObject_GetAttrString(io.get(), "StringIO") : nullptr);
        if (!factory) return output;
        py::Owned out(py::PyObject_CallObject(factory.get(), nullptr));
        if (!out) return output;
        py::Owned err(py::PyObject_CallObject(factory.get(), nullptr));
        if (!err) return output;

        auto retain_stream = [](const char *name) {
            PyObject *stream = py::PySys_GetObject(name);
            if (stream) py::Py_IncRef(stream);
            return py::Owned(stream);
        };
        auto old_out = retain_stream("stdout");
        auto old_err = retain_stream("stderr");
        if (py::PySys_SetObject("stdout", out.get()) < 0) return output;
        if (py::PySys_SetObject("stderr", err.get()) < 0) {
            py::PySys_SetObject("stdout", old_out.get());
            return output;
        }
        py::Owned result(bridge->call(value, args, kwargs));
        if (!result) {
            bridge->fail();
            // Keep failures available even after a later call clears the bridge state.
            output["exception"] = bridge->last_exception();
            output["error"] = bridge->last_error();
            output["traceback"] = bridge->last_traceback();
        }
        py::PySys_SetObject("stderr", old_err.get());
        py::PySys_SetObject("stdout", old_out.get());

        auto read_stream = [](PyObject *stream) {
            py::Owned getter(py::PyObject_GetAttrString(stream, "getvalue"));
            py::Owned text(getter ? py::PyObject_CallObject(getter.get(), nullptr) : nullptr);
            if (!text) {
                py::PyErr_Clear();
                return String();
            }
            return string_value(text.get());
        };
        output["stdout"] = read_stream(out.get());
        output["stderr"] = read_stream(err.get());
        output["result"] = result ? bridge->wrap(result.release()) : Ref<PythonObject>();
        return output;
    });
}

Ref<PythonBuffer> PythonObject::as_contiguous_buffer() const {
    return access<Ref<PythonBuffer>>([&] {
        py::Owned contiguous(py::PyMemoryView_GetContiguous(value, PyBUF_READ, 'C'));
        return contiguous ? bridge->buffer_from(contiguous.get(), false) : Ref<PythonBuffer>();
    });
}

Ref<PythonBuffer> PythonObject::as_buffer() const {
    return access<Ref<PythonBuffer>>([&] { return bridge->buffer_from(value, false); });
}

int64_t PythonObject::as_int() const {
    return access<int64_t>([&] { return py::PyLong_AsLongLong(value); });
}

double PythonObject::as_float() const {
    return access<double>([&] { return py::PyFloat_AsDouble(value); });
}

bool PythonObject::as_bool() const {
    return access<bool>([&] { return py::PyObject_IsTrue(value) == 1; });
}

String PythonObject::as_string() const {
    return access<String>([&] {
        py::Owned text(py::PyObject_Str(value));
        return text ? string_value(text.get()) : String();
    });
}

Array PythonObject::as_array() const {
    return access<Array>([&] {
        if (!instance(value, py::PyList_Type) && !instance(value, py::PyTuple_Type)) {
            py::PyErr_SetString(*py::PyExc_TypeError, "Expected list or tuple");
            return Array();
        }
        Variant converted = bridge->convert(value, 0);
        return converted.get_type() == Variant::ARRAY ? Array(converted) : Array();
    });
}

bool PythonObject::is_none() const {
    return access<bool>([&] {
        py::Owned none(py::Py_BuildValue(""));
        return value == none.get();
    });
}

String PythonObject::type_name() const {
    return access<String>([&] {
        py::Owned name(py::PyObject_GetAttrString(reinterpret_cast<PyObject *>(Py_TYPE(value)), "__name__"));
        return name ? string_value(name.get()) : String();
    });
}

Ref<PythonObject> PythonObject::invoke_method(String name, Array args, Dictionary kwargs) const {
    return access<Ref<PythonObject>>([&] {
        py::Owned method(py::PyObject_GetAttrString(value, name.utf8().get_data()));
        return bridge->wrap(method ? bridge->call(method.get(), args, kwargs) : nullptr);
    });
}

bool PythonObject::has_attr(String name) const {
    return access<bool>([&] {
        py::Owned attr(py::PyObject_GetAttrString(value, name.utf8().get_data()));
        if (!attr && py::PyErr_ExceptionMatches(*py::PyExc_AttributeError)) py::PyErr_Clear();
        return bool(attr);
    });
}

bool PythonObject::del_attr(String name) {
    return access<bool>([&] { return py::PyObject_SetAttrString(value, name.utf8().get_data(), nullptr) == 0; });
}

bool PythonObject::set_item(Variant key, Variant item) {
    return access<bool>([&] {
        py::Owned index(bridge->argument(key));
        if (!index) return false;
        py::Owned arg(bridge->argument(item));
        return arg && py::PyObject_SetItem(value, index.get(), arg.get()) == 0;
    });
}

bool PythonObject::del_item(Variant key) {
    return access<bool>([&] {
        py::Owned index(bridge->argument(key));
        return index && py::PyObject_DelItem(value, index.get()) == 0;
    });
}

int64_t PythonObject::length() const {
    return access<int64_t>([&] { return py::PyObject_Size(value); });
}

bool PythonObject::contains(Variant item) const {
    return access<bool>([&] {
        py::Owned arg(bridge->argument(item));
        return arg && py::PySequence_Contains(value, arg.get()) == 1;
    });
}

String PythonObject::repr() const {
    return access<String>([&] {
        py::Owned text(py::PyObject_Repr(value));
        return text ? string_value(text.get()) : String();
    });
}

Variant PythonObject::to_variant() const {
    return access<Variant>([&] { return bridge->convert(value, 0); });
}

Dictionary PythonObject::as_dictionary() const {
    return access<Dictionary>([&] {
        if (!instance(value, py::PyDict_Type)) {
            py::PyErr_SetString(*py::PyExc_TypeError, "Expected dict");
            return Dictionary();
        }
        Variant result = bridge->convert(value, 0);
        return result.get_type() == Variant::DICTIONARY ? Dictionary(result) : Dictionary();
    });
}

bool PythonObject::is_callable() const {
    return access<bool>([&] { return py::PyCallable_Check(value) != 0; });
}

bool PythonObject::is_iterable() const {
    return access<bool>([&] {
        py::Owned iter(py::PyObject_GetIter(value));
        if (!iter && py::PyErr_ExceptionMatches(*py::PyExc_TypeError)) py::PyErr_Clear();
        return bool(iter);
    });
}

bool PythonObject::is_instance(const Ref<PythonObject> &type) const {
    return access<bool>([&] {
        return type.is_valid() && py::PyObject_IsInstance(value, type->value) == 1;
    });
}

// Godot supplies a separate state slot for each loop, including nested loops.
bool PythonObject::iter_init(Array state) const {
    if (state.size() != 1) return false;
    return access<bool>([&] {
        Ref<PythonObject> iterator = bridge->wrap(py::PyObject_GetIter(value));
        if (iterator.is_null()) return false;
        state[0] = Array::make(iterator, Variant());
        return iter_next(state);
    });
}

bool PythonObject::iter_next(Array state) const {
    if (state.size() != 1 || state[0].get_type() != Variant::ARRAY) return false;
    Array cursor = state[0];
    if (cursor.size() != 2) return false;
    Ref<PythonObject> iterator = cursor[0];
    if (iterator.is_null() || iterator->bridge != bridge) return false;
    return access<bool>([&] {
        PyObject *item = py::PyIter_Next(iterator->value);
        if (!item) return false;
        cursor[1] = bridge->wrap(item);
        return true;
    });
}

Ref<PythonObject> PythonObject::iter_get(Array state) const {
    if (state.size() != 2) return {};
    return state[1];
}
