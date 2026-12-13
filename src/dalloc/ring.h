#pragma once

#include <stddef.h>
#include <uv.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ring ring_t;

ring_t *ring_init(size_t page_count);
void ring_deinit(ring_t *ring);
size_t ring_size(const ring_t *ring);
size_t ring_space(const ring_t *ring);

size_t ring_write(ring_t *ring, const void *src, size_t len);

void *ring_write_end(ring_t *ring);
size_t ring_fill(ring_t *ring, size_t len);

size_t ring_commit(ring_t *ring, size_t len);

size_t ring_read(ring_t *ring, void *dst, size_t len);

uv_buf_t ring_buf(ring_t *ring);

#ifdef __cplusplus
}
#endif
