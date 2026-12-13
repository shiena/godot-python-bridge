#pragma once

#include "python_bridge.hpp"
#include <deque>

// Python producers and the main-thread consumer only touch the queue with the GIL held.
class PythonDeferred : public godot::RefCounted {
    GDCLASS(PythonDeferred, godot::RefCounted)
    friend class PythonBridge;
    std::shared_ptr<BridgeStats> stats;
    int64_t log_generation = 0;
    uint64_t bridge_id = 0;
    godot::Callable target;
    PythonBridge::QueuePolicy policy = PythonBridge::QUEUE_ALL;
    size_t capacity = 0;
    bool copy_args = false;
    std::deque<PyObject *> pending;

    static PyObject *enqueue(PyObject *self, PyObject *args);
    static void drain(godot::Ref<PythonDeferred> queue);
    PyObject *function(PythonBridge *bridge);

protected:
    static void _bind_methods() {}

public:
    ~PythonDeferred();
};
