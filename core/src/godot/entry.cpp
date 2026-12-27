#include "godotbridge/core/bridge_core.hpp"
#include "godotbridge/core/runtime.hpp"
#include "godotbridge/core/script_classes.hpp"

#include <godot_cpp/godot.hpp>
#include <godot_cpp/core/class_db.hpp>

namespace {

using godot::ModuleInitializationLevel;

/*
 * Core 在 SCENE 级别初始化：此时 ScriptExtension、ResourceFormatLoader 等引擎类已经可用，
 * 而项目脚本和场景还没有开始加载。
 */
void initialize(ModuleInitializationLevel level)
{
    if (level != godot::MODULE_INITIALIZATION_LEVEL_SCENE) {
        return;
    }
    godot::ClassDB::register_class<gb::core::BridgeCore>();
    gb::core::register_language_classes();
    gb::core::PluginManager::get().startup();
}

void uninitialize(ModuleInitializationLevel level)
{
    if (level != godot::MODULE_INITIALIZATION_LEVEL_SCENE) {
        return;
    }
    /* 顺序：停止新调用 -> 撤销注册并销毁实例 -> 释放模块 -> 插件 shutdown -> 卸载动态库。 */
    gb::core::PluginManager::get().shutdown();
}

} // namespace

extern "C" GDExtensionBool GDE_EXPORT gdextension_entry(GDExtensionInterfaceGetProcAddress p_get_proc_address,
    const GDExtensionClassLibraryPtr p_library, GDExtensionInitialization *r_initialization)
{
    godot::GDExtensionBinding::InitObject init_object(p_get_proc_address, p_library, r_initialization);
    init_object.register_initializer(initialize);
    init_object.register_terminator(uninitialize);
    init_object.set_minimum_library_initialization_level(godot::MODULE_INITIALIZATION_LEVEL_SCENE);
    return init_object.init();
}
