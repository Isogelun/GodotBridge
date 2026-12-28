#include "godotbridge/core/script_path.hpp"

#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/variant.hpp>

namespace gb::core::script_path {

namespace {

const char *kRootSetting = "godotbridge/script_roots";

/* 生成目录、缓存目录和依赖目录中的 Lua 文件不是可挂载的脚本。 */
const char *kExcludedPrefixes[] = {
    "res://.godot/",
    "res://.godotbridge/",
    "res://addons/",
    "res://script_templates/",
    "res://node_modules/",
    "res://thirdparty/",
    "res://third_party/",
};

} // namespace

godot::PackedStringArray script_roots()
{
    godot::PackedStringArray roots;
    godot::ProjectSettings *settings = godot::ProjectSettings::get_singleton();
    if (settings != nullptr && settings->has_setting(kRootSetting)) {
        const godot::Variant value = settings->get_setting(kRootSetting);
        if (value.get_type() == godot::Variant::PACKED_STRING_ARRAY) {
            roots = value;
        } else if (value.get_type() == godot::Variant::ARRAY) {
            roots = godot::PackedStringArray(value);
        }
    }
    if (roots.is_empty()) {
        roots.append("res://");
    }
    return roots;
}

bool is_excluded(const godot::String &path)
{
    for (const char *prefix : kExcludedPrefixes) {
        if (path.begins_with(prefix)) {
            return true;
        }
    }
    return false;
}

bool is_script(const godot::String &path, const godot::String &extension, godot::String &reason)
{
    if (!path.begins_with("res://")) {
        reason = "Scripts must be inside the project (res://).";
        return false;
    }
    const godot::String suffix = godot::String(".") + extension;
    if (!path.to_lower().ends_with(suffix.to_lower())) {
        reason = godot::String("Expected the extension .") + extension + ".";
        return false;
    }
    if (is_excluded(path)) {
        reason = "Generated, cache and dependency directories are not script locations.";
        return false;
    }
    const godot::PackedStringArray roots = script_roots();
    for (int i = 0; i < roots.size(); ++i) {
        godot::String root = roots[i];
        if (!root.ends_with("/")) {
            root += "/";
        }
        if (path.begins_with(root)) {
            return true;
        }
    }
    godot::String joined;
    for (int i = 0; i < roots.size(); ++i) {
        if (i > 0) {
            joined += ", ";
        }
        joined += roots[i];
    }
    reason = godot::String("Scripts must be under a script root: ") + joined +
             " (ProjectSettings godotbridge/script_roots).";
    return false;
}

godot::String file_stem(const godot::String &path)
{
    const int64_t slash = path.rfind("/");
    const godot::String name = slash >= 0 ? path.substr(slash + 1) : path;
    const int64_t dot = name.rfind(".");
    return dot > 0 ? name.substr(0, dot) : name;
}

} // namespace gb::core::script_path
