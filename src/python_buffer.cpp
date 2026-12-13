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

PackedFloat32Array PythonBuffer::copy_float32() const {
    PackedFloat32Array result;
    if (!view.format || !count() || view.format[std::strlen(view.format) - 1] != 'f')
        return result;
    if (result.resize(count()) != OK) return result;
    Gil lock;
    std::lock_guard guard(data_mutex);
    std::memcpy(result.ptrw(), view.buf, view.len);
    return result;
}

PythonBuffer::~PythonBuffer() {
    if (view.obj) {
        Gil lock;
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
