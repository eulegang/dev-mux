#include "screen.h"
#include "dalloc/alloc.h"
#include "dalloc/ring.h"
#include "pty.h"

#include <assert.h>
#include <ghostty/vt.h>
#include <ghostty/vt/render.h>
#include <ghostty/vt/style.h>
#include <ghostty/vt/terminal.h>
#include <ghostty/vt/types.h>
#include <stdlib.h>
#include <syslog.h>
#include <uv.h>
#include <uv/unix.h>

#include "_internal.h"

void termina_screen_on_ghostty_pty_write(GhosttyTerminal terminal,
                                         void *userdata, const uint8_t *data,
                                         size_t len);

static void termina_screen_push_render(termina_screen *screen);

static void termina_screen_readcb(uv_stream_t *stream, ssize_t nread,
                                  const uv_buf_t *buf) {
  termina_screen *screen = (termina_screen *)stream->data;
  if (nread < 0) {
    // IO ERROR
    return;
  }

  if (nread == 0) {
    // hang up

    return;
  }

  ghostty_terminal_vt_write(screen->term, (const u8 *)buf->base, (size_t)nread);

  termina_screen_push_render(screen);
}

termina_screen *termina_screen_fork(termina_screen_options options) {
  termina_screen *self = malloc(sizeof(termina_screen));
  termina_pty_init_result pty_result = TERMINA_PTY_INIT_FAILED;

  if (!self) {
    goto err_0;
  }

  GhosttyResult res =
      ghostty_terminal_new(NULL, &self->term, DEFAULT_COLS, DEFAULT_LINES);

  if (res != GHOSTTY_SUCCESS) {
    goto err_1;
  }

  self->on_render = options.on_render;
  self->ring = ring_init(1);

  if (!self->ring) {
    goto err_2;
  }

  if (ghostty_terminal_set(self->term, GHOSTTY_TERMINAL_OPT_USERDATA, self) !=
      GHOSTTY_SUCCESS) {
    goto err_3;
  }

  if (ghostty_terminal_set(self->term, GHOSTTY_TERMINAL_OPT_WRITE_PTY,
                           (const void *)termina_screen_on_ghostty_pty_write) !=
      GHOSTTY_SUCCESS) {
    goto err_3;
  }

  if (ghostty_render_state_new(NULL, &self->render) != GHOSTTY_SUCCESS) {
    goto err_3;
  }

  if (ghostty_render_state_row_iterator_new(NULL, &self->row_iter) !=
      GHOSTTY_SUCCESS) {
    goto err_render;
  }

  if (ghostty_render_state_row_cells_new(NULL, &self->row_cells) !=
      GHOSTTY_SUCCESS) {
    goto err_row_iter;
  }

  pty_result =
      termina_pty_init(&self->pty, options.loop, options.cwd, options.on_exit);
  if (pty_result != TERMINA_PTY_INIT_OK) {
    goto err_row_cells;
  }

  uv_read_start(termina_pty_stream(&self->pty), slab_buf_alloc,
                termina_screen_readcb);

  return self;

err_row_cells:
  ghostty_render_state_row_cells_free(self->row_cells);
err_row_iter:
  ghostty_render_state_row_iterator_free(self->row_iter);
err_render:
  ghostty_render_state_free(self->render);
err_3:
  ring_deinit(self->ring);
err_2:
  ghostty_terminal_free(self->term);
err_1:
  if (pty_result != TERMINA_PTY_INIT_CLOSING) {
    free(self);
  }
err_0:
  return NULL;
}

s32 termina_screen_resize(termina_screen *self, u16 cols, u16 lines) {
  s32 res = termina_pty_resize(&self->pty, cols, lines);
  ghostty_terminal_resize(self->term, cols, lines, 32, 32);

  return res;
}

s32 termina_screen_kill(termina_screen *self, s32 signal) {
  return termina_pty_kill(&self->pty, signal);
}

struct write_ctx {
  termina_screen *screen;
  size_t len;
};

static void termina_screen_write_cleanup(uv_write_t *req, int status) {
  auto ctx = (struct write_ctx *)req->data;
  if (status < 0) {
    uv_handle_t *handle = (uv_handle_t *)termina_pty_stream(&ctx->screen->pty);
    if (!uv_is_closing(handle)) {
      // Close handle well
    };
    return;
  }

  ring_commit(ctx->screen->ring, ctx->len);

  auto screen = ctx->screen;
  size_t len = ring_size(ctx->screen->ring);

  free(req->data);
  if (len != 0) {
    ctx = malloc(sizeof(struct write_ctx));
    assert(ctx);

    *ctx = (struct write_ctx){.screen = screen, .len = len};

    uv_buf_t uv_buf = ring_buf(screen->ring);
    screen->wreq.data = ctx;

    uv_write(&screen->wreq, termina_pty_stream(&screen->pty), &uv_buf, 1,
             termina_screen_write_cleanup);
  }
}

s32 termina_screen_sendkeys(termina_screen *self, const char *buf, size_t len) {
  bool empty = ring_size(self->ring) == 0;
  size_t acked = ring_write(self->ring, buf, len);

  if (acked != len) {
    return -1;
  }

  if (empty) {
    struct write_ctx *ctx = malloc(sizeof(struct write_ctx));
    if (!ctx) {
      return -1;
    }

    *ctx = (struct write_ctx){.screen = self, .len = len};

    uv_buf_t uv_buf = ring_buf(self->ring);
    self->wreq.data = ctx;

    uv_write(&self->wreq, termina_pty_stream(&self->pty), &uv_buf, 1,
             termina_screen_write_cleanup);
  }

  return 0;
}

void termina_screen_deinit(termina_screen *self) {
  if (!self) {
    return;
  }

  termina_pty_deinit(&self->pty);

  ring_deinit(self->ring);

  ghostty_render_state_row_cells_free(self->row_cells);
  ghostty_render_state_row_iterator_free(self->row_iter);
  ghostty_render_state_free(self->render);
  ghostty_terminal_free(self->term);
}

void termina_screen_on_ghostty_pty_write(GhosttyTerminal terminal,
                                         void *userdata, const uint8_t *data,
                                         size_t len) {
  (void)terminal;
  termina_screen *screen = (termina_screen *)userdata;

  assert(termina_screen_sendkeys(screen, (const char *)data, len) == 0);
}

static void termina_screen_push_render(termina_screen *screen) {
  if (!screen->on_render)
    return;

  if (ghostty_render_state_update(screen->render, screen->term) !=
      GHOSTTY_SUCCESS) {
    syslog(LOG_ERR, "failed to update ghostty render state");
    return;
  }

  if (ghostty_render_state_get(screen->render,
                               GHOSTTY_RENDER_STATE_DATA_ROW_ITERATOR,
                               &screen->row_iter) != GHOSTTY_SUCCESS) {
    syslog(LOG_ERR, "failed to update ghostty render state");
    return;
  }

  termina_screen_ghostty_render render = {
      screen->render,
      screen->row_iter,
      screen->row_cells,
  };

  screen->on_render(screen, render);

  if (ghostty_render_state_clean(screen->render) != GHOSTTY_SUCCESS) {
    syslog(LOG_ERR, "failed to clean ghostty render state");
    return;
  }
}

s32 termina_screen_render(termina_screen *screen, termina_screen_render_cb cb) {
  if (!cb)
    return 0;

  if (ghostty_render_state_update(screen->render, screen->term) !=
      GHOSTTY_SUCCESS) {
    syslog(LOG_ERR, "failed to update ghostty render state");
    return -1;
  }

  if (ghostty_render_state_get(screen->render,
                               GHOSTTY_RENDER_STATE_DATA_ROW_ITERATOR,
                               &screen->row_iter) != GHOSTTY_SUCCESS) {
    syslog(LOG_ERR, "failed to update ghostty render state");
    return -1;
  }

  termina_screen_ghostty_render render = {
      screen->render,
      screen->row_iter,
      screen->row_cells,
  };

  cb(screen, render);
  // screen->on_render(screen, render);

  if (ghostty_render_state_clean(screen->render) != GHOSTTY_SUCCESS) {
    syslog(LOG_ERR, "failed to clean ghostty render state");
    return -1;
  }

  return 0;
}
