#pragma once

#include "python_object.hpp"

struct GodotProxy {
    static void initialize();
    static bool is_main_thread();
    static PyObject *create(PythonBridge *bridge, const godot::Variant &value);

private:
    uint64_t bridge_id;
    uint64_t object_id = 0;
    godot::Variant target;

    enum class Action { CALL, GET, SET, METHOD, EMIT, CONNECT, DISCONNECT };
    template<Action action>
    static PyObject *dispatch(PyObject *self, PyObject *args);
};
