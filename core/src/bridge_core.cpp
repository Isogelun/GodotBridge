#include "godotbridge/core/bridge_core.hpp"

#include "godotbridge/core/runtime.hpp"
#include "godotbridge/core/script_classes.hpp"
#include "godotbridge/core/script_instance.hpp"

#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>

namespace gb::core {

void BridgeCore::_bind_methods()
{
    godot::ClassDB::bind_static_method("BridgeCore", godot::D_METHOD("get_languages"), &BridgeCore::get_languages);
    godot::ClassDB::bind_static_method("BridgeCore", godot::D_METHOD("get_stats"), &BridgeCore::get_stats);
    godot::ClassDB::bind_static_method("BridgeCore", godot::D_METHOD("get_instance_handle"), &BridgeCore::get_instance_handle);
    godot::ClassDB::bind_static_method("BridgeCore", godot::D_METHOD("is_instance_valid"), &BridgeCore::is_instance_valid);
    godot::ClassDB::bind_static_method("BridgeCore", godot::D_METHOD("get_last_error"), &BridgeCore::get_last_error);
    godot::ClassDB::bind_static_method("BridgeCore", godot::D_METHOD("get_build_info"), &BridgeCore::get_build_info);
}

godot::Array BridgeCore::get_languages()
{
    PluginManager &manager = PluginManager::get();
    godot::Array result;
    for (const LanguageRegistration &registration : language_registrations()) {
        const LanguageSlot *slot = registration.slot;
        if (slot == nullptr) {
            continue;
        }
        godot::Dictionary entry;
        entry["id"] = godot::String(slot->id);
        entry["display_name"] = godot::String(slot->display_name);
        entry["script_type"] = godot::String(slot->script_type);
        entry["extension"] = godot::String(slot->extension);
        LanguageRuntime *runtime = manager.find_by_id(godot::String(slot->id));
        entry["loaded"] = runtime != nullptr && runtime->loaded();
        if (runtime != nullptr) {
            const godot::Dictionary described = runtime->describe();
            godot::Array keys = described.keys();
            for (int i = 0; i < keys.size(); ++i) {
                entry[keys[i]] = described[keys[i]];
            }
        } else {
            entry["status"] = registration.registered ? godot::String("plugin_missing") : godot::String("registration_failed");
        }
        result.push_back(entry);
    }
    return result;
}

godot::Dictionary BridgeCore::get_stats()
{
    return PluginManager::get().get_stats();
}

int64_t BridgeCore::get_instance_handle(godot::Object *node)
{
    if (node == nullptr) {
        return 0;
    }
    const uint64_t id = node->get_instance_id();
    const godot::ObjectID owner_id = godot::ObjectID(id);
    for (const auto &runtime : PluginManager::get().runtimes()) {
        GB_InstanceHandle found = InstanceTable::kInvalid;
        runtime->instances.for_each_live([&found, owner_id](ScriptInstanceBase *instance) {
            if (found == InstanceTable::kInvalid && instance->live() && instance->owner_id() == owner_id) {
                found = instance->handle();
            }
        });
        if (found != InstanceTable::kInvalid) {
            return static_cast<int64_t>(found);
        }
    }
    return 0;
}

bool BridgeCore::is_instance_valid(const godot::String &language_id, int64_t handle)
{
    LanguageRuntime *runtime = PluginManager::get().find_by_id(language_id);
    if (runtime == nullptr || handle == 0) {
        return false;
    }
    ScriptInstanceBase *instance = runtime->instances.resolve(static_cast<GB_InstanceHandle>(handle));
    return instance != nullptr && instance->live();
}

godot::Dictionary BridgeCore::get_last_error()
{
    return PluginManager::get().get_last_error();
}

godot::Dictionary BridgeCore::get_build_info()
{
    godot::Dictionary result;
    result["godot_api_version"] = godot::String(GB_GODOT_API_VERSION);
    result["godot_cpp_commit"] = godot::String(GB_GODOTCPP_COMMIT);
    result["plugin_abi"] = godot::String::num_int64(GB_ABI_MAJOR) + "." + godot::String::num_int64(GB_ABI_MINOR);
    godot::Engine *engine = godot::Engine::get_singleton();
    result["godot_version"] = engine != nullptr ? godot::Variant(engine->get_version_info()) : godot::Variant();
    return result;
}

} // namespace gb::core
