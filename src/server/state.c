#include "state.h"

#include <stdlib.h>
#include <string.h>

struct server_session {
  struct server_session *next;
  char *path;
  size_t clients;
};

void server_state_init(server_state *state) { state->sessions = NULL; }

void server_state_deinit(server_state *state) {
  server_session *session = state->sessions;
  while (session) {
    server_session *next = session->next;
    free(session->path);
    free(session);
    session = next;
  }
  state->sessions = NULL;
}

server_session *server_state_join(server_state *state, const char *path) {
  if (!state || !path || !*path)
    return NULL;

  for (server_session *session = state->sessions; session;
       session = session->next) {
    if (strcmp(session->path, path) == 0) {
      ++session->clients;
      return session;
    }
  }

  server_session *session = malloc(sizeof(*session));
  if (!session)
    return NULL;
  size_t length = strlen(path) + 1;
  session->path = malloc(length);
  if (!session->path) {
    free(session);
    return NULL;
  }
  memcpy(session->path, path, length);
  session->clients = 1;
  session->next = state->sessions;
  state->sessions = session;
  return session;
}

void server_state_detach(server_session *session) {
  if (session && session->clients)
    --session->clients;
}

const char *server_session_path(const server_session *session) {
  return session ? session->path : NULL;
}

size_t server_session_clients(const server_session *session) {
  return session ? session->clients : 0;
}
