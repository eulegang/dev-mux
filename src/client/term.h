#pragma once

#include <uv.h>
typedef void (*client_term_resize_cb)(u16 rows, u16 cols);

/**
 * @brief init the client_term subsystem
 * @param[in] loop the run loop to initialize with
 * @return 0 on success, -1 otherwise
 */
s32 client_term_init(uv_loop_t *loop);

/**
 * @brief write a buffer to the terminal
 * @param[in] buf the buffer to write
 * @return 0 on success, -1 otherwise
 */
s32 client_term_write(uv_buf_t buf);

/**
 * @brief determine the size of the terminal
 * @param[out] rows how many rows of the terminal
 * @param[out] cols how many cols of the terminal
 * @return 0 on success, -1 otherwise
 */
s32 client_term_size(s32 *rows, s32 *cols);

/**
 * @brief read bytes in from the terminal
 * @param[in] cb the read callback
 * @return 0 on success, -1 otherwise
 */
s32 client_term_read(uv_read_cb cb);

/**
 * @brief register a callback on terminal resize
 * @param[in] cb a callback to run on resize
 * @return 0 on success, -1 otherwise
 */
s32 client_term_on_resize(client_term_resize_cb cb);
