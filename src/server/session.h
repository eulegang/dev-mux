
#pragma once

#include "protocol/protocol.h"
#include "server/runtime.h"

typedef struct session session;

session *session_init(const char *path);
void session_deinit(session *);

void session_sendkeys(session *, const char *buf, u16 len);
void session_resize(session *, u16 lines, u16 cols);
const char *session_path(session *);
void session_buffer(session *, buffer *);

s32 session_register(session *, server_conn *conn);
s32 session_unregister(session *, server_conn *conn);
