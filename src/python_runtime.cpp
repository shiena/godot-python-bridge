#include "python_runtime.hpp"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <filesystem>
#include <mutex>

namespace py {
namespace {
namespace fs = std::filesystem;
using godot::String;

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

// Explicit application paths also work with an isolated Windows ._pth file.
bool add_application_paths() {
    std::wstring paths = environment(L"PYTHONBRIDGE_PATH");
    PyObject *search = PySys_GetObject("path");
    if (!search) return false;
    while (!paths.empty()) {
        size_t separator = paths.rfind(L';');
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
    fs::path dll = runtime_path();
    if (!dll.is_absolute()) return "Set PYTHONNET_PYDLL to an absolute Python DLL path";
    dll.make_preferred();
    HMODULE module = LoadLibraryExW(dll.c_str(), nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!module) {
        DWORD code = GetLastError();
        return String("Cannot load ") + String(dll.c_str()) + " (Windows error " + String::num_int64(code) + ")";
    }

#define LOAD_SYMBOL(name) \
    name = reinterpret_cast<decltype(name)>(GetProcAddress(module, #name)); \
    if (!name) { FreeLibrary(module); return "Missing CPython symbol: " #name; }
    BRIDGE_PYTHON_SYMBOLS(LOAD_SYMBOL)
#undef LOAD_SYMBOL

    int major = 0, minor = 0;
    if (std::sscanf(Py_GetVersion(), "%d.%d", &major, &minor) != 2 || major != 3 || minor < 11) {
        FreeLibrary(module);
        return "CPython 3.11 or later in the 3.x series is required";
    }
    // CPython and its buffers live for the lifetime of the process.
    const bool existing = Py_IsInitialized();
    PyGILState_STATE state{};
    if (existing) {
        state = PyGILState_Ensure();
    } else {
        const auto root = dll.parent_path();
        const auto tag = "python3" + std::to_string(minor);
        // Py_SetPythonHome overrides Windows ._pth discovery.
        auto pth = root / (tag + "._pth");
        if (GetFileAttributesW(pth.c_str()) == INVALID_FILE_ATTRIBUTES) {
            if (GetFileAttributesW((root / (tag + ".zip")).c_str()) == INVALID_FILE_ATTRIBUTES &&
                    GetFileAttributesW((root / "Lib" / "encodings").c_str()) == INVALID_FILE_ATTRIBUTES) {
                FreeLibrary(module);
                return "Missing Python standard library next to the runtime DLL";
            }
            static const std::wstring home = root.wstring();
            Py_SetPythonHome(home.c_str());
        }
        Py_InitializeEx(0);
    }
    bool ok = add_application_paths();
    if (!ok) PyErr_Clear();
    if (existing) PyGILState_Release(state);
    else PyEval_SaveThread();
    if (!ok) return "Could not configure PYTHONBRIDGE_PATH";
    return {};
}
}

godot::String initialize() {
    static std::mutex mutex;
    static bool ready = false;
    std::lock_guard guard(mutex);
    if (ready) return {};
    auto error = load_runtime();
    ready = error.is_empty();
    return error;
}
}
