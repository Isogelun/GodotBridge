#include "godotbridge/core/runtime.hpp"
#include "godotbridge/core/script_instance.hpp"
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/thread.hpp>
#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/core/gdextension_interface_loader.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/variant/signal.hpp>
#include <algorithm>
#include <string_view>

namespace gb::core {
namespace {
using namespace godot;
using View = std::string_view;
struct Member { const char *name, *kind, *args; int required, count; bool vararg; const char *result; };
struct Constant { const char *name; uint64_t value; };
struct TypeInfo { const char *name, *base; int index; bool create, singleton; };

bool convert(Variant &v, View type)
{
    if (type.empty() || type == "Variant") return true;
    if (type == "float") return v.get_type() == Variant::INT || v.get_type() == Variant::FLOAT;
    if (type == "int" || type.starts_with("enum::") || type.starts_with("bitfield::"))
        return v.get_type() == Variant::INT;
    if (type == "bool") return v.get_type() == Variant::BOOL;
    if (type == "StringName" && v.get_type() == Variant::STRING) v = StringName(String(v));
    if (type == "NodePath" && v.get_type() == Variant::STRING) v = NodePath(String(v));
    if (type == "String" && v.get_type() == Variant::STRING_NAME) v = String(v);
    if (type.starts_with("typedarray::")) return v.get_type() == Variant::ARRAY;
    if (type.starts_with("typeddictionary::")) return v.get_type() == Variant::DICTIONARY;
    if (v.get_type() == Variant::NIL) return ClassDB::class_exists(String::utf8(type.data(), type.size()));
    if (v.get_type() == Variant::OBJECT) {
        Object *o = v.get_validated_object();
        return o && o->is_class(String::utf8(type.data(), type.size()));
    }
    return type == Variant::get_type_name(v.get_type()).utf8().get_data();
}

#include "engine_api.inc"

template<class T, size_t N>
const T *lookup(const T (&table)[N], View name)
{
    auto it = std::lower_bound(table, table + N, name, [](const T &a, View b) { return a.name < b; });
    return it != table + N && name == it->name ? it : nullptr;
}

bool arguments(const Member &m, int count, Variant *args)
{
    if (count < m.required || (!m.vararg && count > m.count)) return false;
    View types_left(m.args);
    for (int i = 0; i < std::min(count, m.count); ++i) {
        const auto end = types_left.find('|');
        if (!convert(args[i], types_left.substr(0, end))) return false;
        if (end != View::npos) types_left.remove_prefix(end + 1);
    }
    return true;
}
} // namespace

void LanguageRuntime::drop(uint64_t handle)
{
    auto removed = values_.extract(handle);
}

GB_Status LanguageRuntime::encode(const Variant &v, GB_Value &out, ValueArena &arena)
{
    if (api_.abi_minor < 4) return arena.to_value(v, out);
    if (v.get_type() <= Variant::STRING) return arena.to_value(v, out);
    if (v.get_type() == Variant::OBJECT && !v.get_validated_object()) {
        out = {};
        return GB_OK;
    }
    out.type = GB_TYPE_VARIANT;
    out.data.handle = next_value_++;
    values_.emplace(out.data.handle, v);
    return GB_OK;
}

GB_Status LanguageRuntime::decode(const GB_Value &v, Variant &result) const
{
    if (v.type == GB_TYPE_VARIANT) {
        auto it = values_.find(v.data.handle);
        if (it == values_.end()) return GB_ERROR_INVALID_INSTANCE;
        result = it->second;
    } else if (v.type == GB_TYPE_INSTANCE) {
        auto *instance = instances.resolve(v.data.handle);
        if (!instance || !instance->live() || !instance->owner()) return GB_ERROR_INVALID_INSTANCE;
        result = instance->owner();
    } else {
        result = ValueArena::to_variant(v);
    }
    return GB_OK;
}

GB_Status LanguageRuntime::engine_access(void *ctx, const GB_EngineRequest *r, GB_Value *out)
{
    auto *rt = static_cast<LanguageRuntime *>(ctx);
    if (!rt || !r || !out || !r->name.data || r->argc > 64 || (r->argc && !r->args))
        return GB_ERROR_INVALID_ARGUMENT;
    *out = {};
    if (r->op == GB_ENGINE_RELEASE && r->builtin && r->builtin->type == GB_TYPE_VARIANT) {
        rt->drop(r->builtin->data.handle);
        return GB_OK;
    }
    if (!rt->loaded() || rt->stopping() || !Thread::is_main_thread()) return GB_ERROR_INVALID_INSTANCE;
    const std::string key(r->name.data, r->name.len);
    const int n = static_cast<int>(r->argc);
    std::vector<Variant> args(n);
    std::vector<const Variant *> ptrs(n);
    for (int i = 0; i < n; ++i) {
        if (rt->decode(r->args[i], args[i]) != GB_OK) return GB_ERROR_INVALID_INSTANCE;
        ptrs[i] = &args[i];
    }
    auto send = [&](const Variant &value) {
        if (value.get_type() == Variant::STRING) {
            rt->engine_string_ = String(value).utf8();
            out->type = GB_TYPE_STRING;
            out->data.string = {rt->engine_string_.get_data(), static_cast<uint64_t>(rt->engine_string_.length())};
            return GB_OK;
        }
        ValueArena arena;
        return rt->encode(value, *out, arena);
    };
    Variant result;
    if (r->op == GB_ENGINE_POLL_CALLBACK) {
        auto &queue = *rt->callback_releases_;
        std::lock_guard lock(queue.mutex);
        if (!queue.pending.empty()) {
            out->type = GB_TYPE_INT;
            out->data.int_value = queue.pending.back();
            queue.pending.pop_back();
        }
        return GB_OK;
    }
    if (r->op == GB_ENGINE_CALLBACK) {
        if (n != 1 || args[0].get_type() != Variant::INT || int64_t(args[0]) <= 0 || key.empty())
            return GB_ERROR_INVALID_ARGUMENT;
        auto *instance = static_cast<BridgeScriptInstance *>(rt->instances.resolve(r->instance));
        if (!instance || !instance->live() || !instance->owner()) return GB_ERROR_INVALID_INSTANCE;
        return send(instance->callable(StringName(key.c_str()), rt->callback_releases_, int64_t(args[0])));
    }
    if (rt->api_.abi_minor < 4) {
        if (r->op == GB_ENGINE_GLOBAL) {
            if (auto old = lookup(types, key); old && old->singleton) return send(true);
            if (auto c = lookup(constants, "." + key)) return send(static_cast<int64_t>(c->value));
            if (r->builtin && r->builtin->type == GB_TYPE_VECTOR2) {
                auto member = lookup(members, "Vector2." + key);
                if (member && *member->kind == 'k') {
                    gdextension_interface::variant_get_constant_value(GDEXTENSION_VARIANT_TYPE_VECTOR2,
                        StringName(key.c_str())._native_ptr(), result._native_ptr());
                    return send(result);
                }
            }
            return GB_ERROR_NOT_FOUND;
        }
    }
    if (r->op == GB_ENGINE_GLOBAL) {
        if (auto t = lookup(types, key)) {
            out->type = t->index == -3 ? GB_TYPE_UTILITY : GB_TYPE_CLASS;
            return GB_OK;
        }
        if (auto c = lookup(constants, "." + key)) return send(static_cast<int64_t>(c->value));
        return GB_ERROR_NOT_FOUND;
    }
    if (r->op != GB_ENGINE_UTILITY || key != "is_instance_valid") {
        for (auto &arg : args)
            if (arg.get_type() == Variant::OBJECT && !arg.get_validated_object()) return GB_ERROR_INVALID_INSTANCE;
    }
    if (r->op == GB_ENGINE_UTILITY) {
        const auto status = utility_call(key, n, args.data(), ptrs.data(), result);
        return status == GB_OK ? send(result) : status;
    }
    if (r->op == GB_ENGINE_OPERATOR) {
        static constexpr const char *operators[] = {"==","!=","<","<=",">",">=","+","-","*","/","unm","pos","%","^",
            "<<",">>","&","|","~","bnot","and","or","xor","not","in"};
        auto it = std::find(std::begin(operators), std::end(operators), key);
        const bool unary = key == "unm" || key == "pos" || key == "bnot" || key == "not";
        if (it == std::end(operators) || n != (unary ? 1 : 2)) return GB_ERROR_INVALID_ARGUMENT;
        bool valid = false;
        Variant::evaluate(static_cast<Variant::Operator>(it - operators), args[0], n == 2 ? args[1] : Variant(), result, valid);
        return valid ? send(result) : GB_ERROR_TYPE_MISMATCH;
    }
    Variant local;
    Variant *target = &local;
    Object *owner = nullptr;
    bool has_singleton = false;
    const TypeInfo *t = nullptr;
    GDExtensionCallError error{};
    if (r->singleton.len) {
        t = lookup(types, View(r->singleton.data, r->singleton.len));
        if (!t) return GB_ERROR_NOT_FOUND;
        // Both self and node aliases decode to the same Object. Capture the target's
        // current script generation even when another instance creates the Callable.
        if (t->index == Variant::CALLABLE && n == 2 && args[0].get_type() == Variant::OBJECT &&
            (r->op == GB_ENGINE_CONSTRUCT || (r->op == GB_ENGINE_CALL && key == "create")) &&
            convert(args[1], "StringName")) {
            if (auto *instance = BridgeScriptInstance::attached_to(args[0].get_validated_object()))
                return send(instance->callable(args[1]));
        }
        if (r->op == GB_ENGINE_CONSTRUCT) {
            if (t->index >= 0 && t->index < Variant::VARIANT_MAX) {
                gdextension_interface::variant_construct(static_cast<GDExtensionVariantType>(t->index),
                    result._native_ptr(), reinterpret_cast<GDExtensionConstVariantPtr *>(ptrs.data()), n, &error);
                return error.error == GDEXTENSION_CALL_OK ? send(result) : GB_ERROR_INVALID_ARGUMENT;
            }
            if (!t->create || n || t->singleton || !ClassDB::can_instantiate(t->name)) return GB_ERROR_INVALID_ARGUMENT;
            return send(ClassDB::instantiate(t->name));
        }
        if (t->singleton && Engine::get_singleton()->has_singleton(t->name)) {
            // A generic godot-cpp Object wrapper for an engine singleton may outlive
            // this extension. Borrow the engine object directly in a Variant instead.
            auto ptr = gdextension_interface::global_get_singleton(StringName(t->name)._native_ptr());
            if (!ptr) return GB_ERROR_NOT_FOUND;
            gdextension_interface::get_variant_from_type_constructor(GDEXTENSION_VARIANT_TYPE_OBJECT)(
                local._native_ptr(), &ptr);
            has_singleton = true;
        }
    } else if (r->instance) {
        auto *instance = rt->instances.resolve(r->instance);
        if (!instance || !instance->live() || !(owner = instance->owner())) return GB_ERROR_INVALID_INSTANCE;
        local = owner;
    } else if (r->builtin && r->builtin->type == GB_TYPE_VECTOR2) {
        local = ValueArena::to_variant(*r->builtin);
    } else if (r->builtin && r->builtin->type == GB_TYPE_VARIANT) {
        auto it = rt->values_.find(r->builtin->data.handle);
        if (it == rt->values_.end()) return GB_ERROR_INVALID_INSTANCE;
        target = &it->second;
        if (r->op == GB_ENGINE_CLONE) return send(*target);
        if (target->get_type() == Variant::OBJECT && !(owner = target->get_validated_object()))
            return GB_ERROR_INVALID_INSTANCE;
    } else return GB_ERROR_INVALID_ARGUMENT;

    if (r->op == GB_ENGINE_INDEX && owner) return GB_ERROR_INVALID_ARGUMENT;
    if (r->op == GB_ENGINE_ASSIGN && owner) return GB_ERROR_INVALID_ARGUMENT;
    if (r->op == GB_ENGINE_STRINGIFY) return send(target->stringify());
    bool valid = false;
    if (r->op == GB_ENGINE_INDEX && n == 1) {
        result = target->get(args[0], &valid);
        return valid ? send(result) : GB_ERROR_NOT_FOUND;
    }
    if (r->op == GB_ENGINE_ASSIGN && n == 2) {
        target->set(args[0], args[1], &valid);
        return valid ? GB_OK : GB_ERROR_INVALID_ARGUMENT;
    }
    if (!t) {
        const String cls = owner ? owner->get_class() : Variant::get_type_name(target->get_type());
        t = lookup(types, cls.utf8().get_data());
        if (!t && owner) {
            for (auto &candidate : types) {
                if (candidate.index == -1 && owner->is_class(candidate.name)) {
                    if (!t || ClassDB::is_parent_class(candidate.name, t->name)) t = &candidate;
                }
            }
        }
    }
    const Member *m = nullptr;
    for (; t; t = lookup(types, t->base)) {
        auto full = std::string(t->name) + "." + key;
        if (r->op == GB_ENGINE_GET) {
            if (auto c = lookup(constants, full)) return send(static_cast<int64_t>(c->value));
            if (auto group = lookup(types, full); group && group->index == -2) {
                out->type = GB_TYPE_ENUM;
                return GB_OK;
            }
        }
        m = lookup(members, full);
        if (m) break;
    }
    if (!m) {
        if (owner && r->op == GB_ENGINE_GET && owner->has_signal(StringName(key.c_str()))) {
            return send(Signal(owner, StringName(key.c_str())));
        }
        if (target->get_type() == Variant::DICTIONARY) {
            if (r->op == GB_ENGINE_GET) {
                result = target->get(String::utf8(key.c_str()), &valid);
                return valid ? send(result) : GB_ERROR_NOT_FOUND;
            }
            if (r->op == GB_ENGINE_SET && n == 1) {
                target->set(String::utf8(key.c_str()), args[0], &valid);
                return valid ? GB_OK : GB_ERROR_TYPE_MISMATCH;
            }
        }
        return GB_ERROR_NOT_FOUND;
    }
    const StringName name(key.c_str());
    const char kind = *m->kind;
    if (kind == 'k') {
        if (r->op != GB_ENGINE_GET) return GB_ERROR_INVALID_ARGUMENT;
        gdextension_interface::variant_get_constant_value(static_cast<GDExtensionVariantType>(t->index),
            name._native_ptr(), result._native_ptr());
        return send(result);
    }
    if (kind != 't' && !has_singleton && r->singleton.len) return GB_ERROR_NOT_FOUND;
    if (r->op == GB_ENGINE_GET) {
        if (kind == 'm' || kind == 't') { out->type = GB_TYPE_METHOD; return GB_OK; }
        if (kind == 's') {
            Variant signal_name(name);
            GDExtensionConstVariantPtr pair[] = {target->_native_ptr(), signal_name._native_ptr()};
            gdextension_interface::variant_construct(GDEXTENSION_VARIANT_TYPE_SIGNAL, result._native_ptr(), pair, 2, &error);
            return error.error == GDEXTENSION_CALL_OK ? send(result) : GB_ERROR_INVALID_ARGUMENT;
        }
        result = target->get_named(name, valid);
        return valid ? send(result) : GB_ERROR_NOT_FOUND;
    }
    if (r->op == GB_ENGINE_SET) {
        if (kind != 'w' || n != 1 || !convert(args[0], m->result)) return GB_ERROR_TYPE_MISMATCH;
        target->set_named(name, args[0], valid);
        return valid ? GB_OK : GB_ERROR_TYPE_MISMATCH;
    }
    if (r->op != GB_ENGINE_CALL || !arguments(*m, n, args.data())) return GB_ERROR_INVALID_ARGUMENT;
    if (kind == 't' && t->index >= 0) {
        Variant::callp_static(static_cast<Variant::Type>(t->index), name, ptrs.data(), n, result, error);
    } else if (kind == 't') {
        Variant db(ClassDBSingleton::get_singleton());
        Variant cls(StringName(t->name)), method(name);
        ptrs.insert(ptrs.begin(), {&cls, &method});
        db.callp("class_call_static", ptrs.data(), n + 2, result, error);
    } else if (kind == 'm') {
        target->callp(name, ptrs.data(), n, result, error);
        if (key == "connect" && error.error == GDEXTENSION_CALL_OK && result.get_type() == Variant::INT &&
            int64_t(result) == OK && (target->get_type() == Variant::SIGNAL || target->get_type() == Variant::OBJECT)) {
            const bool direct = target->get_type() == Variant::SIGNAL;
            const Signal source = direct ? Signal(*target) : Signal(target->get_validated_object(), args[0]);
            const Callable callback = args[direct ? 0 : 1];
            if (auto *instance = BridgeScriptInstance::attached_to(callback.get_object()))
                instance->track_connection(source, callback);
        }
    } else return GB_ERROR_INVALID_ARGUMENT;
    return error.error == GDEXTENSION_CALL_OK ? send(result) : GB_ERROR_INVALID_ARGUMENT;
}
} // namespace gb::core
