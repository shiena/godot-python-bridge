#pragma once

#include <Python.h>
#include <godot_cpp/variant/variant.hpp>

namespace py {
PyObject *packed_view(const godot::Variant &array);
}
