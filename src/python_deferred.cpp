#include "python_deferred.hpp"
#include "python_object.hpp"
#include "gil.hpp"
#include "godot_proxy.hpp"

#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <algorithm>

using namespace godot;

namespace {
thread_local bool forwarding_log = false;
using QueueOwner = std::shared_ptr<Ref<PythonDeferred>>;
constexpr const char *capsule_name = "python_bridge.deferred";
void release_queue(PyObject *capsule) {
    delete static_cast<QueueOwner *>(py::PyCapsule_GetPointer(capsule, capsule_name));
}
}

PythonDeferred::~PythonDeferred() {
    if (pending.empty()) return;
    Gil gil;
    stats->pending_notifications -= int64_t(pending.size());
    for (auto *args : pending) py::Py_DecRef(args);
}

PyObject *PythonDeferred::function(PythonBridge *bridge) {
    auto *owner = new QueueOwner(std::make_shared<Ref<PythonDeferred>>(this));
    auto &slots = bridge->notifications;
    slots.erase(std::remove_if(slots.begin(), slots.end(), [](auto &slot) { return slot.expired(); }), slots.end());
    slots.push_back(*owner);
    py::Owned capsule(py::PyCapsule_New(owner, capsule_name, release_queue));
    if (!capsule) {
        delete owner;
        return nullptr;
    }
    static PyMethodDef method = {"post", enqueue, METH_VARARGS, nullptr};
    return (py::PyCFunction_NewEx)(&method, capsule.get(), nullptr);
}

PyObject *PythonDeferred::enqueue(PyObject *self, PyObject *args) {
    auto *owner = static_cast<QueueOwner *>(py::PyCapsule_GetPointer(self, capsule_name));
    if (!owner) return nullptr;
    Ref<PythonDeferred> q = **owner;
    if (q.is_null()) {
        py::PyErr_SetString(*py::PyExc_ReferenceError, "The originating PythonBridge has been released");
        return nullptr;
    }
    if (q->log_generation && forwarding_log) return py::PyBool_FromLong(0);
    // A copy can execute Python and release the GIL. Check capacity afterwards.
    py::Owned copy(q->copy_args ? py::PyImport_ImportModule("copy") : nullptr);
    py::Owned deep(copy ? py::PyObject_GetAttrString(copy.get(), "deepcopy") : nullptr);
    py::Owned snapshot(deep ? py::PyObject_CallFunctionObjArgs(deep.get(), args, nullptr) : nullptr);
    if (q->copy_args && !snapshot) return nullptr;
    PyObject *event = snapshot ? snapshot.get() : args;
    PyObject *discard = nullptr;
    if (q->pending.size() >= q->capacity) {
        ++q->stats->dropped_notifications;
        if (q->policy == PythonBridge::QUEUE_ALL) {
            py::PyErr_SetString(*py::PyExc_BufferError, "Godot notification queue is full");
            return nullptr;
        }
        if (q->policy == PythonBridge::QUEUE_DROP_NEWEST) return py::PyBool_FromLong(0);
        discard = q->pending.front();
        q->pending.pop_front();
    }
    const bool schedule = q->pending.empty() && !discard;
    py::Py_IncRef(event);
    q->pending.push_back(event);
    if (!discard) ++q->stats->pending_notifications;
    if (schedule) callable_mp_static(&PythonDeferred::drain).call_deferred(q);
    if (discard) py::Py_DecRef(discard);
    return py::PyBool_FromLong(1);
}

void PythonDeferred::drain(Ref<PythonDeferred> queue) {
    std::deque<PyObject *> events;
    {
        Gil gil;
        events.swap(queue->pending);
    }
    Ref<PythonBridge> bridge(Object::cast_to<PythonBridge>(ObjectDB::get_instance(queue->bridge_id)));
    for (auto *args : events) {
        --queue->stats->pending_notifications;
        Variant params;
        {
            Gil gil;
            py::Owned release(args);
            if (bridge.is_null() || (queue->log_generation
                    ? queue->log_generation != bridge->log_generation : !queue->target.is_valid())) {
                ++queue->stats->undeliverable_notifications;
                continue;
            }
            // Conversion must not acquire a busy session or overwrite a worker's error.
            params = bridge->convert(args, 0);
            if (py::PyErr_Occurred()) {
                py::PyErr_Clear();
                ++queue->stats->undeliverable_notifications;
                ERR_PRINT("Cannot convert deferred Python arguments");
                continue;
            }
        }
        if (queue->log_generation) {
            Array fields = params;
            if (fields.size() != 3) continue;
            forwarding_log = true;
            bridge->emit_signal("log_received", fields[0], fields[1], fields[2]);
            forwarding_log = false;
        } else {
            queue->target.callv(params);
        }
    }
}

Ref<PythonObject> PythonBridge::deferred_callable(Callable callback, QueuePolicy policy,
        int64_t capacity, bool copy_args) {
    auto guard = enter();
    if (!guard || !scope) return {};
    clear_error();
    if (!GodotProxy::is_main_thread() || !callback.is_valid() || capacity < 1 ||
            policy < QUEUE_ALL || policy > QUEUE_DROP_NEWEST) {
        error = "Expected a main-thread callback, valid queue policy and positive capacity";
        return {};
    }
    Ref<PythonDeferred> queue;
    queue.instantiate();
    queue->stats = stats;
    queue->bridge_id = get_instance_id();
    queue->target = callback;
    queue->capacity = policy == QUEUE_KEEP_LATEST ? 1 : size_t(capacity);
    queue->policy = policy;
    queue->copy_args = copy_args;
    Gil gil;
    return wrap(queue->function(this));
}
