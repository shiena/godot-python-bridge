#include "python_bridge.hpp"
#include "python_buffer.hpp"
#include "python_object.hpp"
#include "godot_proxy.hpp"
#include "python_deferred.hpp"
#include "python_job.hpp"
#include "runtime_config.hpp"

#include <godot_cpp/godot.hpp>

using namespace godot;

void initialize_bridge(ModuleInitializationLevel level) {
    if (level == MODULE_INITIALIZATION_LEVEL_SCENE) {
        GodotProxy::initialize();
        GDREGISTER_ABSTRACT_CLASS(PythonRuntime);
        GDREGISTER_ABSTRACT_CLASS(PythonException);
        GDREGISTER_CLASS(PythonBuffer);
        GDREGISTER_ABSTRACT_CLASS(PythonObject);
        GDREGISTER_ABSTRACT_CLASS(PythonJob);
        GDREGISTER_CLASS(PythonBridge);
        GDREGISTER_INTERNAL_CLASS(PythonDeferred);
    }
}

void terminate_bridge(ModuleInitializationLevel level) {
    if (level == MODULE_INITIALIZATION_LEVEL_SCENE) PythonJob::shutdown();
}

extern "C" GDExtensionBool GDE_EXPORT python_bridge_init(
    GDExtensionInterfaceGetProcAddress get_proc, GDExtensionClassLibraryPtr library,
    GDExtensionInitialization *init) {
    GDExtensionBinding::InitObject binding(get_proc, library, init);
    binding.register_initializer(initialize_bridge);
    binding.register_terminator(terminate_bridge);
    binding.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
    return binding.init();
}
