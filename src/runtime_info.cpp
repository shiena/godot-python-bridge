#include "python_bridge.hpp"
#include "python_object.hpp"
#include "gil.hpp"

using namespace godot;

namespace {
String as_text(PyObject *value) {
    const char *s = value ? py::PyUnicode_AsUTF8AndSize(value, nullptr) : nullptr;
    if (!s) py::PyErr_Clear();
    return s ? String::utf8(s) : String();
}
}

String PythonBridge::platform() const {
#ifdef _WIN32
    return "windows";
#else
    return "linux";
#endif
}

String PythonBridge::architecture() const {
#ifdef __aarch64__
    return "arm64";
#else
    return "x86_64";
#endif
}

String PythonBridge::python_version() const {
    return initialized ? String::utf8(py::Py_GetVersion()).get_slice(" ", 0) : String();
}

String PythonBridge::python_library() const {
    return initialized ? py::library_path() : String();
}

String PythonBridge::python_home() const {
    if (!initialized) return {};
    Gil gil;
    return as_text(py::PySys_GetObject("base_prefix"));
}

Array PythonBridge::sys_path() const {
    Array paths;
    if (!initialized) return paths;
    Gil gil;
    auto *list = py::PySys_GetObject("path");
    if (!list || !py::PyType_IsSubtype(Py_TYPE(list), py::PyList_Type)) return paths;
    const auto count = py::PySequence_Size(list);
    for (Py_ssize_t i = 0; i < count; ++i) {
        py::Owned item(py::PySequence_GetItem(list, i));
        if (item && py::PyType_IsSubtype(Py_TYPE(item.get()), py::PyUnicode_Type))
            paths.push_back(as_text(item.get()));
    }
    py::PyErr_Clear();
    return paths;
}

#define BRIDGE_STRING_IMPL(x) #x
#define BRIDGE_STRING(x) BRIDGE_STRING_IMPL(x)
Dictionary PythonBridge::runtime_info() const {
    Dictionary info;
    info["initialized"] = is_initialized();
    info["bridge_version"] = BRIDGE_STRING(PYTHON_BRIDGE_VERSION);
    info["platform"] = platform();
    info["architecture"] = architecture();
    info["python_version"] = python_version();
    info["python_library"] = python_library();
    info["python_home"] = python_home();
    info["sys_path"] = sys_path();
    if (initialized) {
        Gil gil;
        auto *check = py::PySys_GetObject("_is_gil_enabled");
        py::Owned enabled(check ? py::PyObject_CallObject(check, nullptr) : nullptr);
        info["gil_enabled"] = !check || (enabled && py::PyObject_IsTrue(enabled.get()) == 1);
        py::PyErr_Clear();
    }
    return info;
}

bool PythonBridge::has_module(String name) {
    auto guard = enter();
    if (!guard || !scope) return false;
    auto util = import_module("importlib.util");
    if (util.is_null()) return false;
    auto spec = util->invoke_method("find_spec", Array::make(name), {});
    return spec.is_valid() && !spec->is_none();
}

String PythonBridge::module_version(String name) {
    auto guard = enter();
    if (!guard || !scope) return {};
    auto module = import_module(name);
    if (module.is_null()) return {};
    if (module->has_attr("__version__")) {
        auto version = module->get_attr("__version__");
        return version.is_valid() ? version->as_string() : String();
    }
    auto metadata = import_module("importlib.metadata");
    if (metadata.is_null()) return {};
    auto version = metadata->invoke_method("version", Array::make(name), {});
    return version.is_valid() ? version->as_string() : String();
}
