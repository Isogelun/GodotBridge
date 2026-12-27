#pragma once

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/string.hpp>

/* 以 UTF-8 读取整个文本文件；失败时返回 false 并把原因写入 error。 */
namespace gb::core::text_file {

inline bool read(const godot::String &path, godot::String &out, godot::String &error)
{
    out = godot::String();
    const godot::Ref<godot::FileAccess> file = godot::FileAccess::open(path, godot::FileAccess::READ);
    if (file.is_null()) {
        error = "Cannot open '" + path + "' for reading (FileAccess error " +
                godot::String::num_int64(static_cast<int64_t>(godot::FileAccess::get_open_error())) + ").";
        return false;
    }
    const int64_t length = file->get_length();
    const godot::PackedByteArray bytes = length > 0 ? file->get_buffer(length) : godot::PackedByteArray();
    if (file->get_error() != godot::OK) {
        error = "Cannot read '" + path + "' (FileAccess error " + godot::String::num_int64(static_cast<int64_t>(file->get_error())) +
                ").";
        return false;
    }
    /* 跳过 UTF-8 BOM，按字节长度解码，不依赖结尾零字节。 */
    const uint8_t *data = bytes.ptr();
    int64_t size = bytes.size();
    if (size >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {
        data += 3;
        size -= 3;
    }
    out = godot::String::utf8(reinterpret_cast<const char *>(data), size);
    return true;
}

/* 把文本按 UTF-8 写入文件，覆盖已有内容。 */
inline bool write(const godot::String &path, const godot::String &text, godot::String &error)
{
    const godot::Ref<godot::FileAccess> file = godot::FileAccess::open(path, godot::FileAccess::WRITE);
    if (file.is_null()) {
        error = "Cannot open '" + path + "' for writing (FileAccess error " +
                godot::String::num_int64(static_cast<int64_t>(godot::FileAccess::get_open_error())) + ").";
        return false;
    }
    file->store_string(text);
    if (file->get_error() != godot::OK) {
        error = "Cannot write '" + path + "' (FileAccess error " + godot::String::num_int64(static_cast<int64_t>(file->get_error())) +
                ").";
        return false;
    }
    return true;
}

} // namespace gb::core::text_file
