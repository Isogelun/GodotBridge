#pragma once

#include <cstddef>
#include <cstdint>

#include <godotbridge/godotbridge.h>

namespace gb::lua {

/*
 * 只通过词法扫描读取脚本中的公开声明，不编译也不执行脚本。
 *
 * 识别的写法（均位于脚本顶层）：
 *   local Name = class("TypeName"[, base])
 *   Name.field = export(<字面量>)
 *   function Name:method(args)  /  function Name.method(args)
 *   return Name
 *
 * 只报告最终 return 的那个类。普通模块不产生类声明。
 * 支持标量、空 Array/Dictionary、Resource 引用和 signal 参数名。
 */
GB_Status scan_source(const char *data, size_t size, GB_DeclarationVisitor visitor, void *user_data);

} // namespace gb::lua
