#pragma once

#include <godotbridge/godotbridge.h>

#include <godot_cpp/variant/variant.hpp>
#include <godot_cpp/variant/char_string.hpp>

#include <vector>

/*
 * Godot Variant 与 C ABI 值之间的转换。第一阶段只交换 int、float、bool 和 string，
 * 其余类型返回 GB_ERROR_CAPABILITY_MISSING。
 */
namespace gb::core {

/* 一次调用期间使用的值存储。输入字符串只借用到调用结束，这里保证它们在此期间存活。 */
class ValueArena {
public:
    /* 失败时返回状态码，out 保持为 VOID。 */
    GB_Status to_value(const godot::Variant &variant, GB_Value &out);
    /* 借用字符串的 UTF-8 字节，存活到 arena 销毁。 */
    GB_Str to_str(const godot::String &text);
    /* 复制 ABI 值中的字符串，结果可以长期持有。 */
    static godot::Variant to_variant(const GB_Value &value);
    /* 属性列表使用的 Variant 类型，不支持的类型为 NIL。 */
    static GDExtensionVariantType variant_type(const GB_Value &value);

private:
    std::vector<godot::CharString> strings_;
};

/* 把状态码转成 CallError。argument 用来指出出错参数的下标，未知时为 -1。 */
void to_call_error(GB_Status status, int argument, GDExtensionCallError &out);

const char *status_name(GB_Status status);

} // namespace gb::core
