#include "runtime_config.hpp"
#include <godot_cpp/core/class_db.hpp>
#include <fstream>
#include <set>

using namespace godot;
namespace fs = std::filesystem;
namespace {
std::string error;

String text(const fs::path &p) {
    return String::utf8(p.generic_u8string().c_str());
}

bool file(const fs::path &p) {
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

bool directory(const fs::path &p) {
    std::error_code ec;
    return fs::is_directory(p, ec);
}

std::string version_of(const fs::path &path) {
    auto name = text(path.filename());
#ifdef _WIN32
    if (!name.begins_with("python3") || !name.ends_with(".dll")) return {};
    auto minor = name.trim_prefix("python3").trim_suffix(".dll");
#else
    if (!name.begins_with("libpython3.") || !name.contains(".so")) return {};
    auto minor = name.trim_prefix("libpython3.").get_slice(".so", 0);
#endif
    if (!minor.is_valid_int() || minor.to_int() < 11) return {};
    return "3." + std::string(minor.utf8().get_data());
}

bool native_binary(const fs::path &path) {
    std::ifstream stream(path, std::ios::binary);
#ifdef _WIN32
    uint32_t offset = 0;
    char magic[2];
    if (!stream.read(magic, 2) || magic[0] != 'M' || magic[1] != 'Z') return false;
    stream.seekg(60);
    if (!stream.read(reinterpret_cast<char *>(&offset), 4)) return false;
    stream.seekg(offset);
    char pe[6];
    return stream.read(pe, 6) && std::string(pe, 6) == std::string("PE\0\0\x64\x86", 6);
#else
    unsigned char header[20];
    if (!stream.read(reinterpret_cast<char *>(header), 20)) return false;
#ifdef __aarch64__
    constexpr int machine = 183;
#else
    constexpr int machine = 62;
#endif
    return std::string(reinterpret_cast<char *>(header), 6) == "\x7f" "ELF\x02\x01" &&
            header[18] == machine && header[19] == 0;
#endif
}

std::string check(const py::Configuration &c) {
    if (!file(c.library) || !native_binary(c.library)) return "Missing or incompatible Python library";
#ifdef _WIN32
    auto tag = "python3" + c.version.substr(2);
    if (!file(c.home / (tag + ".zip")) && !file(c.home / "Lib/encodings/__init__.py"))
#else
    if (!file(c.home / "lib" / ("python" + c.version) / "encodings/__init__.py"))
#endif
        return "Missing Python standard library";
    for (auto &p : c.paths)
        if (!p.is_absolute() || (!directory(p) && !file(p))) return "Invalid module path: " + p.generic_u8string();
    return {};
}

std::string resolve(Dictionary options, py::Configuration &c) {
    for (int i = 0; i < options.size(); ++i) {
        String key = options.keys()[i];
        if (key != "home" && key != "venv" && key != "paths" && key != "library")
            return "Unknown PythonRuntime option";
        if (key != "paths" && options[key].get_type() != Variant::STRING) return "Expected a path string";
    }
    auto path = [&](String key) { return fs::u8path(String(options.get(key, "")).utf8().get_data()); };
    c.home = path("home");
    c.venv = path("venv");
    c.library = path("library");
    if (!c.venv.empty() && !c.home.empty()) return "Choose home or venv";
    if (c.home.empty() && c.venv.empty() && c.library.empty()) return "Specify home, library or venv";
    Variant paths = options.get("paths", Array());
    if (paths.get_type() != Variant::ARRAY && paths.get_type() != Variant::PACKED_STRING_ARRAY)
        return "Expected an array of paths";
    Array extra = paths;
    for (int i = 0; i < extra.size(); ++i) {
        if (extra[i].get_type() != Variant::STRING) return "Expected a module path string";
        c.paths.push_back(fs::u8path(String(extra[i]).utf8().get_data()));
    }
    if (!c.venv.empty()) {
        if (!c.venv.is_absolute()) return "Expected an absolute venv directory";
        std::ifstream cfg(c.venv / "pyvenv.cfg");
        std::string line;
        while (std::getline(cfg, line)) {
            auto s = String::utf8(line.c_str());
            auto pos = s.find("=");
            if (pos < 0) continue;
            auto key = s.left(pos).strip_edges();
            auto value = s.substr(pos + 1).strip_edges();
            if (key == "home") c.home = fs::u8path(value.utf8().get_data());
            if (key == "version" || key == "version_info")
                c.version = (value.get_slice(".", 0) + "." + value.get_slice(".", 1)).utf8().get_data();
        }
        if (c.home.empty()) return "Missing home in pyvenv.cfg";
#ifndef _WIN32
        if (c.home.filename() == "bin") c.home = c.home.parent_path();
#endif
    }
    if (!c.library.empty() && !c.library.is_absolute()) return "Expected an absolute library path";
    if (c.home.empty()) {
        c.home = c.library.parent_path();
#ifndef _WIN32
        if (c.home.parent_path().filename() == "lib") c.home = c.home.parent_path();
        c.home = c.home.parent_path();
#endif
    }
    if (!c.home.is_absolute() || !directory(c.home)) return "Expected an absolute Python home directory";
    if (c.library.empty()) {
#ifdef _WIN32
        std::vector<fs::path> dirs{c.home};
#elif defined(__aarch64__)
        std::vector<fs::path> dirs{c.home / "lib", c.home / "lib64", c.home / "lib/aarch64-linux-gnu"};
#else
        std::vector<fs::path> dirs{c.home / "lib", c.home / "lib64", c.home / "lib/x86_64-linux-gnu"};
#endif
        std::set<fs::path> found;
        for (auto &dir : dirs) {
            std::error_code ec;
            for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
                auto v = version_of(it->path());
                if (v.empty() || (!c.version.empty() && v != c.version) || !file(it->path())) continue;
                auto candidate = fs::canonical(it->path(), ec);
                if (!ec) found.insert(candidate);
            }
        }
        if (found.size() != 1) return "Expected one versioned Python library; specify library explicitly";
        c.library = *found.begin();
    }
    auto version = version_of(c.library);
    if (version.empty() || (!c.version.empty() && version != c.version))
        return "Expected a matching CPython 3.11+ versioned library";
    c.version = version;
    c.type = directory(c.home / "conda-meta") ? "conda" : "standard";
#ifdef _WIN32
    if (file(c.home / ("python3" + version.substr(2) + "._pth"))) c.type = "embedded";
#endif
    if (!c.venv.empty()) {
        c.type = "venv";
#ifdef _WIN32
        c.paths.push_back(c.venv / "Lib/site-packages");
#else
        c.paths.push_back(c.venv / "lib" / ("python" + version) / "site-packages");
#endif
    }
    return check(c);
}

Dictionary describe_config(const py::Configuration &c) {
    Dictionary d;
    d["valid"] = true;
    d["type"] = String::utf8(c.type.c_str());
    d["version"] = String::utf8(c.version.c_str());
    d["home"] = text(c.home);
    d["library"] = text(c.library);
    d["venv"] = text(c.venv);
#ifdef __aarch64__
    d["architecture"] = "arm64";
#else
    d["architecture"] = "x86_64";
#endif
    Array paths;
    for (auto &path : c.paths) paths.append(text(path));
    d["paths"] = paths;
    return d;
}
}

bool PythonRuntime::configure(Dictionary options) {
    std::lock_guard guard(py::runtime_mutex);
    if (py::ready) {
        error = "Python is already initialized";
        return false;
    }
    py::Configuration next;
    error = resolve(options, next);
    if (!error.empty()) return false;
    py::config = std::move(next);
    return true;
}

Dictionary PythonRuntime::detect(String path) {
    Dictionary options;
    options[file(fs::u8path(path.utf8().get_data()) / "pyvenv.cfg") ? "venv" : "home"] = path;
    py::Configuration candidate;
    auto problem = resolve(options, candidate);
    if (problem.empty()) return describe_config(candidate);
    Dictionary d;
    d["valid"] = false;
    d["error"] = String::utf8(problem.c_str());
    return d;
}

Dictionary PythonRuntime::get_config() {
    std::lock_guard guard(py::runtime_mutex);
    return py::config.library.empty() ? Dictionary() : describe_config(py::config);
}

bool PythonRuntime::validate() {
    std::lock_guard guard(py::runtime_mutex);
    error = check(py::config);
    return error.empty();
}

bool PythonRuntime::is_initialized() {
    std::lock_guard guard(py::runtime_mutex);
    return py::ready;
}

String PythonRuntime::last_error() {
    std::lock_guard guard(py::runtime_mutex);
    return String::utf8(error.c_str());
}

void PythonRuntime::_bind_methods() {
    ClassDB::bind_static_method("PythonRuntime", D_METHOD("configure", "options"), &PythonRuntime::configure);
    ClassDB::bind_static_method("PythonRuntime", D_METHOD("detect", "path"), &PythonRuntime::detect);
    ClassDB::bind_static_method("PythonRuntime", D_METHOD("get_config"), &PythonRuntime::get_config);
    ClassDB::bind_static_method("PythonRuntime", D_METHOD("validate"), &PythonRuntime::validate);
    ClassDB::bind_static_method("PythonRuntime", D_METHOD("is_initialized"), &PythonRuntime::is_initialized);
    ClassDB::bind_static_method("PythonRuntime", D_METHOD("last_error"), &PythonRuntime::last_error);
}
