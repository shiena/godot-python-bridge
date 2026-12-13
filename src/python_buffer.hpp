#pragma once

#include <Python.h>
#include "bridge_stats.hpp"
#include <memory>
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_int64_array.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_float64_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <mutex>

class PythonBuffer : public godot::RefCounted {
    GDCLASS(PythonBuffer, godot::RefCounted)
    friend class PythonBridge;
    std::shared_ptr<BridgeStats> stats;
    Py_buffer view{};
    mutable std::mutex data_mutex;

    template<class Array> Array copy_typed(const char *type) const;
    template<class T> double load_number(int64_t i) const;

protected:
    static void _bind_methods();

public:
    godot::String dtype() const;
    int64_t itemsize() const { return view.itemsize; }
    bool is_readonly() const { return view.readonly != 0; }
    godot::PackedInt64Array strides() const;
    double read_at(const godot::PackedInt64Array &indices) const;
    godot::PackedInt32Array copy_int32() const;
    godot::PackedInt64Array copy_int64() const;
    godot::PackedFloat64Array copy_float64() const;
    godot::PackedVector3Array copy_vector3() const;
    godot::Ref<godot::Image> to_image(godot::Image::Format format) const;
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
