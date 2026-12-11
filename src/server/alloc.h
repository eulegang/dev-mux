#pragma once

#include <uv.h>

void server_buf_init();
void server_buf_alloc(uv_handle_t *handle, size_t suggested, uv_buf_t *buf);
void server_buf_free(uv_buf_t *buf);

void *server_buf_malloc(size_t size);
void server_buf_mfree(void *buf);
