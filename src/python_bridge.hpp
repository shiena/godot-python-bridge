#pragma once

#include "python_buffer.hpp"
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/callable.hpp>
#include <godot_cpp/variant/variant.hpp>
#include <mutex>

class PythonBridge : public godot::RefCounted {
    GDCLASS(PythonBridge, godot::RefCounted)
    PyObject *scope = nullptr;
    mutable std::recursive_mutex session;
    godot::Ref<PythonBuffer> current;
    godot::String error;

    std::unique_lock<std::recursive_mutex> enter() const;
    void publish(Py_buffer &next);
    bool fail();
    PyObject *run(godot::String code, int mode);
    static PyObject *argument(const godot::Variant &v, int depth = 0);
    bool invoke(godot::String function, godot::Array args);

protected:
    static void _bind_methods();

public:
    PythonBridge();
    ~PythonBridge();
    godot::Variant with_gil(godot::Callable callback);
    godot::String last_error() const;
    bool execute(godot::String code);
    godot::String evaluate(godot::String expression);
    godot::Ref<PythonBuffer> current_buffer() const;
    godot::Ref<PythonBuffer> call_buffer(godot::String function, godot::Array args);
    bool call_array(godot::String function, godot::Array args);
    bool share(godot::String expression);
    int64_t count() const;
    godot::String buffer_format() const;
    double read_number(int64_t index) const;
    int64_t address() const;
    int64_t size() const;
    int64_t read_byte(int64_t index) const;
    bool write_byte(int64_t index, int64_t value);
};
