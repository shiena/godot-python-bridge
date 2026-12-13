#include "godot_proxy.hpp"
#include "gil.hpp"

#include <godot_cpp/variant/signal.hpp>
#include <thread>
#include <vector>

using namespace godot;

namespace {
std::thread::id main_thread;
constexpr const char *capsule_name = "python_bridge.GodotProxy";

PyObject *failure(const char *message) {
    py::PyErr_SetString(*py::PyExc_RuntimeError, message);
    return nullptr;
}

void destroy_proxy(PyObject *capsule) {
    delete static_cast<GodotProxy *>(py::PyCapsule_GetPointer(capsule, capsule_name));
}
}

void GodotProxy::initialize() {
    main_thread = std::this_thread::get_id();
}

bool GodotProxy::is_main_thread() {
    return std::this_thread::get_id() == main_thread;
}

// A connected signal retains the Python function until disconnected.
class PythonCallback final : public CallableCustom {
    Ref<PythonObject> fn;

public:
    explicit PythonCallback(const Ref<PythonObject> &function) : fn(function) {}
    ObjectID get_object() const override { return ObjectID(fn->bridge->get_instance_id()); }
    uint32_t hash() const override { return uint32_t(reinterpret_cast<uintptr_t>(fn->value)); }
    String get_as_text() const override { return "Python callback"; }
    CompareEqualFunc get_compare_equal_func() const override {
        return [](const CallableCustom *a, const CallableCustom *b) {
            auto *left = static_cast<const PythonCallback *>(a);
            auto *right = static_cast<const PythonCallback *>(b);
            return left->fn->value == right->fn->value && left->fn->bridge == right->fn->bridge;
        };
    }
    CompareLessFunc get_compare_less_func() const override {
        return [](const CallableCustom *a, const CallableCustom *b) {
            auto *left = static_cast<const PythonCallback *>(a);
            auto *right = static_cast<const PythonCallback *>(b);
            if (left->get_object() != right->get_object()) return left->get_object() < right->get_object();
            return std::less<PyObject *>()(left->fn->value, right->fn->value);
        };
    }
    void call(const Variant **args, int count, Variant &result, GDExtensionCallError &error) const override {
        error = {};
        if (std::this_thread::get_id() != main_thread) {
            error.error = GDEXTENSION_CALL_ERROR_INVALID_METHOD;
            return;
        }
        Array params;
        for (int i = 0; i < count; ++i) params.push_back(*args[i]);
        auto output = fn->invoke(params, Dictionary());
        if (output.is_valid()) result = output->to_variant();
        else result = Variant();
    }
};

Callable PythonObject::as_callable() const {
    if (!is_callable()) return {};
    return Callable(memnew(PythonCallback(Ref<PythonObject>(const_cast<PythonObject *>(this)))));
}

template<GodotProxy::Action action>
PyObject *GodotProxy::dispatch(PyObject *self, PyObject *args) {
    if (std::this_thread::get_id() != main_thread) return failure("Godot calls require the main thread");
    auto *proxy = static_cast<GodotProxy *>(py::PyCapsule_GetPointer(self, capsule_name));
    if (!proxy) return nullptr;
    Ref<PythonBridge> bridge(Object::cast_to<PythonBridge>(ObjectDB::get_instance(proxy->bridge_id)));
    if (bridge.is_null()) return failure("The originating PythonBridge has been released");
    Gil gil;
    auto guard = bridge->enter();
    if (!guard) return failure("PythonBridge is busy");
    Variant target = proxy->target;
    if (proxy->object_id) {
        Object *obj = ObjectDB::get_instance(proxy->object_id);
        if (!obj) {
            py::PyErr_SetString(*py::PyExc_ReferenceError, "Godot object has been freed");
            return nullptr;
        }
        target = obj;
    }
    Variant converted = bridge->convert(args, 0);
    if (py::PyErr_Occurred()) return nullptr;
    Array params = converted;
    StringName method;
    if constexpr (action == Action::CALL) {
        if (!Callable(target).is_valid()) return failure("Invalid Godot callable");
        method = "call";
    } else if constexpr (action == Action::GET || action == Action::SET || action == Action::METHOD) {
        if (params.is_empty() || params[0].get_type() != Variant::STRING)
            return failure("Expected a property or method name");
        method = String(params[0]);
        params.remove_at(0);
        bool valid = false;
        if constexpr (action == Action::GET) {
            if (!params.is_empty()) return failure("get expects a property name");
            Variant result = target.get_named(method, valid);
            return valid ? bridge->argument(result) : failure("Unknown Godot property");
        }
        if constexpr (action == Action::SET) {
            if (params.size() != 1) return failure("set expects a name and value");
            target.set_named(method, params[0], valid);
            return valid ? py::Py_BuildValue("") : failure("Cannot set Godot property");
        }
    } else {
        Signal signal = target;
        if (!signal.get_object()) return failure("Signal owner has been freed");
        if constexpr (action == Action::EMIT) {
            method = "emit";
        } else {
            if (params.size() != 1 || params[0].get_type() != Variant::OBJECT)
                return failure("Expected a Python function");
            Ref<PythonObject> fn = params[0];
            if (fn.is_null() || !fn->is_callable()) return failure("Expected a Python function");
            Callable callback = fn->as_callable();
            if constexpr (action == Action::CONNECT) {
                if (signal.is_connected(callback) || signal.connect(callback) != OK)
                    return failure("Cannot connect Python function");
            } else {
                if (!signal.is_connected(callback)) return failure("Function is not connected");
                signal.disconnect(callback);
            }
            return py::Py_BuildValue("");
        }
    }
    std::vector<const Variant *> ptrs;
    for (int i = 0; i < params.size(); ++i) ptrs.push_back(&params[i]);
    GDExtensionCallError error{};
    Variant result;
    target.callp(method, ptrs.data(), int(ptrs.size()), result, error);
    if (error.error != GDEXTENSION_CALL_OK) return failure("Godot call failed");
    return bridge->argument(result);
}

PyObject *GodotProxy::create(PythonBridge *bridge, const Variant &value) {
    if (std::this_thread::get_id() != main_thread) return failure("Pass Godot objects on the main thread");
    auto *proxy = new GodotProxy;
    proxy->bridge_id = bridge->get_instance_id();
    py::Owned capsule(py::PyCapsule_New(proxy, capsule_name, destroy_proxy));
    if (!capsule) {
        delete proxy;
        return nullptr;
    }
    static PyMethodDef call = {"call", dispatch<Action::CALL>, METH_VARARGS, nullptr};
    static PyMethodDef objects[] = {
        {"get", dispatch<Action::GET>, METH_VARARGS, nullptr},
        {"set", dispatch<Action::SET>, METH_VARARGS, nullptr},
        {"call", dispatch<Action::METHOD>, METH_VARARGS, nullptr},
    };
    static PyMethodDef signals[] = {
        {"emit", dispatch<Action::EMIT>, METH_VARARGS, nullptr},
        {"connect", dispatch<Action::CONNECT>, METH_VARARGS, nullptr},
        {"disconnect", dispatch<Action::DISCONNECT>, METH_VARARGS, nullptr},
    };
    if (value.get_type() == Variant::OBJECT) {
        Object *object = value;
        if (!object) return py::Py_BuildValue("");
        proxy->object_id = object->get_instance_id();
    } else {
        proxy->target = value;
        if (value.get_type() == Variant::CALLABLE)
            return (py::PyCFunction_NewEx)(&call, capsule.get(), nullptr);
    }
    py::Owned types(py::PyImport_ImportModule("types"));
    py::Owned factory(types ? py::PyObject_GetAttrString(types.get(), "SimpleNamespace") : nullptr);
    py::Owned result(factory ? py::PyObject_CallObject(factory.get(), nullptr) : nullptr);
    if (!result) return nullptr;
    auto &methods = proxy->object_id ? objects : signals;
    for (auto &method : methods) {
        py::Owned fn((py::PyCFunction_NewEx)(&method, capsule.get(), nullptr));
        if (!fn || py::PyObject_SetAttrString(result.get(), method.ml_name, fn.get()) < 0) return nullptr;
    }
    return result.release();
}
