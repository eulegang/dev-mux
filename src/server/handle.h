#pragma once

#include "../protocol/protocol.h"
#include "server/runtime.h"
#include <stdbool.h>

typedef struct server_handle server_handle;

server_handle *server_handle_init();
bool server_handle_process(server_handle *, server_conn *conn, msg_tlv *msg,
                           buffer *out);
void server_handle_disconnect(server_handle *, server_conn *conn);
void server_handle_deinit(server_handle *);
