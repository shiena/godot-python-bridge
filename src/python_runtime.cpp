#include "python_runtime.hpp"
#include "runtime_config.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <cstdlib>
#include <dlfcn.h>
#endif
#include <cstdio>
#include <filesystem>
#include <mutex>

namespace py {
namespace {
namespace fs = std::filesystem;
using godot::String;
fs::path loaded_path;

#ifdef _WIN32
std::wstring environment(const wchar_t *name) {
    DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
    if (!size) return {};
    std::wstring value(size, L'\0');
    DWORD length = GetEnvironmentVariableW(name, value.data(), size);
    if (length >= size) return {};
    value.resize(length);
    return value;
}

fs::path runtime_path() {
    auto dll = environment(L"PYTHONNET_PYDLL");
    if (!dll.empty()) return dll;
    auto home = environment(L"PYTHONHOME");
    if (!home.empty()) return fs::path(home) / L"python3.dll";

    // Preserve the original layout for projects with a bundled runtime.
    HMODULE self;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&runtime_path), &self)) return {};
    std::wstring path(32768, L'\0');
    DWORD length = GetModuleFileNameW(self, path.data(), path.size());
    if (!length || length >= path.size()) return {};
    path.resize(length);
    return fs::path(path).parent_path() / L"python3.dll";
}

constexpr auto path_separator = L';';
#else
std::wstring environment(const wchar_t *name) {
    const char *value = std::getenv(String(name).utf8().get_data());
    return value ? std::wstring(String::utf8(value).wide_string().get_data()) : std::wstring();
}

fs::path runtime_path() {
    const char *path = std::getenv("PYTHONNET_PYDLL");
    return path ? path : "";
}
constexpr auto path_separator = L':';
#endif

// Explicit application paths also work with an isolated Windows ._pth file.
bool add_application_paths() {
    std::wstring paths = config.library.empty() ? environment(L"PYTHONBRIDGE_PATH") : L"";
    for (auto &path : config.paths) {
        if (!paths.empty()) paths += path_separator;
        paths += String::utf8(path.generic_u8string().c_str()).wide_string().get_data();
    }
    PyObject *search = PySys_GetObject("path");
    if (!search) return false;
    while (!paths.empty()) {
        size_t separator = paths.rfind(path_separator);
        size_t start = separator == std::wstring::npos ? 0 : separator + 1;
        if (start < paths.size()) {
            PyObject *entry = PyUnicode_FromWideChar(paths.data() + start, paths.size() - start);
            if (!entry) return false;
            int present = PySequence_Contains(search, entry);
            bool ok = present > 0 || (present == 0 && PyList_Insert(search, 0, entry) == 0);
            Py_DecRef(entry);
            if (!ok) return false;
        }
        if (!start) break;
        paths.resize(separator);
    }
    return true;
}

String load_runtime() {
    fs::path dll = config.library.empty() ? runtime_path() : config.library;
#ifdef _WIN32
    if (!dll.is_absolute()) return "Set PYTHONNET_PYDLL to an absolute Python DLL path";
    dll.make_preferred();
    HMODULE module = LoadLibraryExW(dll.c_str(), nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!module) {
        DWORD code = GetLastError();
        return String("Cannot load ") + String(dll.c_str()) + " (Windows error " + String::num_int64(code) + ")";
    }

    auto resolve = GetProcAddress;
    auto unload = FreeLibrary;
#else
    if (!dll.is_absolute()) return "Set PYTHONNET_PYDLL to an absolute libpython path";
    // Native Python modules resolve their CPython imports from the global namespace.
    void *module = dlopen(dll.c_str(), RTLD_NOW | RTLD_GLOBAL);
    if (!module) return String("Cannot load ") + String::utf8(dlerror());
    auto resolve = dlsym;
    auto unload = dlclose;
#endif

#define LOAD_SYMBOL(name) \
    name = reinterpret_cast<decltype(name)>(resolve(module, #name)); \
    if (!name) { unload(module); return "Missing CPython symbol: " #name; }
    BRIDGE_PYTHON_SYMBOLS(LOAD_SYMBOL)
#undef LOAD_SYMBOL

    int major = 0, minor = 0;
    if (std::sscanf(Py_GetVersion(), "%d.%d", &major, &minor) != 2 || major != 3 || minor < 11) {
        unload(module);
        return "CPython 3.11 or later in the 3.x series is required";
    }
    // CPython and its buffers live for the lifetime of the process.
    const bool existing = Py_IsInitialized();
    PyGILState_STATE state{};
    if (existing) {
        state = PyGILState_Ensure();
    } else {
#ifdef _WIN32
        const auto root = config.home.empty() ? dll.parent_path() : config.home;
        const auto tag = "python3" + std::to_string(minor);
        // Py_SetPythonHome overrides Windows ._pth discovery.
        auto pth = root / (tag + "._pth");
        if (GetFileAttributesW(pth.c_str()) == INVALID_FILE_ATTRIBUTES) {
            if (GetFileAttributesW((root / (tag + ".zip")).c_str()) == INVALID_FILE_ATTRIBUTES &&
                    GetFileAttributesW((root / "Lib" / "encodings").c_str()) == INVALID_FILE_ATTRIBUTES) {
                unload(module);
                return "Missing Python standard library next to the runtime DLL";
            }
            static const std::wstring home = root.wstring();
            Py_SetPythonHome(home.c_str());
        }
#else
        const char *configured = std::getenv("PYTHONHOME");
        const auto lib = "python3." + std::to_string(minor);
        auto root = dll.parent_path().parent_path();
        if (!config.home.empty()) root = config.home;
        else if (configured && *configured) root = configured;
        else if (root.filename() == "lib") root = root.parent_path();
        std::error_code ec;
        if (!root.is_absolute() || !fs::is_regular_file(root / "lib" / lib / "encodings" / "__init__.py", ec)) {
            unload(module);
            return "Set PYTHONHOME to the Python prefix containing lib/" + String::utf8(lib.c_str()) + "/encodings";
        }
        static const std::wstring home = String::utf8(root.c_str()).wide_string().get_data();
        Py_SetPythonHome(home.c_str());
#endif
        Py_InitializeEx(0);
    }
    bool ok = add_application_paths();
    if (!ok) PyErr_Clear();
    if (existing) PyGILState_Release(state);
    else PyEval_SaveThread();
    if (!ok) return "Could not configure PYTHONBRIDGE_PATH";
    loaded_path = dll;
    return {};
}
}

godot::String library_path() {
#ifdef _WIN32
    return String(loaded_path.c_str());
#else
    return String::utf8(loaded_path.c_str());
#endif
}

godot::String initialize() {
    std::lock_guard guard(runtime_mutex);
    if (ready) return {};
    auto error = load_runtime();
    ready = error.is_empty();
    return error;
}
}
