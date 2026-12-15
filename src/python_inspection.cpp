#include "python_object.hpp"

using namespace godot;

namespace {
constexpr char inspection[] = R"py(
def tool(action, obj):
    import inspect

    def kind(value):
        if inspect.ismodule(value):
            return "module"
        if inspect.isclass(value):
            return "class"
        if isinstance(value, property):
            return "property"
        if isinstance(value, (staticmethod, classmethod)) or inspect.isroutine(value):
            return "method" if not inspect.ismodule(obj) else "function"
        return "attribute"

    def annotation(value):
        if value is inspect.Parameter.empty:
            return ""
        return value if isinstance(value, str) else inspect.formatannotation(value)

    def signature(value):
        if isinstance(value, (staticmethod, classmethod)):
            value = value.__func__
        result = dict(available=False, parameters=[], return_annotation="")
        try:
            sig = inspect.signature(value, eval_str=False)
        except (TypeError, ValueError):
            return result
        for p in sig.parameters.values():
            has_default = p.default is not p.empty
            default = ""
            if has_default:
                default = (repr(p.default) if type(p.default) in (str, int, float, bool, type(None))
                           else "<" + type(p.default).__name__ + ">")
            result["parameters"].append(dict(name=p.name, kind=p.kind.name,
                annotation=annotation(p.annotation), has_default=has_default, default=default))
        result.update(available=True, return_annotation=annotation(sig.return_annotation))
        return result

    if action == "is_module":
        return inspect.ismodule(obj)
    if action == "is_python_class":
        return inspect.isclass(obj)
    if action == "get_signature":
        return signature(obj)

    target = obj if inspect.ismodule(obj) or inspect.isclass(obj) or inspect.isroutine(obj) else type(obj)
    if action in ("get_annotations", "describe"):
        annotations = {k: annotation(v) for k, v in inspect.get_annotations(target, eval_str=False).items()}
        if action == "get_annotations":
            return annotations
    if action in ("get_docstring", "describe"):
        doc = inspect.getdoc(target) or ""
        if action == "get_docstring":
            return doc

    members, methods, classes, properties = [], [], [], []
    for name, member in inspect.getmembers_static(obj):
        if name.startswith("_"):
            continue
        category = kind(member)
        row = dict(name=name, kind=category)
        members.append(row)
        if category == "property":
            if action == "describe":
                properties.append(dict(row, readable=member.fget is not None, writable=member.fset is not None,
                    annotation=signature(member.fget)["return_annotation"] if member.fget else "",
                    docstring=member.__doc__ or ""))
        elif category == "class" and action in ("describe", "get_classes"):
            classes.append(dict(row, signature=signature(member)))
        elif category in ("method", "function") and action in ("describe", "get_methods"):
            method = dict(row, signature=signature(member))
            if action == "describe" and inspect.isclass(obj):
                binding = ("static" if isinstance(member, staticmethod) else
                           "class" if isinstance(member, classmethod) else "instance")
                method.update(binding=binding, docstring=inspect.getdoc(member) or "")
            methods.append(method)
    if action == "get_members":
        return members
    if action == "get_methods":
        return methods
    if action == "get_classes":
        return classes
    category = "instance" if target is not obj else kind(obj)
    if inspect.isfunction(obj) or inspect.isbuiltin(obj):
        category = "function"
    fields = []
    if inspect.isclass(obj):
        import dataclasses
        if dataclasses.is_dataclass(obj):
            writable = not obj.__dataclass_params__.frozen
            fields = [dict(name=f.name, annotation=annotation(f.type), writable=writable)
                      for f in dataclasses.fields(obj) if not f.name.startswith("_")]
    return dict(fields=fields, name=getattr(target, "__name__", ""), kind=category,
                module=target.__name__ if inspect.ismodule(target) else getattr(target, "__module__", ""),
                docstring=doc, annotations=annotations, signature=signature(obj),
                members=members, methods=methods, classes=classes, properties=properties)
)py";
}

Variant PythonObject::inspect_object(const char *action) const {
    if (bridge.is_null() || !value) return {};
    return bridge->run_tool(inspection, action, Variant(), value);
}

Array PythonObject::get_members() const {
    Variant result = inspect_object("get_members");
    if (result.get_type() != Variant::ARRAY) return {};
    return result;
}

Array PythonObject::get_methods() const {
    Variant result = inspect_object("get_methods");
    if (result.get_type() != Variant::ARRAY) return {};
    return result;
}

Array PythonObject::get_classes() const {
    Variant result = inspect_object("get_classes");
    if (result.get_type() != Variant::ARRAY) return {};
    return result;
}

Dictionary PythonObject::get_signature() const {
    Variant result = inspect_object("get_signature");
    if (result.get_type() != Variant::DICTIONARY) return {};
    return result;
}

String PythonObject::get_docstring() const {
    Variant result = inspect_object("get_docstring");
    if (result.get_type() != Variant::STRING) return {};
    return result;
}

Dictionary PythonObject::get_annotations() const {
    Variant result = inspect_object("get_annotations");
    if (result.get_type() != Variant::DICTIONARY) return {};
    return result;
}

bool PythonObject::is_python_class() const {
    Variant result = inspect_object("is_python_class");
    if (result.get_type() != Variant::BOOL) return {};
    return result;
}

bool PythonObject::is_module() const {
    Variant result = inspect_object("is_module");
    if (result.get_type() != Variant::BOOL) return {};
    return result;
}

Dictionary PythonObject::describe() const {
    Variant result = inspect_object("describe");
    if (result.get_type() != Variant::DICTIONARY) return {};
    return result;
}
