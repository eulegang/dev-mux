#pragma once

#include "server/runtime.h"
#include "server/session.h"
typedef u16 session_id;
#define NULL_SESSION 0

void server_state_init();
void server_state_deinit();

session_id server_state_attach(const char *path);
session *server_state_resolve(session_id id);

s32 server_state_sendkeys(session_id id, const char *buffer, u16 len);
s32 server_state_register(session_id id, server_conn *conn);
s32 server_state_unregister(session_id id, server_conn *conn);
