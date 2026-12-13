#pragma once

#include <Python.h>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_int64_array.hpp>
#include <mutex>

class PythonBuffer : public godot::RefCounted {
    GDCLASS(PythonBuffer, godot::RefCounted)
    friend class PythonBridge;
    Py_buffer view{};
    mutable std::mutex data_mutex;

    template<class T> double load_number(int64_t i) const;

protected:
    static void _bind_methods();

public:
    godot::PackedByteArray copy_bytes() const;
    godot::PackedInt64Array shape() const;
    int64_t ndim() const { return view.ndim; }
    godot::PackedFloat32Array copy_float32() const;
    ~PythonBuffer();
    int64_t count() const;
    godot::String buffer_format() const;
    double read_number(int64_t index) const;
    int64_t address() const;
    int64_t size() const;
    int64_t read_byte(int64_t index) const;
    bool write_byte(int64_t index, int64_t value);
};
