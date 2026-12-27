#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 嵌入的 gb_runtime.lua 字节，由 runtime_bytes.c 在构建时生成。 */
const unsigned char *gb_lua_runtime_bytes(void);
size_t gb_lua_runtime_size(void);

#ifdef __cplusplus
}
#endif
