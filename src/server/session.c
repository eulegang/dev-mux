#include "session.h"
#include "dalloc/alloc.h"
#include "dalloc/arena.h"
#include "protocol/protocol.h"
#include "server/runtime.h"
#include "termina/pty.h"
#include "termina/screen.h"

#include <assert.h>
#include <ghostty/vt/render.h>
#include <ghostty/vt/types.h>
#include <git2.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <uv.h>

#define CONN_CAP 8

static void session_on_render(termina_screen *screen,
                              termina_screen_ghostty_render render);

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
  termina_screen *base;
  arena_t *arena;
  server_conn *conns[CONN_CAP];
  u8 conn_count;
};

static void session_on_pty_exit(termina_pty *pty, int64_t, int);

static termina_screen *session_start_pty(session *self, uv_loop_t *loop) {
  termina_screen_options options = {.loop = loop,
                                    .cwd = self->cwd,
                                    .on_exit = session_on_pty_exit,
                                    .on_render = session_on_render};

  termina_screen *screen = termina_screen_fork(options);
  if (!screen) {
    syslog(LOG_ERR, "failed to spawn shell for %s", self->cwd);
    return NULL;
  }

  *termina_pty_data((termina_pty *)screen) = self;

  return screen;
}

static void session_on_pty_exit(termina_pty *pty, int64_t, int) {
  session *self = *termina_pty_data(pty);
  self->base = session_start_pty(self, termina_pty_stream(pty)->loop);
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

  self->arena = arena_init(1);
  if (!self->arena) {
    free(self);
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
      termina_screen_kill(self->base, SIGHUP);
      termina_screen_deinit(self->base);
    }
    arena_deinit(self->arena);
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

  uv_stream_t *stream = termina_pty_stream((termina_pty *)self->base);

  struct sendkey *send = slab_malloc(sizeof(*send) + len);
  assert(send);

  memcpy(&send->buf, buf, len);
  send->len = (size_t)len;
  send->write.data = self;

  uv_buf_t bufs[1] = {{.base = send->buf, .len = send->len}};

  if (uv_write(&send->write, stream, bufs, 1, session_sendkeys_on_written) <
      0) {
    slab_free(send);
  }
}

void session_resize(session *self, u16 lines, u16 cols) {
  termina_screen_resize(self->base, cols, lines);
}

static void session_on_render(termina_screen *screen,
                              termina_screen_ghostty_render render) {
  session *session = *termina_pty_data((termina_pty *)screen);
  (void)session;

  u16 y = 0;
  GhosttyResult res = GHOSTTY_SUCCESS;
  arena_clear(session->arena);

  RenderHeader *header = arena_end(session->arena);
  arena_fill(session->arena, sizeof(RenderHeader));
  header->screen = 1;

  GhosttyRenderStateCursor cursor =
      GHOSTTY_INIT_SIZED(GhosttyRenderStateCursor);
  if (ghostty_render_state_get(render.render, GHOSTTY_RENDER_STATE_DATA_CURSOR,
                               &cursor) == GHOSTTY_SUCCESS &&
      cursor.viewport_has_value && cursor.visible) {

    header->cursor.row = cursor.viewport_y;
    header->cursor.col = cursor.viewport_x;

    if (cursor.blinking) {
      header->cursor.status |= RENDER_CURSOR_BLINK;
    }

    switch (cursor.visual_style) {
    case GHOSTTY_CURSOR_STYLE_BAR:
      header->cursor.status |= RENDER_CURSOR_BAR;
      break;
    case GHOSTTY_CURSOR_STYLE_BLOCK:
      header->cursor.status |= RENDER_CURSOR_BLOCK;
      break;
    case GHOSTTY_CURSOR_STYLE_UNDERLINE:
      header->cursor.status |= RENDER_CURSOR_UNDERLINE;
      break;

    default:
      break;
    }
  }

  while (ghostty_render_state_row_iterator_next_dirty(render.row_iter, &y)) {
    syslog(LOG_INFO, "rendering line %i", y);
    res = ghostty_render_state_row_get(render.row_iter,
                                       GHOSTTY_RENDER_STATE_ROW_DATA_CELLS,
                                       &render.row_cells);

    if (res != GHOSTTY_SUCCESS)
      return;

    RenderLineHeader *line_header = arena_end(session->arena);
    arena_fill(session->arena, sizeof(RenderLineHeader));
    line_header->line = y;
    u16 size = 0;

    while (ghostty_render_state_row_cells_next(render.row_cells)) {
      uint8_t bytes[64];
      GhosttyBuffer codepoint = {.ptr = bytes, .cap = sizeof(bytes)};

      res = ghostty_render_state_row_cells_get(
          render.row_cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_UTF8,
          &codepoint);

      if (res != GHOSTTY_SUCCESS)
        return;

      if (codepoint.len == 0) {
        continue;
      } else {
        arena_push(session->arena, codepoint.ptr, codepoint.len);
        size += codepoint.len;
      }
    }

    syslog(LOG_INFO, "line size %i", size);
    line_header->size = size;
  }

  uv_buf_t buf = arena_buf(session->arena);
  for (size_t i = 0; i < session->conn_count; i++) {
    server_conn_write(session->conns[i], TAG_SESSION_RENDER, buf.base, buf.len);
  }
}

static void session_on_full_render(termina_screen *screen,
                                   termina_screen_ghostty_render render);

void session_buffer(session *session, buffer *buffer) {
  syslog(LOG_INFO, "running full render");
  termina_screen_render(session->base, session_on_full_render);

  uv_buf_t buf = arena_buf(session->arena);

  buffer_push_data(buffer, buf.base, buf.len);
}

static void session_on_full_render(termina_screen *screen,
                                   termina_screen_ghostty_render render) {
  session *session = *termina_pty_data((termina_pty *)screen);
  (void)session;

  s32 y = 0;
  GhosttyResult res = GHOSTTY_SUCCESS;
  arena_clear(session->arena);

  RenderHeader *header = arena_end(session->arena);
  arena_fill(session->arena, sizeof(RenderHeader));
  header->screen = 1;

  GhosttyRenderStateCursor cursor =
      GHOSTTY_INIT_SIZED(GhosttyRenderStateCursor);
  if (ghostty_render_state_get(render.render, GHOSTTY_RENDER_STATE_DATA_CURSOR,
                               &cursor) == GHOSTTY_SUCCESS &&
      cursor.viewport_has_value && cursor.visible) {

    header->cursor.row = cursor.viewport_y;
    header->cursor.col = cursor.viewport_x;

    if (cursor.blinking) {
      header->cursor.status |= RENDER_CURSOR_BLINK;
    }

    switch (cursor.visual_style) {
    case GHOSTTY_CURSOR_STYLE_BAR:
      header->cursor.status |= RENDER_CURSOR_BAR;
      break;
    case GHOSTTY_CURSOR_STYLE_BLOCK:
      header->cursor.status |= RENDER_CURSOR_BLOCK;
      break;
    case GHOSTTY_CURSOR_STYLE_UNDERLINE:
      header->cursor.status |= RENDER_CURSOR_UNDERLINE;
      break;

    default:
      break;
    }
  }

  while (ghostty_render_state_row_iterator_next(render.row_iter)) {
    if (ghostty_render_state_row_get(render.row_iter,
                                     GHOSTTY_RENDER_STATE_ROW_DATA_VIEWPORT_Y,
                                     &y) != GHOSTTY_SUCCESS)
      return;

    syslog(LOG_INFO, "rendering line %i", y);
    res = ghostty_render_state_row_get(render.row_iter,
                                       GHOSTTY_RENDER_STATE_ROW_DATA_CELLS,
                                       &render.row_cells);

    if (res != GHOSTTY_SUCCESS)
      return;

    RenderLineHeader *line_header = arena_end(session->arena);
    arena_fill(session->arena, sizeof(RenderLineHeader));
    line_header->line = (u16)y;
    u16 size = 0;

    while (ghostty_render_state_row_cells_next(render.row_cells)) {
      uint8_t bytes[64];
      GhosttyBuffer codepoint = {.ptr = bytes, .cap = sizeof(bytes)};

      res = ghostty_render_state_row_cells_get(
          render.row_cells, GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_UTF8,
          &codepoint);

      if (res != GHOSTTY_SUCCESS)
        return;

      if (codepoint.len == 0) {
        continue;
      } else {
        arena_push(session->arena, codepoint.ptr, codepoint.len);
        size += codepoint.len;
      }
    }

    syslog(LOG_INFO, "line size %i", size);
    line_header->size = size;
  }
}
