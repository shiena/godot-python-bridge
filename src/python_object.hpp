#pragma once

#include "python_bridge.hpp"

class PythonObject : public godot::RefCounted {
    GDCLASS(PythonObject, godot::RefCounted)
    friend class PythonBridge;
    godot::Ref<PythonBridge> bridge;
    PyObject *value = nullptr;

    template<class Result, class Operation>
    Result access(Operation operation) const;

protected:
    static void _bind_methods();

public:
    ~PythonObject();
    godot::Ref<PythonObject> get_attr(godot::String name) const;
    bool set_attr(godot::String name, godot::Variant item);
    godot::Ref<PythonObject> get_item(godot::Variant key) const;
    godot::Ref<PythonObject> invoke(godot::Array args) const;
    godot::Dictionary invoke_captured(godot::Array args) const;
    godot::Ref<PythonBuffer> as_buffer() const;
    int64_t as_int() const;
    double as_float() const;
    bool as_bool() const;
    godot::String as_string() const;
    godot::Array as_array() const;
    bool is_none() const;
    godot::String type_name() const;
};
