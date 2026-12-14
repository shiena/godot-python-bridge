#pragma once

#include "python_buffer.hpp"
#include "python_exception.hpp"
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/variant.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <mutex>
#include <memory>
#include <vector>

class PythonObject;
class PythonJob;
class PythonDeferred;

class PythonBridge : public godot::RefCounted {
    GDCLASS(PythonBridge, godot::RefCounted)
    friend class PythonObject;
    friend struct GodotProxy;
    friend class PythonDeferred;
    friend class PythonJob;
    godot::Variant convert(PyObject *obj, int depth);
    std::vector<std::weak_ptr<godot::Ref<PythonDeferred>>> notifications;
    std::shared_ptr<BridgeStats> stats = std::make_shared<BridgeStats>();
    bool initialized = false;
    bool replace_scope();
    PyObject *detach_logging = nullptr;
    int64_t log_generation = 0;
    bool remove_handler();
    PyObject *scope = nullptr;
    mutable std::recursive_mutex session;
    godot::Ref<PythonBuffer> current;
    godot::String error;
    godot::Ref<PythonException> exception;

    godot::Variant run_tool(const char *source, const char *action, const godot::Variant &input, PyObject *target = nullptr);
    godot::Dictionary check_dependencies(const char *action, const godot::Variant &input);
    void clear_error();
    godot::Ref<PythonObject> wrap(PyObject *owned);
    PyObject *call(PyObject *fn, const godot::Array &args, const godot::Dictionary &kwargs);
    godot::Ref<PythonBuffer> buffer_from(PyObject *value, bool flat, bool report = true);

    std::unique_lock<std::recursive_mutex> enter() const;
    godot::Ref<PythonBuffer> retain_buffer(const Py_buffer &next);
    bool fail();
    bool cache_lookups = true;
    std::vector<std::pair<godot::String, PyObject *>> compiled_names;
    void clear_compiled_names();
    PyObject *run(godot::String code, int mode, bool lookup = false);
    PyObject *argument(const godot::Variant &v, int depth = 0);
    bool invoke(godot::String function, godot::Array args, godot::Dictionary kwargs);

protected:
    static void _bind_methods();

public:
    enum QueuePolicy { QUEUE_ALL, QUEUE_KEEP_LATEST, QUEUE_DROP_OLDEST, QUEUE_DROP_NEWEST };
private:
    int64_t job_limit = 64;
    QueuePolicy job_policy = QUEUE_ALL;

public:
    void set_max_pending_jobs(int64_t limit);
    int64_t get_max_pending_jobs() const { return job_limit; }
    void set_job_queue_policy(QueuePolicy policy);
    QueuePolicy get_job_queue_policy() const { return job_policy; }
    int64_t pending_job_count() const { return stats->pending_jobs.load(); }
    int64_t dropped_job_count() const { return stats->dropped_jobs.load(); }
    bool is_busy() const { return stats->active_jobs.load() || pending_job_count(); }
    godot::Ref<PythonObject> deferred_callable(godot::Callable callback, QueuePolicy policy,
            int64_t capacity, bool copy_args);
    godot::Ref<PythonJob> call_async(godot::String function, godot::Array args,
            godot::Dictionary kwargs, bool with_context);
    enum LogLevel { LOG_DEBUG = 10, LOG_INFO = 20, LOG_WARNING = 30, LOG_ERROR = 40, LOG_CRITICAL = 50 };
    bool enable_logging(godot::String logger, int64_t level, int64_t capacity);
    bool disable_logging();
    PythonBridge();
    godot::Dictionary memory_stats() const;
    bool clear_buffer();
    bool clear_scope();
    int64_t collect_garbage();
    bool is_initialized() const { return initialized; }
    godot::String python_version() const;
    godot::String python_home() const;
    godot::String python_library() const;
    godot::Array sys_path() const;
    godot::String platform() const;
    godot::String architecture() const;
    godot::Dictionary runtime_info() const;
    godot::Dictionary check_requirements(godot::String path);
    godot::Dictionary check_packages(godot::Array requirements);
    godot::Dictionary check_imports(godot::Array names);
    godot::Dictionary installed_packages();
    godot::Dictionary diagnostics(bool redact_paths);
    bool has_module(godot::String name);
    godot::String module_version(godot::String name);
    godot::Ref<PythonException> last_exception() const;
    bool set_var(godot::String name, godot::Variant value);
    godot::Ref<PythonObject> get_var(godot::String name);
    bool has_var(godot::String name);
    bool remove_var(godot::String name);
    ~PythonBridge();
    godot::Variant with_context(const godot::Ref<PythonObject> &manager, godot::Callable callback);
    godot::Variant with_gil(godot::Callable callback);
    godot::String last_error() const;
    godot::String last_traceback() const;
    godot::Ref<PythonObject> import_module(godot::String name);
    godot::Ref<PythonObject> create_scope(godot::Dictionary values);
    void set_cache_function_lookups(bool enabled);
    bool get_cache_function_lookups() const;
    godot::Ref<PythonObject> get_function(godot::String expression);
    godot::Ref<PythonObject> evaluate_object(godot::String expression);
    godot::Ref<PythonObject> call_object(godot::String function, godot::Array args, godot::Dictionary kwargs);
    bool execute(godot::String code);
    godot::String evaluate(godot::String expression);
    godot::Ref<PythonBuffer> current_buffer() const;
    godot::Ref<PythonBuffer> call_buffer(godot::String function, godot::Array args, godot::Dictionary kwargs);
    bool call_array(godot::String function, godot::Array args, godot::Dictionary kwargs);
    bool share(godot::String expression);
    int64_t count() const;
    godot::String buffer_format() const;
    double read_number(int64_t index) const;
    int64_t address() const;
    int64_t size() const;
    int64_t read_byte(int64_t index) const;
    bool write_byte(int64_t index, int64_t value);
};

VARIANT_ENUM_CAST(PythonBridge::QueuePolicy)
VARIANT_ENUM_CAST(PythonBridge::LogLevel)
