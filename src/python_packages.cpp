#include "python_bridge.hpp"
#include "runtime_config.hpp"
#include <godot_cpp/classes/file_access.hpp>

using namespace godot;

namespace {
constexpr char packages[] = R"py(
def tool(action, items):
    import importlib
    import traceback
    from importlib import metadata
    if action == "list":
        versions = {}
        for dist in metadata.distributions():
            if dist.name:
                versions.setdefault(dist.name, dist.version)
        return versions

    rows, problems = [], []
    if action == "file":
        items = items.lstrip("\ufeff").splitlines()
    for item in items:
        if action == "file":
            item = item.strip()
            if not item or item.startswith("#"):
                continue
            item = item.split(" #", 1)[0].strip()
        row = {"name": str(item), "status": "ok", "message": "", "traceback": ""}
        rows.append(row)
        try:
            if not isinstance(item, str) or not item.strip():
                raise ValueError("Expected a nonempty string")
            if action == "imports":
                importlib.import_module(item)
            else:
                from packaging.requirements import Requirement
                req = Requirement(item)
                if req.url or req.extras:
                    raise ValueError("URLs and extras are not supported")
                row.update(name=req.name, required=str(req.specifier), installed=None)
                if req.marker and not req.marker.evaluate():
                    row["status"] = "skipped"
                    continue
                try:
                    version = metadata.version(req.name)
                except metadata.PackageNotFoundError:
                    row.update(status="missing", message=f"{req.name} is not installed")
                else:
                    row["installed"] = version
                    if req.specifier and not req.specifier.contains(version):
                        row.update(status="incompatible",
                                   message=f"{req.name} {version} does not satisfy {req.specifier}")
        except (Exception, SystemExit) as exc:
            row.update(status="import_error" if action == "imports" else "error",
                       message=f"{item}: {exc}", traceback=traceback.format_exc())
        if row["status"] != "ok":
            problems.append(row)
    return {"ok": not problems, "packages": rows, "problems": problems}
)py";

Dictionary failure(String message) {
    Dictionary issue, report;
    issue["message"] = message;
    issue["status"] = "error";
    issue["traceback"] = "";
    issue["name"] = "";
    report["ok"] = false;
    report["packages"] = Array();
    report["problems"] = Array::make(issue);
    return report;
}
}

Dictionary PythonBridge::check_dependencies(const char *action, const Variant &input) {
    Variant report = run_tool(packages, action, input);
    if (report.get_type() != Variant::DICTIONARY) return failure(last_traceback());
    return report;
}

Dictionary PythonBridge::check_requirements(String path) {
    auto file = FileAccess::open(path, FileAccess::READ);
    if (file.is_null()) return failure("Cannot read " + path);
    return check_dependencies("file", file->get_as_text());
}

Dictionary PythonBridge::check_packages(Array requirements) {
    return check_dependencies("packages", requirements);
}

Dictionary PythonBridge::check_imports(Array names) {
    return check_dependencies("imports", names);
}

Dictionary PythonBridge::installed_packages() {
    Variant result = run_tool(packages, "list", Variant());
    if (result.get_type() != Variant::DICTIONARY) return {};
    return result;
}

Dictionary PythonBridge::diagnostics(bool redact_paths) {
    Dictionary report = runtime_info();
    report["godot_version"] = String::utf8(godot::gdextension_interface::godot_version.string);
    if (redact_paths) {
        report.erase("python_home");
        report.erase("python_library");
        report.erase("sys_path");
    }
    report["environment_type"] = PythonRuntime::get_config().get("type", "environment");
    report["resources"] = memory_stats();
    report["packages"] = installed_packages();
    if (!last_error().is_empty()) report["packages_error"] = true;
    return report;
}
