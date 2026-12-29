#pragma once

#include <stddef.h>
#include <uv.h>

#ifdef __cplusplus
extern "C" {
#endif

#define arena_push_str(A, S) arena_push(A, (const u8 *)S, sizeof(S))

typedef struct arena arena_t;

arena_t *arena_init(size_t page_count);
void arena_deinit(arena_t *arena);

void arena_clear(arena_t *arena);
size_t arena_push(arena_t *arena, const u8 *buf, size_t len);
size_t arena_fill(arena_t *arena, size_t len);
size_t arena_size(arena_t *arena);
void *arena_end(arena_t *arena);

uv_buf_t arena_buf(arena_t *arena);

#ifdef __cplusplus
}
#endif
