#include "session.h"

#include <git2.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>

#define CONN_CAP 8

static const char *get_base_path(const char *base) {
  char *path = NULL;
  git_repository *repo = NULL;
  int result = git_repository_open_ext(&repo, base, 0, NULL);
  if (result == 0) {
    const char *root = git_repository_workdir(repo);
    if (!root) {
      root = git_repository_path(repo);
    }
    path = malloc(strlen(root) + 1);
    if (path) {
      strcpy(path, root);
    }
    git_repository_free(repo);
  } else if (result != GIT_ENOTFOUND) {
    const git_error *error = git_error_last();
    syslog(LOG_WARNING, "failed to discover repository: %s",
           error ? error->message : "unknown error");
  }

  return path;
}

struct session {
  const char *cwd;

  server_conn *conns[CONN_CAP];
  u8 conn_count;
};

session *session_init(const char *path) {
  const char *cwd = get_base_path(path);

  if (!cwd) {
    return NULL;
  }

  session *self = malloc(sizeof(session));
  if (!self) {
    free((void *)cwd);
    return NULL;
  }

  self->cwd = cwd;

  return self;
}

void session_deinit(session *self) {
  if (self) {
    free((void *)self->cwd);
    free(self);
  }
}

const char *session_path(session *self) { return self->cwd; }
void session_sendkeys(session *self, const char *buf, u16 len) {
  (void)self;
  (void)buf;
  (void)len;
}

s32 session_register(session *self, server_conn *conn) {
  for (size_t i = 0; i < self->conn_count; i++) {
    if (self->conns[i] == conn) {
      return 0;
    }
  }

  if (self->conn_count >= CONN_CAP) {
    return -1;
  }

  self->conns[self->conn_count++] = conn;

  return 0;
}

s32 session_unregister(session *self, server_conn *conn) {
  for (size_t i = 0; i < self->conn_count; i++) {
    if (self->conns[i] == conn) {
      self->conns[i] = self->conns[--self->conn_count];
      return 0;
    }
  }

  return -1;
}
