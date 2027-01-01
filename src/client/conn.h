#pragma once

#include "protocol/protocol.h"
#include <uv.h>

typedef void (*client_conn_process_cb)(msg_tlv *msg);

/**
 * @brief initializes the client connection module
 * @param[in] loop the loop to setup on
 * @return 0 on success, -1 otherwise
 */
s32 client_conn_init(uv_loop_t *loop);

/**
 * @brief connects to the server
 * @param[in] unix the unix socket to attach to.
 * @param[in] project the project to attach with
 * @param[in] cb the callback when the server sends a message
 * @return 0 on success, -1 otherwise
 */
s32 client_conn_connect(const char *unix, const char *project,
                        client_conn_process_cb cb);

/**
 * @brief sends a message over the connection to the server
 * @param tag the message type being sent
 * @param[in] buf the content of the message
 * @param len the length of the content being sent
 * @return 0 on success, -1 otherwise
 */
s32 client_conn_send(u16 tag, const void *buf, size_t len);
