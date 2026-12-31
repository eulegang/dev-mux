#pragma once

#include <uv.h>

void slab_init();
void slab_buf_alloc(uv_handle_t *handle, size_t suggested, uv_buf_t *buf);
void slab_buf_free(const uv_buf_t *buf);

void *slab_malloc(size_t size);
void slab_free(void *buf);
