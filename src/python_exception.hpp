#pragma once

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/string.hpp>

// Store text only so a saved exception cannot keep Python frames alive.
class PythonException : public godot::RefCounted {
    GDCLASS(PythonException, godot::RefCounted)
    friend class PythonBridge;
    godot::String name;
    godot::String detail;
    godot::String trace;

protected:
    static void _bind_methods() {
        godot::ClassDB::bind_method(godot::D_METHOD("type_name"), &PythonException::type_name);
        godot::ClassDB::bind_method(godot::D_METHOD("message"), &PythonException::message);
        godot::ClassDB::bind_method(godot::D_METHOD("traceback"), &PythonException::traceback);
    }

public:
    godot::String type_name() const { return name; }
    godot::String message() const { return detail; }
    godot::String traceback() const { return trace; }
};
