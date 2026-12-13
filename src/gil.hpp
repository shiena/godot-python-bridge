#pragma once

#include <Python.h>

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
