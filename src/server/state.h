#pragma once

#include <stddef.h>

// Owned by the server runtime. Sessions persist after clients disconnect.
typedef struct server_session server_session;
typedef struct server_state {
  server_session *sessions;
} server_state;

void server_state_init(server_state *state);
void server_state_deinit(server_state *state);

// Returns an existing session for the path, or creates one. NULL on failure.
server_session *server_state_join(server_state *state, const char *path);
void server_state_detach(server_session *session);
const char *server_session_path(const server_session *session);
size_t server_session_clients(const server_session *session);
