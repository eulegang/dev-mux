#include "session.h"
#include "protocol/protocol.h"
#include "alloc.h"
#include "server/pty.h"

#include <assert.h>
#include <git2.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <uv.h>

#define CONN_CAP 8

static void session_on_pty_read(uv_stream_t *stream, ssize_t nread,
                                const uv_buf_t *buf);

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

  server_pty *base;
  server_conn *conns[CONN_CAP];
  u8 conn_count;
};

static void session_on_pty_exit(server_pty *pty, int64_t, int);

static server_pty *session_start_pty(session *self, uv_loop_t *loop) {
  server_pty *pty = server_pty_fork(loop, self->cwd, session_on_pty_exit);
  if (!pty) {
    syslog(LOG_ERR, "failed to spawn shell for %s", self->cwd);
    return NULL;
  }

  *server_pty_data(pty) = self;
  int err = uv_read_start(server_pty_stream(pty), slab_buf_alloc,
                          session_on_pty_read);
  if (err < 0) {
    syslog(LOG_ERR, "failed to read shell for %s: %s", self->cwd,
           uv_strerror(err));
    server_pty_kill(pty, SIGHUP);
    server_pty_deinit(pty);
    return NULL;
  }

  return pty;
}

static void session_on_pty_exit(server_pty *pty, int64_t, int) {
  session *self = *server_pty_data(pty);
  self->base = session_start_pty(self, server_pty_stream(pty)->loop);
}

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
  self->conn_count = 0;
  self->base = session_start_pty(self, uv_default_loop());
  if (!self->base) {
    session_deinit(self);
    return NULL;
  }

  return self;
}

void session_deinit(session *self) {
  if (self) {
    if (self->base) {
      server_pty_kill(self->base, SIGHUP);
      server_pty_deinit(self->base);
    }
    free((void *)self->cwd);
    free(self);
  }
}

const char *session_path(session *self) { return self->cwd; }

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

struct sendkey {
  uv_write_t write;
  size_t len;
  char buf[];
};

typedef void (*uv_write_cb)(uv_write_t *req, int status);

static void session_sendkeys_on_written(uv_write_t *req, int status) {
  // if (status < 0) {
  // TODO: figure it out failure
  //
  // if (!uv_is_closing((uv_handle_t *)req->handle))
  //   uv_close((uv_handle_t *)req->handle, NULL);
  // }
  (void)status;

  slab_free(req);
}

void session_sendkeys(session *self, const char *buf, u16 len) {
  if (!self->base) {
    return;
  }

  uv_stream_t *stream = server_pty_stream(self->base);

  struct sendkey *send = slab_malloc(sizeof(*send) + len);
  assert(send);

  memcpy(&send->buf, buf, len);
  send->len = (size_t)len;
  send->write.data = self;

  uv_buf_t bufs[1] = {{.base = send->buf, .len = send->len}};

  if (uv_write(&send->write, stream, bufs, 1, session_sendkeys_on_written) < 0) {
    slab_free(send);
  }
}

static void session_on_pty_read(uv_stream_t *stream, ssize_t nread,
                                const uv_buf_t *buf) {
  if (nread > 0) {
    server_pty *pty = stream->data;
    session *self = *server_pty_data(pty);
    for (size_t i = 0; i < self->conn_count; i++) {
      server_conn_write(self->conns[i], TAG_SESSION_SENDKEYS, buf->base,
                        (size_t)nread);
    }
  }
  slab_free(buf->base);
}
