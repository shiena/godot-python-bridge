#pragma once

#include <Python.h>
#include <godot_cpp/variant/string.hpp>

// Resolve only symbols declared by the CPython 3.11 Limited API.
#define BRIDGE_PYTHON_SYMBOLS(X) \
    X(PyBool_FromLong) \
    X(PyBuffer_Release) \
    X(PyByteArray_Type) \
    X(PyDict_New) \
    X(PyDict_SetItemString) \
    X(PyErr_Clear) \
    X(PyErr_Fetch) \
    X(PyErr_NormalizeException) \
    X(PyErr_Occurred) \
    X(PyErr_SetString) \
    X(PyEval_EvalCode) \
    X(PyEval_GetBuiltins) \
    X(PyEval_SaveThread) \
    X(PyExc_TypeError) \
    X(PyExc_ValueError) \
    X(PyFloat_FromDouble) \
    X(PyGILState_Ensure) \
    X(PyGILState_Release) \
    X(PyList_Insert) \
    X(PyList_New) \
    X(PyList_SetItem) \
    X(PyLong_FromLongLong) \
    X(PyObject_CallObject) \
    X(PyObject_GetBuffer) \
    X(PyObject_Str) \
    X(PySequence_Contains) \
    X(PySys_GetObject) \
    X(PyTuple_New) \
    X(PyTuple_SetItem) \
    X(PyType_IsSubtype) \
    X(PyUnicode_AsUTF8AndSize) \
    X(PyUnicode_FromStringAndSize) \
    X(PyUnicode_FromWideChar) \
    X(Py_BuildValue) \
    X(Py_CompileString) \
    X(Py_DecRef) \
    X(Py_GetVersion) \
    X(Py_InitializeEx) \
    X(Py_IsInitialized) \
    X(Py_SetPythonHome) \
    X(PyImport_ImportModule) \
    X(PyObject_GetAttrString) \
    X(PyObject_GetItem) \
    X(PyObject_SetAttrString) \
    X(PyObject_IsTrue) \
    X(PyLong_AsLongLong) \
    X(PyFloat_AsDouble) \
    X(PySequence_Size) \
    X(PySequence_GetItem) \
    X(PyBool_Type) \
    X(PyLong_Type) \
    X(PyFloat_Type) \
    X(PyUnicode_Type) \
    X(PyList_Type) \
    X(PyTuple_Type) \
    X(PyUnicode_Join) \
    X(PyObject_CallFunctionObjArgs) \
    X(PyDict_SetItem) \
    X(PySys_SetObject) \
    X(PyObject_Call) \
    X(PyObject_SetItem) \
    X(PyObject_DelItem) \
    X(PyObject_Size) \
    X(PyObject_Repr) \
    X(PyErr_ExceptionMatches) \
    X(PyExc_AttributeError) \
    X(PyDict_Type) \
    X(PyDict_Items) \
    X(PyDict_Contains) \
    X(PyDict_DelItem) \
    X(PyBytes_Type) \
    X(PyObject_CheckBuffer) \
    X(PyCallable_Check) \
    X(PyObject_IsInstance) \
    X(PyObject_GetIter) \
    X(PyIter_Next) \
    X(PyType_FromSpec) \
    X(PyType_GenericAlloc) \
    X(PyObject_Free) \
    X(PyBuffer_FillInfo) \
    X(PyMemoryView_FromObject) \
    X(PyCFunction_NewEx) \
    X(PyCapsule_New) \
    X(PyCapsule_GetPointer) \
    X(PyExc_RuntimeError) \
    X(PyExc_ReferenceError) \
    X(PyMemoryView_GetContiguous) \
    X(PyExc_BufferError) \
    X(PyGC_Collect) \
    X(PyDict_GetItemString) \
    X(Py_IncRef)

namespace py {
#define DECLARE_SYMBOL(name) inline decltype(&::name) name = nullptr;
BRIDGE_PYTHON_SYMBOLS(DECLARE_SYMBOL)
#undef DECLARE_SYMBOL

godot::String initialize();
godot::String library_path();
}

namespace py {
// Own a new reference only within a GIL scope.
class Owned {
    PyObject *ptr;
public:
    explicit Owned(PyObject *value) : ptr(value) {}
    ~Owned() { if (ptr) Py_DecRef(ptr); }
    Owned(const Owned &) = delete;
    Owned &operator=(const Owned &) = delete;
    PyObject *get() const { return ptr; }
    explicit operator bool() const { return ptr != nullptr; }
    PyObject *release() {
        PyObject *result = ptr;
        ptr = nullptr;
        return result;
    }
};
}
