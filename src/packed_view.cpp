#include "packed_view.hpp"
#include "python_runtime.hpp"

using namespace godot;

namespace py {
namespace {
// Keep a typed copy-on-write handle, not a borrowed pointer into a Variant.
struct Exporter {
    PyObject_HEAD
    void *owner;
    void (*destroy)(void *);
    const void *data;
    Py_ssize_t bytes;
};

void release(PyObject *self) {
    auto *obj = reinterpret_cast<Exporter *>(self);
    auto *type = Py_TYPE(self);
    obj->destroy(obj->owner);
    PyObject_Free(self);
    Py_DecRef(reinterpret_cast<PyObject *>(type));
}

int get_buffer(PyObject *self, Py_buffer *view, int flags) {
    auto *obj = reinterpret_cast<Exporter *>(self);
    return PyBuffer_FillInfo(view, self, const_cast<void *>(obj->data), obj->bytes, 1, flags);
}

template<class T>
void retain(Exporter *obj, const Variant &value) {
    auto *array = new T(value);
    obj->owner = array;
    obj->destroy = [](void *ptr) { delete static_cast<T *>(ptr); };
    obj->bytes = array->size() * sizeof(*array->ptr());
    obj->data = array->ptr();
}
}

PyObject *packed_view(const Variant &array) {
    static PyType_Slot slots[] = {
        {Py_bf_getbuffer, reinterpret_cast<void *>(get_buffer)},
        {Py_tp_dealloc, reinterpret_cast<void *>(release)},
        {0, nullptr}
    };
    static PyType_Spec spec = {"python_bridge.PackedArray", sizeof(Exporter), 0,
            Py_TPFLAGS_DEFAULT | Py_TPFLAGS_DISALLOW_INSTANTIATION, slots};
    static PyObject *type = PyType_FromSpec(&spec);
    if (!type) return nullptr;
    Owned owner(PyType_GenericAlloc(reinterpret_cast<PyTypeObject *>(type), 0));
    if (!owner) return nullptr;
    auto *obj = reinterpret_cast<Exporter *>(owner.get());
    const char *format = "B";
    switch (array.get_type()) {
        case Variant::PACKED_INT32_ARRAY: retain<PackedInt32Array>(obj, array); format = "i"; break;
        case Variant::PACKED_INT64_ARRAY: retain<PackedInt64Array>(obj, array); format = "q"; break;
        case Variant::PACKED_FLOAT32_ARRAY: retain<PackedFloat32Array>(obj, array); format = "f"; break;
        case Variant::PACKED_FLOAT64_ARRAY: retain<PackedFloat64Array>(obj, array); format = "d"; break;
        case Variant::PACKED_VECTOR3_ARRAY:
            static_assert(sizeof(Vector3) == 3 * sizeof(real_t));
            retain<PackedVector3Array>(obj, array);
            format = sizeof(real_t) == 4 ? "f" : "d";
            break;
        default: retain<PackedByteArray>(obj, array); break;
    }
    Owned bytes(PyMemoryView_FromObject(owner.get()));
    if (!bytes || format[0] == 'B') return bytes.release();
    Owned cast(PyObject_GetAttrString(bytes.get(), "cast"));
    if (!cast) return nullptr;
    Owned args(Py_BuildValue("(s)", format));
    return args ? PyObject_CallObject(cast.get(), args.get()) : nullptr;
}
}
