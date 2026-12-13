#include "python_job.hpp"
#include "gil.hpp"
#include "godot_proxy.hpp"

#include <godot_cpp/classes/worker_thread_pool.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <cmath>
#include <deque>
#include <map>

using namespace godot;

namespace {
// Only the main thread owns the queues. At most one task per bridge occupies a worker.
std::map<uint64_t, std::deque<Ref<PythonJob>>> queues;
bool stopping = false;
constexpr const char *context_name = "python_bridge.job";

// Validate while the caller still owns the scene objects. Workers may only
// dereference the bridge's thread-safe Python handles.
bool valid_arguments(const Variant &value, int depth = 0) {
    if (depth > 32) return false;
    switch (value.get_type()) {
        case Variant::OBJECT: {
            Object *object = value;
            return Object::cast_to<PythonObject>(object) || Object::cast_to<PythonBuffer>(object);
        }
        case Variant::CALLABLE:
        case Variant::SIGNAL:
            return false;
        case Variant::ARRAY: {
            Array items = value;
            for (int i = 0; i < items.size(); ++i)
                if (!valid_arguments(items[i], depth + 1)) return false;
            break;
        }
        case Variant::DICTIONARY: {
            Dictionary dict = value;
            Array keys = dict.keys();
            for (int i = 0; i < keys.size(); ++i)
                if (!valid_arguments(keys[i], depth + 1) || !valid_arguments(dict[keys[i]], depth + 1)) return false;
            break;
        }
        default: break;
    }
    return true;
}
}

void PythonJob::_bind_methods() {
    ClassDB::bind_method(D_METHOD("is_running"), &PythonJob::is_running);
    ClassDB::bind_method(D_METHOD("is_completed"), &PythonJob::is_completed);
    ClassDB::bind_method(D_METHOD("is_cancelled"), &PythonJob::is_cancelled);
    ClassDB::bind_method(D_METHOD("is_success"), &PythonJob::is_success);
    ClassDB::bind_method(D_METHOD("result"), &PythonJob::result);
    ClassDB::bind_method(D_METHOD("exception"), &PythonJob::exception);
    ClassDB::bind_method(D_METHOD("error_message"), &PythonJob::error_message);
    ClassDB::bind_method(D_METHOD("elapsed_time"), &PythonJob::elapsed_time);
    ClassDB::bind_method(D_METHOD("cancel"), &PythonJob::cancel);
    ClassDB::bind_method(D_METHOD("is_dropped"), &PythonJob::is_dropped);
    ADD_SIGNAL(MethodInfo("completed"));
    ADD_SIGNAL(MethodInfo("progress_changed", PropertyInfo(Variant::FLOAT, "progress")));
}

double PythonJob::elapsed_time() const {
    return is_completed() ? seconds : std::chrono::duration<double>(Clock::now() - submitted).count();
}

bool PythonJob::cancel() {
    if (!GodotProxy::is_main_thread() || control->closed) return false;
    return !control->cancelled.exchange(true);
}

void PythonJob::deliver_progress(int64_t id) {
    auto *job = Object::cast_to<PythonJob>(ObjectDB::get_instance(uint64_t(id)));
    if (!job || job->is_completed() || job->is_cancelled()) return;
    job->control->progress_pending = false;
    job->emit_signal("progress_changed", job->control->progress.load());
}

// A Python function may keep its context after completion. Only share atomic state,
// never a reference back to the job or the interpreter namespace.
PyObject *PythonJob::make_context() {
    using Handle = std::shared_ptr<Control>;
    auto *state = new Handle(control);
    py::Owned capsule(py::PyCapsule_New(state, context_name, [](PyObject *self) {
        delete static_cast<Handle *>(py::PyCapsule_GetPointer(self, context_name));
    }));
    if (!capsule) {
        delete state;
        return nullptr;
    }
    static PyMethodDef methods[] = {
        {"cancelled", [](PyObject *self, PyObject *) -> PyObject * {
            auto *handle = static_cast<Handle *>(py::PyCapsule_GetPointer(self, context_name));
            return handle ? py::PyBool_FromLong((*handle)->cancelled.load()) : nullptr;
        }, METH_NOARGS, nullptr},
        {"progress", [](PyObject *self, PyObject *value) -> PyObject * {
            auto *handle = static_cast<Handle *>(py::PyCapsule_GetPointer(self, context_name));
            if (!handle) return nullptr;
            double fraction = py::PyFloat_AsDouble(value);
            if (py::PyErr_Occurred()) return nullptr;
            if (!std::isfinite(fraction) || fraction < 0 || fraction > 1) {
                py::PyErr_SetString(*py::PyExc_ValueError, "Progress must be between 0 and 1");
                return nullptr;
            }
            auto &state = **handle;
            if (!state.closed && !state.cancelled) {
                state.progress = fraction;
                if (!state.progress_pending.exchange(true))
                    callable_mp_static(&PythonJob::deliver_progress).call_deferred(int64_t(state.id));
            }
            return py::Py_BuildValue("");
        }, METH_O, nullptr}
    };
    py::Owned types(py::PyImport_ImportModule("types"));
    py::Owned factory(types ? py::PyObject_GetAttrString(types.get(), "SimpleNamespace") : nullptr);
    py::Owned context(factory ? py::PyObject_CallObject(factory.get(), nullptr) : nullptr);
    if (!context) return nullptr;
    for (auto &method : methods) {
        py::Owned fn((py::PyCFunction_NewEx)(&method, capsule.get(), nullptr));
        if (!fn || py::PyObject_SetAttrString(context.get(), method.ml_name, fn.get()) < 0) return nullptr;
    }
    return context.release();
}

void PythonJob::execute() {
    auto guard = bridge->enter();
    if (!guard) {
        error = "PythonBridge is busy";
        return;
    }
    if (control->cancelled) return;
    if (!bridge->scope) {
        error = bridge->error;
        return;
    }
    Gil gil;
    auto previous_error = bridge->error;
    auto previous_exception = bridge->exception;
    bridge->clear_error();
    if (with_context) {
        auto context = bridge->wrap(make_context());
        if (context.is_valid()) kwargs["job"] = context;
    }
    if (!with_context || kwargs.has("job")) output = bridge->call_object(function, args, kwargs);
    if (output.is_null()) {
        error = bridge->error;
        failure = bridge->exception;
    }
    bridge->error = previous_error;
    bridge->exception = previous_exception;
}

void PythonJob::run(void *userdata) {
    auto *job = static_cast<PythonJob *>(userdata);
    job->running = true;
    job->execute();
    job->control->closed = true;
    job->running = false;
    callable_mp_static(&PythonJob::finish).call_deferred(Ref<PythonJob>(job));
}

void PythonJob::start() {
    --bridge->stats->pending_jobs;
    ++bridge->stats->active_jobs;
    if (!control->cancelled && error.is_empty()) {
        task_id = WorkerThreadPool::get_singleton()->add_native_task(run, this, false, "PythonBridge");
        if (task_id != WorkerThreadPool::INVALID_TASK_ID) return;
        error = "Unable to schedule Python job";
    }
    control->closed = true;
    callable_mp_static(&PythonJob::finish).call_deferred(Ref<PythonJob>(this));
}

void PythonJob::finish(Ref<PythonJob> job) {
    if (stopping) return;
    if (job->task_id != WorkerThreadPool::INVALID_TASK_ID)
        WorkerThreadPool::get_singleton()->wait_for_task_completion(job->task_id);
    const auto id = job->bridge->get_instance_id();
    if (job->is_cancelled()) job->output.unref();
    job->args.clear();
    job->kwargs.clear();
    job->seconds = job->elapsed_time();
    --job->bridge->stats->active_jobs;
    job->completed = true;
    job->emit_signal("completed");
    auto &queue = queues.at(id);
    queue.pop_front();
    if (queue.empty()) queues.erase(id);
    else queue.front()->start();
    job->bridge.unref();
}

void PythonJob::shutdown() {
    stopping = true;
    for (auto &entry : queues)
        for (auto &job : entry.second) job->control->cancelled = true;
    for (auto &entry : queues) {
        auto id = entry.second.front()->task_id;
        if (id != WorkerThreadPool::INVALID_TASK_ID)
            WorkerThreadPool::get_singleton()->wait_for_task_completion(id);
    }
    queues.clear();
}

void PythonBridge::set_max_pending_jobs(int64_t limit) {
    ERR_FAIL_COND(!GodotProxy::is_main_thread() || limit < 0);
    ERR_FAIL_COND_MSG(pending_job_count() != 0, "Configure limits before queueing jobs");
    job_limit = limit;
}

void PythonBridge::set_job_queue_policy(QueuePolicy policy) {
    ERR_FAIL_COND(!GodotProxy::is_main_thread() || policy < QUEUE_ALL || policy > QUEUE_DROP_NEWEST);
    ERR_FAIL_COND_MSG(pending_job_count() != 0, "Configure the policy before queueing jobs");
    job_policy = policy;
}

void PythonJob::drop(bool reject) {
    dropped = true;
    control->closed = true;
    if (!reject) control->cancelled = true;
    error = reject ? "Python job queue is full" : "Dropped by Python job queue policy";
    ++bridge->stats->dropped_jobs;
    // Release large inputs immediately. Deliver completion after callers can connect.
    args.clear();
    kwargs.clear();
    bridge.unref();
    callable_mp_static(&PythonJob::finish_drop).call_deferred(Ref<PythonJob>(this));
}

void PythonJob::finish_drop(Ref<PythonJob> job) {
    job->seconds = job->elapsed_time();
    job->completed = true;
    job->emit_signal("completed");
}

Ref<PythonJob> PythonBridge::call_async(String function, Array args, Dictionary kwargs, bool with_context) {
    if (stopping || !GodotProxy::is_main_thread()) return {};
    Ref<PythonJob> job;
    job.instantiate();
    job->control->id = job->get_instance_id();
    job->bridge = Ref<PythonBridge>(this);
    auto &queue = queues[get_instance_id()];
    const int64_t capacity = job_policy == QUEUE_KEEP_LATEST ? 1 : job_limit;
    const bool full = capacity && pending_job_count() >= capacity;
    if (full && (job_policy == QUEUE_ALL || job_policy == QUEUE_DROP_NEWEST)) {
        job->drop(job_policy == QUEUE_ALL);
        return job;
    }
    job->function = function;
    if (with_context && kwargs.has("job")) {
        job->error = "The job keyword is reserved for the job context";
    } else if (!valid_arguments(args) || !valid_arguments(kwargs)) {
        job->error = "Async arguments cannot contain Godot objects, callbacks, signals or excessive nesting";
    } else {
        job->args = args.duplicate(true);
        job->kwargs = kwargs.duplicate(true);
        job->with_context = with_context;
    }
    Ref<PythonJob> displaced;
    if (full) {
        // The front job has already been dispatched, even before its worker starts.
        displaced = queue[1];
        queue.erase(queue.begin() + 1);
    } else {
        ++stats->pending_jobs;
    }
    queue.push_back(job);
    if (queue.size() == 1) job->start();
    if (displaced.is_valid()) displaced->drop(false);
    return job;
}
