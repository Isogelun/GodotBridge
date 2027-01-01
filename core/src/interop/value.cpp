#include "godotbridge/core/interop.hpp"

#include <godot_cpp/variant/variant.hpp>

namespace gb::core {

namespace {

/* 字符串按 UTF-8 字节长度传递，包含中文和内嵌零字节。CharString 由 arena 持有到调用结束。 */
GB_Str borrow_string(std::vector<godot::CharString> &strings, const godot::String &text)
{
    strings.push_back(text.utf8());
    const godot::CharString &bytes = strings.back();
    return GB_Str{bytes.get_data(), static_cast<uint64_t>(bytes.length())};
}

} // namespace

GB_Str ValueArena::to_str(const godot::String &text)
{
    return borrow_string(strings_, text);
}

GB_Status ValueArena::to_value(const godot::Variant &variant, GB_Value &out)
{
    out = GB_Value{};
    switch (variant.get_type()) {
    case godot::Variant::NIL:
        out.type = GB_TYPE_NIL;
        return GB_OK;
    case godot::Variant::BOOL:
        out.type = GB_TYPE_BOOL;
        out.data.bool_value = static_cast<int>(variant.operator bool());
        return GB_OK;
    case godot::Variant::INT:
        out.type = GB_TYPE_INT;
        out.data.int_value = variant.operator int64_t();
        return GB_OK;
    case godot::Variant::FLOAT:
        out.type = GB_TYPE_FLOAT;
        out.data.float_value = variant.operator double();
        return GB_OK;
    case godot::Variant::VECTOR2: {
        const godot::Vector2 v = variant;
        out.type = GB_TYPE_VECTOR2;
        out.data.vector2 = {v.x, v.y};
        return GB_OK;
    }
    case godot::Variant::STRING_NAME:
    case godot::Variant::STRING:
        out.type = GB_TYPE_STRING;
        out.data.string = borrow_string(strings_, variant.operator godot::String());
        return GB_OK;
    case godot::Variant::OBJECT:
    case godot::Variant::CALLABLE:
    case godot::Variant::SIGNAL:
        return GB_ERROR_CAPABILITY_MISSING;
    default:
        return GB_ERROR_TYPE_MISMATCH;
    }
}

godot::Variant ValueArena::to_variant(const GB_Value &value)
{
    switch (value.type) {
    case GB_TYPE_EMPTY_ARRAY:
        return godot::Array();
    case GB_TYPE_EMPTY_DICTIONARY:
        return godot::Dictionary();
    case GB_TYPE_VECTOR2:
        return godot::Vector2(static_cast<real_t>(value.data.vector2.x), static_cast<real_t>(value.data.vector2.y));
    case GB_TYPE_BOOL:
        return godot::Variant(value.data.bool_value != 0);
    case GB_TYPE_INT:
        return godot::Variant(value.data.int_value);
    case GB_TYPE_FLOAT:
        return godot::Variant(value.data.float_value);
    case GB_TYPE_STRING:
        return godot::Variant(godot::String::utf8(value.data.string.data, static_cast<int64_t>(value.data.string.len)));
    case GB_TYPE_NIL:
    case GB_TYPE_VOID:
    default:
        return godot::Variant();
    }
}

GDExtensionVariantType ValueArena::variant_type(const GB_Value &value)
{
    switch (value.type) {
    case GB_TYPE_EMPTY_ARRAY:
        return GDEXTENSION_VARIANT_TYPE_ARRAY;
    case GB_TYPE_EMPTY_DICTIONARY:
        return GDEXTENSION_VARIANT_TYPE_DICTIONARY;
    case GB_TYPE_NULL_RESOURCE:
        return GDEXTENSION_VARIANT_TYPE_OBJECT;
    case GB_TYPE_BOOL:
        return GDEXTENSION_VARIANT_TYPE_BOOL;
    case GB_TYPE_INT:
        return GDEXTENSION_VARIANT_TYPE_INT;
    case GB_TYPE_FLOAT:
        return GDEXTENSION_VARIANT_TYPE_FLOAT;
    case GB_TYPE_STRING:
        return GDEXTENSION_VARIANT_TYPE_STRING;
    case GB_TYPE_VECTOR2:
        return GDEXTENSION_VARIANT_TYPE_VECTOR2;
    case GB_TYPE_OBJECT:
        return GDEXTENSION_VARIANT_TYPE_OBJECT;
    default:
        return GDEXTENSION_VARIANT_TYPE_NIL;
    }
}

void to_call_error(GB_Status status, int argument, GDExtensionCallError &out)
{
    out.expected = 0;
    out.argument = argument < 0 ? 0 : argument;
    switch (status) {
    case GB_OK:
    case GB_ERROR_SCRIPT_EXCEPTION:
        /* 调用已分派，插件已报告异常。CallError 只描述分派失败，异常时返回 nil。 */
        out.error = GDEXTENSION_CALL_OK;
        break;
    case GB_ERROR_TYPE_MISMATCH:
    case GB_ERROR_INVALID_ARGUMENT:
    case GB_ERROR_OVERFLOW:
    case GB_ERROR_CAPABILITY_MISSING:
        out.error = GDEXTENSION_CALL_ERROR_INVALID_ARGUMENT;
        break;
    case GB_ERROR_INVALID_INSTANCE:
        out.error = GDEXTENSION_CALL_ERROR_INSTANCE_IS_NULL;
        break;
    default:
        out.error = GDEXTENSION_CALL_ERROR_INVALID_METHOD;
        break;
    }
}

const char *status_name(GB_Status status)
{
    switch (status) {
    case GB_OK:
        return "ok";
    case GB_ERROR_GENERIC:
        return "generic error";
    case GB_ERROR_INVALID_ARGUMENT:
        return "invalid argument";
    case GB_ERROR_NOT_FOUND:
        return "not found";
    case GB_ERROR_TYPE_MISMATCH:
        return "type mismatch";
    case GB_ERROR_OVERFLOW:
        return "overflow";
    case GB_ERROR_INVALID_INSTANCE:
        return "invalid instance";
    case GB_ERROR_SCRIPT_EXCEPTION:
        return "script exception";
    case GB_ERROR_CAPABILITY_MISSING:
        return "unsupported value type";
    case GB_ERROR_ABI_INCOMPATIBLE:
        return "incompatible plugin ABI";
    case GB_ERROR_INVALID_MODULE:
        return "invalid module";
    default:
        return "unknown error";
    }
}

} // namespace gb::core
