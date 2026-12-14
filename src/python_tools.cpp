#include "python_bridge.hpp"
#include "gil.hpp"

using namespace godot;

// Keep tool definitions and user data out of the application's globals.
Variant PythonBridge::run_tool(const char *source, const char *action, const Variant &input, PyObject *target) {
    auto guard = enter();
    if (!guard || !scope) return {};
    Gil gil;
    clear_error();
    py::Owned globals(py::PyDict_New());
    py::Owned locals(py::PyDict_New());
    if (!globals || !locals || py::PyDict_SetItemString(globals.get(), "__builtins__", py::PyEval_GetBuiltins()) < 0) {
        fail();
        return {};
    }
    py::Owned code(py::Py_CompileString(source, "<python_bridge>", Py_file_input));
    py::Owned loaded(code ? py::PyEval_EvalCode(code.get(), globals.get(), locals.get()) : nullptr);
    auto *fn = loaded ? py::PyDict_GetItemString(locals.get(), "tool") : nullptr;
    py::Owned mode(fn ? argument(String(action)) : nullptr);
    py::Owned arg(mode && !target ? argument(input) : nullptr);
    py::Owned result(mode && (target || arg) ? py::PyObject_CallFunctionObjArgs(
            fn, mode.get(), target ? target : arg.get(), nullptr) : nullptr);
    Variant value = result ? convert(result.get(), 0) : Variant();
    if (!result || py::PyErr_Occurred()) {
        fail();
        return {};
    }
    return value;
}
