#include "python_bridge.hpp"
#include "python_deferred.hpp"
#include "godot_proxy.hpp"
#include "gil.hpp"

using namespace godot;

namespace {
// Only the handler owns post. Its closure never retains the originating bridge.
constexpr char install_handler[] = R"py(
import logging

def install(post, name, level):
    class BridgeHandler(logging.Handler):
        def emit(self, record):
            try:
                self.post(record.levelno, record.name, self.format(record))
            except Exception:
                self.handleError(record)

    logger = logging.getLogger(name)
    handler = BridgeHandler(level)
    handler.post = post
    def detach():
        logger.removeHandler(handler)
        handler.close()
    logger.addHandler(handler)
    return detach
)py";
}

bool PythonBridge::remove_handler() {
    if (!detach_logging) return true;
    py::Owned detach(detach_logging);
    detach_logging = nullptr;
    ++log_generation;
    py::Owned result(py::PyObject_CallObject(detach.get(), nullptr));
    return result.get() != nullptr;
}

bool PythonBridge::disable_logging() {
    if (!GodotProxy::is_main_thread()) return false;
    auto guard = enter();
    if (!guard || !scope) return false;
    Gil gil;
    clear_error();
    return remove_handler() || fail();
}

bool PythonBridge::enable_logging(String logger, int64_t level, int64_t capacity) {
    if (!GodotProxy::is_main_thread()) return false;
    auto guard = enter();
    if (!guard || !scope) return false;
    clear_error();
    if (capacity < 1 || level < 0) {
        error = "Expected a positive logging capacity and a nonnegative level";
        return false;
    }
    Gil gil;
    if (!remove_handler()) return fail();
    Ref<PythonDeferred> queue;
    queue.instantiate();
    queue->stats = stats;
    queue->bridge_id = get_instance_id();
    queue->capacity = size_t(capacity);
    queue->policy = QUEUE_DROP_OLDEST;
    queue->log_generation = ++log_generation;

    py::Owned globals(py::PyDict_New());
    py::Owned module_name(py::Py_BuildValue("s", "python_bridge_logging"));
    if (!globals || !module_name ||
            py::PyDict_SetItemString(globals.get(), "__name__", module_name.get()) < 0 ||
            py::PyDict_SetItemString(globals.get(), "__builtins__", py::PyEval_GetBuiltins()) < 0)
        return fail();
    py::Owned code(py::Py_CompileString(install_handler, "<python_bridge_logging>", Py_file_input));
    py::Owned loaded(code ? py::PyEval_EvalCode(code.get(), globals.get(), globals.get()) : nullptr);
    if (!loaded) return fail();
    PyObject *install = py::PyDict_GetItemString(globals.get(), "install");
    py::Owned post(queue->function(this));
    py::Owned name(argument(logger));
    py::Owned threshold(py::PyLong_FromLongLong(level));
    if (!install || !post || !name || !threshold) return fail();
    detach_logging = py::PyObject_CallFunctionObjArgs(install, post.get(), name.get(), threshold.get(), nullptr);
    return detach_logging || fail();
}
