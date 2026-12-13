#include "state.h"
#include "session.h"
#include <git2.h>
#include <git2/global.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#define LINK_LEN 8

typedef struct link {
  session_id ids[LINK_LEN];
  session *sessions[LINK_LEN];
  struct link *next;
} link;

static _Atomic u16 next_id = 1;
static link root_link;

void server_state_init() {
  git_libgit2_init();
  memset(&root_link, 0, sizeof(link));
}

void server_state_deinit() {
  link *cur = &root_link;
  while (cur) {
    for (size_t i = 0; i < LINK_LEN; i++) {
      session_deinit(cur->sessions[i]);
    }
    link *next = cur->next;
    if (cur != &root_link) {
      free(cur);
    }
    cur = next;
  }
  memset(&root_link, 0, sizeof(root_link));
  git_libgit2_shutdown();
}

static session *server_state_resolve(session_id id) {
  if (!id) {
    return NULL;
  }

  link *cur = &root_link;

  while (cur) {
    for (size_t i = 0; i < LINK_LEN; i++) {
      if (cur->ids[i] == id) {
        return cur->sessions[i];
      }
    }

    cur = cur->next;
  }

  return NULL;
}

static session_id server_state_push(const char *path) {
  u16 id = atomic_fetch_add(&next_id, 1);
  link *cur = &root_link;
  link *prev = &root_link;

  session *s = session_init(path);
  if (!s) {
    return NULL_SESSION;
  }

  while (cur) {
    for (size_t i = 0; i < LINK_LEN; i++) {
      if (!cur->ids[i]) {
        cur->ids[i] = id;
        cur->sessions[i] = s;

        return id;
      }
    }

    prev = cur;
    cur = cur->next;
  }

  cur = malloc(sizeof(link));
  memset(cur, 0, sizeof(link));
  prev->next = cur;

  cur->ids[0] = id;
  cur->sessions[0] = s;

  return id;
}

session_id server_state_attach(const char *path) {
  link *cur = &root_link;
  while (cur) {
    for (size_t i = 0; i < LINK_LEN; i++) {
      if (cur->ids[i]) {
        const char *p = session_path(cur->sessions[i]);

        if (strcmp(p, path) == 0) {
          return cur->ids[i];
        }
      }
    }

    cur = cur->next;
  }

  return server_state_push(path);
}

s32 server_state_sendkeys(session_id id, const char *buffer, u16 len) {
  session *session = server_state_resolve(id);
  if (!session) {
    return -1;
  }

  session_sendkeys(session, buffer, len);

  return 0;
}

s32 server_state_register(session_id id, server_conn *conn) {
  session *session = server_state_resolve(id);
  if (!session) {
    return -1;
  }

  return session_register(session, conn);
}

s32 server_state_unregister(session_id id, server_conn *conn) {
  session *session = server_state_resolve(id);
  if (!session) {
    return -1;
  }

  return session_unregister(session, conn);
}
