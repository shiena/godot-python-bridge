#pragma once
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <filesystem>
#include <mutex>
#include <vector>

namespace py {
struct Configuration {
    std::filesystem::path home, library, venv;
    std::vector<std::filesystem::path> paths;
    std::string version, type;
};
inline Configuration config;
inline std::mutex runtime_mutex;
inline bool ready = false;
}

class PythonRuntime : public godot::RefCounted {
    GDCLASS(PythonRuntime, godot::RefCounted)
protected:
    static void _bind_methods();
public:
    static bool configure(godot::Dictionary options);
    static godot::Dictionary detect(godot::String path);
    static godot::Dictionary get_config();
    static bool validate();
    static bool is_initialized();
    static godot::String last_error();
};
