#pragma once

#include "python_object.hpp"
#include <atomic>
#include <chrono>
#include <memory>

class PythonJob : public godot::RefCounted {
    GDCLASS(PythonJob, godot::RefCounted)
    friend class PythonBridge;
    using Clock = std::chrono::steady_clock;
    struct Control {
        uint64_t id = 0;
        std::atomic<bool> cancelled{false};
        std::atomic<bool> progress_pending{false};
        std::atomic<double> progress{0};
        std::atomic<bool> closed{false};
    };
    std::shared_ptr<Control> control = std::make_shared<Control>();
    godot::Ref<PythonBridge> bridge;
    godot::String function;
    godot::Array args;
    godot::Dictionary kwargs;
    bool with_context = false;
    int64_t task_id = -1;
    Clock::time_point submitted = Clock::now();
    double seconds = 0;
    std::atomic<bool> running{false};
    std::atomic<bool> completed{false};
    godot::Ref<PythonObject> output;
    godot::Ref<PythonException> failure;
    godot::String error;

    PyObject *make_context();
    bool dropped = false;
    void drop(bool reject);
    static void finish_drop(godot::Ref<PythonJob> job);
    void start();
    void execute();
    static void run(void *job);
    static void finish(godot::Ref<PythonJob> job);
    static void deliver_progress(int64_t id);

protected:
    static void _bind_methods();

public:
    bool is_dropped() const { return dropped; }
    bool is_running() const { return running.load(); }
    bool is_completed() const { return completed.load(); }
    bool is_cancelled() const { return control->cancelled.load(); }
    bool is_success() const { return is_completed() && output.is_valid() && !is_cancelled(); }
    godot::Ref<PythonObject> result() const { return is_success() ? output : godot::Ref<PythonObject>(); }
    godot::Ref<PythonException> exception() const { return is_completed() ? failure : godot::Ref<PythonException>(); }
    godot::String error_message() const { return is_completed() ? error : godot::String(); }
    double elapsed_time() const;
    bool cancel();
    static void shutdown();
};
