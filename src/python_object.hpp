#pragma once

#include "python_bridge.hpp"

class PythonObject : public godot::RefCounted {
    GDCLASS(PythonObject, godot::RefCounted)
    friend class PythonBridge;
    godot::Ref<PythonBridge> bridge;
    PyObject *value = nullptr;

    friend class PythonCallback;
    template<class Result, class Operation>
    Result access(Operation operation) const;

    godot::Variant inspect_object(const char *action) const;

protected:
    static void _bind_methods();

public:
    ~PythonObject();
    godot::Callable as_callable() const;
    bool iter_init(godot::Array state) const;
    bool iter_next(godot::Array state) const;
    godot::Ref<PythonObject> iter_get(godot::Array state) const;
    godot::Variant to_variant() const;
    godot::Dictionary as_dictionary() const;
    godot::Array get_members() const;
    godot::Array get_methods() const;
    godot::Array get_classes() const;
    godot::Dictionary get_signature() const;
    godot::String get_docstring() const;
    godot::Dictionary get_annotations() const;
    bool is_python_class() const;
    bool is_module() const;
    godot::Dictionary describe() const;
    bool is_callable() const;
    bool is_iterable() const;
    bool is_instance(const godot::Ref<PythonObject> &type) const;
    godot::Ref<PythonObject> invoke_method(godot::String name, godot::Array args, godot::Dictionary kwargs) const;
    bool has_attr(godot::String name) const;
    bool del_attr(godot::String name);
    bool set_item(godot::Variant key, godot::Variant item);
    bool del_item(godot::Variant key);
    int64_t length() const;
    bool contains(godot::Variant item) const;
    godot::String repr() const;
    godot::Ref<PythonObject> get_attr(godot::String name) const;
    bool set_attr(godot::String name, godot::Variant item);
    godot::Ref<PythonObject> get_item(godot::Variant key) const;
    godot::Ref<PythonObject> invoke(godot::Array args, godot::Dictionary kwargs) const;
    godot::Dictionary invoke_captured(godot::Array args, godot::Dictionary kwargs) const;
    godot::Ref<PythonBuffer> as_contiguous_buffer() const;
    godot::Ref<PythonBuffer> as_buffer() const;
    int64_t as_int() const;
    double as_float() const;
    bool as_bool() const;
    godot::String as_string() const;
    godot::Array as_array() const;
    bool is_none() const;
    godot::String type_name() const;
};
