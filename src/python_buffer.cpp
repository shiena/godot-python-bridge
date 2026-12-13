#include "python_buffer.hpp"
#include "gil.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <cmath>
#include <cstring>

using namespace godot;

template<class T>
double PythonBuffer::load_number(int64_t i) const {
    T value;
    std::memcpy(&value, static_cast<const char *>(view.buf) + i * view.itemsize, sizeof(T));
    return static_cast<double>(value);
}

PackedByteArray PythonBuffer::copy_bytes() const {
    PackedByteArray result;
    if (!view.len || result.resize(view.len) != OK) return result;
    Gil lock;
    std::lock_guard guard(data_mutex);
    std::memcpy(result.ptrw(), view.buf, view.len);
    return result;
}

PackedInt64Array PythonBuffer::shape() const {
    PackedInt64Array dims;
    for (int i = 0; i < view.ndim; ++i) dims.push_back(view.shape ? view.shape[i] : count());
    return dims;
}

void PythonBuffer::_bind_methods() {
    ClassDB::bind_method(D_METHOD("dtype"), &PythonBuffer::dtype);
    ClassDB::bind_method(D_METHOD("itemsize"), &PythonBuffer::itemsize);
    ClassDB::bind_method(D_METHOD("is_readonly"), &PythonBuffer::is_readonly);
    ClassDB::bind_method(D_METHOD("strides"), &PythonBuffer::strides);
    ClassDB::bind_method(D_METHOD("read_at", "indices"), &PythonBuffer::read_at);
    ClassDB::bind_method(D_METHOD("copy_int32"), &PythonBuffer::copy_int32);
    ClassDB::bind_method(D_METHOD("copy_int64"), &PythonBuffer::copy_int64);
    ClassDB::bind_method(D_METHOD("copy_float64"), &PythonBuffer::copy_float64);
    ClassDB::bind_method(D_METHOD("copy_vector3"), &PythonBuffer::copy_vector3);
    ClassDB::bind_method(D_METHOD("to_image", "format"), &PythonBuffer::to_image);
    ClassDB::bind_method(D_METHOD("copy_bytes"), &PythonBuffer::copy_bytes);
    ClassDB::bind_method(D_METHOD("ndim"), &PythonBuffer::ndim);
    ClassDB::bind_method(D_METHOD("shape"), &PythonBuffer::shape);
    ClassDB::bind_method(D_METHOD("copy_float32"), &PythonBuffer::copy_float32);
    ClassDB::bind_method(D_METHOD("count"), &PythonBuffer::count);
    ClassDB::bind_method(D_METHOD("buffer_format"), &PythonBuffer::buffer_format);
    ClassDB::bind_method(D_METHOD("read_number", "index"), &PythonBuffer::read_number);
    ClassDB::bind_method(D_METHOD("address"), &PythonBuffer::address);
    ClassDB::bind_method(D_METHOD("size"), &PythonBuffer::size);
    ClassDB::bind_method(D_METHOD("read_byte", "index"), &PythonBuffer::read_byte);
    ClassDB::bind_method(D_METHOD("write_byte", "index", "value"), &PythonBuffer::write_byte);
}

String PythonBuffer::dtype() const {
    if (!view.obj) return {};
    const char code = view.format ? view.format[std::strlen(view.format) - 1] : 'B';
    const char *kind = (code == 'f' || code == 'd') ? "float" : (code >= 'A' && code <= 'Z') ? "uint" : "int";
    return String(kind) + String::num_int64(view.itemsize * 8);
}

PackedInt64Array PythonBuffer::strides() const {
    PackedInt64Array result;
    if (view.strides) {
        for (int i = 0; i < view.ndim; ++i) result.push_back(view.strides[i]);
    } else if (view.ndim == 1) {
        result.push_back(view.itemsize);
    }
    return result;
}

double PythonBuffer::read_at(const PackedInt64Array &indices) const {
    if (indices.size() != view.ndim || !count()) return NAN;
    int64_t flat = 0;
    for (int i = 0; i < view.ndim; ++i) {
        int64_t n = view.shape ? view.shape[i] : count();
        int64_t index = indices[i] < 0 ? indices[i] + n : indices[i];
        if (index < 0 || index >= n) return NAN;
        flat = flat * n + index;
    }
    return read_number(flat);
}

template<class Array>
Array PythonBuffer::copy_typed(const char *type) const {
    Array result;
    if (!count() || dtype() != type || view.itemsize != Py_ssize_t(sizeof(*result.ptr()))) return result;
    if (result.resize(count()) != OK) return result;
    Gil lock;
    std::lock_guard guard(data_mutex);
    std::memcpy(result.ptrw(), view.buf, view.len);
    return result;
}

PackedFloat32Array PythonBuffer::copy_float32() const { return copy_typed<PackedFloat32Array>("float32"); }
PackedFloat64Array PythonBuffer::copy_float64() const { return copy_typed<PackedFloat64Array>("float64"); }
PackedInt32Array PythonBuffer::copy_int32() const { return copy_typed<PackedInt32Array>("int32"); }
PackedInt64Array PythonBuffer::copy_int64() const { return copy_typed<PackedInt64Array>("int64"); }

PackedVector3Array PythonBuffer::copy_vector3() const {
    PackedVector3Array result;
    if (view.ndim != 2 || !view.shape || view.shape[1] != 3 || !count()) return result;
    const bool single = dtype() == "float32";
    if (!single && dtype() != "float64") return result;
    if (result.resize(count() / 3) != OK) return result;
    Gil lock;
    std::lock_guard guard(data_mutex);
    auto *out = result.ptrw();
    auto get = [&](int64_t i) { return single ? load_number<float>(i) : load_number<double>(i); };
    for (int64_t i = 0; i < count(); i += 3)
        out[i / 3] = Vector3(get(i), get(i + 1), get(i + 2));
    return result;
}

Ref<Image> PythonBuffer::to_image(Image::Format format) const {
    if (!view.shape || (view.ndim != 2 && view.ndim != 3) || !count()) return {};
    const auto height = view.shape[0], width = view.shape[1];
    if (width > Image::MAX_WIDTH || height > Image::MAX_HEIGHT) return {};
    int channels = view.ndim == 3 ? view.shape[2] : 1;
    if (format >= Image::FORMAT_RF && format <= Image::FORMAT_RGBAF) {
        if (dtype() != "float32" || channels != format - Image::FORMAT_RF + 1) return {};
    } else if (format >= Image::FORMAT_L8 && format <= Image::FORMAT_RGBA8) {
        int expected = format < Image::FORMAT_R8 ? format + 1 : format - Image::FORMAT_R8 + 1;
        if (dtype() != "uint8" || channels != expected) return {};
    } else {
        return {};
    }
    auto bytes = copy_bytes();
    if (bytes.size() != view.len) return {};
    return Image::create_from_data(width, height, false, format, bytes);
}

PythonBuffer::~PythonBuffer() {
    if (view.obj) {
        Gil lock;
        --stats->buffers;
        stats->bytes -= view.len;
        py::PyBuffer_Release(&view);
    }
}

int64_t PythonBuffer::count() const { return view.itemsize ? view.len / view.itemsize : 0; }

String PythonBuffer::buffer_format() const { return view.format ? String::utf8(view.format) : String("B"); }

double PythonBuffer::read_number(int64_t index) const {
    if (index < 0 || index >= count()) return NAN;
    Gil lock;
    std::lock_guard guard(data_mutex);
    const char *fmt = view.format ? view.format : "B";
    switch (fmt[std::strlen(fmt) - 1]) {
        case 'b': return load_number<int8_t>(index);
        case 'B': return load_number<uint8_t>(index);
        case 'h': return load_number<int16_t>(index);
        case 'H': return load_number<uint16_t>(index);
        case 'i': return load_number<int32_t>(index);
        case 'I': return load_number<uint32_t>(index);
        case 'l': return load_number<long>(index);
        case 'L': return load_number<unsigned long>(index);
        case 'q': return load_number<int64_t>(index);
        case 'Q': return load_number<uint64_t>(index);
        case 'f': return load_number<float>(index);
        case 'd': return load_number<double>(index);
        default: return NAN;
    }
}

int64_t PythonBuffer::address() const { return reinterpret_cast<int64_t>(view.buf); }

int64_t PythonBuffer::size() const { return view.len; }

int64_t PythonBuffer::read_byte(int64_t index) const {
    if (index < 0 || index >= view.len) return -1;
    Gil lock;
    std::lock_guard guard(data_mutex);
    return static_cast<uint8_t *>(view.buf)[index];
}

bool PythonBuffer::write_byte(int64_t index, int64_t value) {
    if (view.readonly || index < 0 || index >= view.len || value < 0 || value > 255) return false;
    Gil lock;
    std::lock_guard guard(data_mutex);
    static_cast<uint8_t *>(view.buf)[index] = value;
    return true;
}
