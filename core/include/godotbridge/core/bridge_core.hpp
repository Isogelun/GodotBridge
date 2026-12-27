#pragma once

#include <godot_cpp/classes/object.hpp>

#include <cstdint>

/*
 * 暴露给 GDScript 的调试入口，全部为静态方法：
 *   BridgeCore.get_languages()                 已加载语言的信息
 *   BridgeCore.get_stats()                     实例、模块、引用等计数
 *   BridgeCore.get_instance_handle(node)       节点当前脚本实例的句柄
 *   BridgeCore.is_instance_valid(id, handle)   句柄是否仍然有效
 *   BridgeCore.get_last_error()                最近一次插件错误
 *   BridgeCore.get_build_info()                godot-cpp 提交和 Godot API 版本
 * 测试脚本用它检查句柄失效和计数回到基线，游戏代码不应依赖这些方法。
 */
namespace gb::core {

class BridgeCore : public godot::Object {
    GDCLASS(BridgeCore, godot::Object)

private:
    static void _bind_methods();

public:
    static godot::Array get_languages();
    static godot::Dictionary get_stats();
    static int64_t get_instance_handle(godot::Object *node);
    static bool is_instance_valid(const godot::String &language_id, int64_t handle);
    static godot::Dictionary get_last_error();
    static godot::Dictionary get_build_info();
};

} // namespace gb::core
