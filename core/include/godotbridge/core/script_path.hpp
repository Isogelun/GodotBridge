#pragma once

#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/string_name.hpp>

/* 脚本资源路径规则：只有约定目录下的文件才被视为可挂载脚本。 */
namespace gb::core::script_path {

/* 返回配置的脚本根目录，默认为 res://scripts。 */
godot::PackedStringArray script_roots();

/* 不把生成目录、依赖目录和缓存目录中的文件当作脚本。 */
bool is_excluded(const godot::String &path);

/*
 * path 是否是 extension 语言的可挂载脚本。
 * 不满足时把原因写入 reason，供编辑器显示。
 */
bool is_script(const godot::String &path, const godot::String &extension, godot::String &reason);

/* 文件名是否适合作为类名来源，例如 res://scripts/Character.lua -> Character。 */
godot::String file_stem(const godot::String &path);

} // namespace gb::core::script_path
