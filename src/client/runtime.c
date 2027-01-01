#include "runtime.h"

#include "../protocol/protocol.h"
#include "client/conn.h"
#include "client/term.h"
#include "config.h"
#include "dalloc/alloc.h"
#include "dalloc/arena.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>
#include <uv.h>

arena_t *render_arena;

char TERM_READ_BUF[1024];
static const client_config *runtime_config;
static bool prefix_pending;

static void client_close_handle(uv_handle_t *handle, void *) {
  if (uv_is_closing(handle))
    return;

  if (handle->type == UV_NAMED_PIPE) {
    uv_close(handle, NULL);
  }
}

static void client_send_resize(u16 lines, u16 cols) {
  Resize resize = {
      .cols = cols,
      .lines = lines,
  };

  assert(client_conn_send(TAG_SESSION_RESIZE, &resize, sizeof(resize)) == 0);
}

static void process_sendkeys(msg_tlv *msg) {
  uv_buf_t buf = {.base = (char *)msg->bytes, .len = msg->len};

  client_term_write(buf);
}

static void process_render(msg_tlv *msg) {
  size_t it = 0;
  static u16 status = 0;

  arena_clear(render_arena);
  arena_push_str(render_arena, "\x1b[?2026h");

  RenderHeader header = *(RenderHeader *)(msg->bytes + it);
  it += sizeof(RenderHeader);
  (void)header;

  char buf[256];
  int len;

  while (it < msg->len) {
    RenderLineHeader line_header = *(RenderLineHeader *)(msg->bytes + it);
    it += sizeof(RenderLineHeader);

    len = snprintf(buf, sizeof(buf), "\x1b[%dH\x1b[K", line_header.line + 1);

    arena_push(render_arena, (const u8 *)buf, (size_t)len);

    arena_push(render_arena, msg->bytes + it, line_header.size);
    it += line_header.size;
  }

  len = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", header.cursor.row + 1,
                 header.cursor.col + 1);

  arena_push(render_arena, (const u8 *)buf, (size_t)len);

  if (status != header.cursor.status) {
    if (header.cursor.status & RENDER_CURSOR_RESET) {
      arena_push_str(render_arena, "\x1b[0 q");
    } else {
      if (header.cursor.status & RENDER_CURSOR_BAR) {
        if (header.cursor.status & RENDER_CURSOR_BLINK) {
          arena_push_str(render_arena, "\x1b[5 q");
        } else {
          arena_push_str(render_arena, "\x1b[6 q");
        }
      } else if (header.cursor.status & RENDER_CURSOR_UNDERLINE) {
        if (header.cursor.status & RENDER_CURSOR_BLINK) {
          arena_push_str(render_arena, "\x1b[3 q");
        } else {
          arena_push_str(render_arena, "\x1b[4 q");
        }
      } else if (header.cursor.status & RENDER_CURSOR_BLOCK) {
        if (header.cursor.status & RENDER_CURSOR_BLINK) {
          arena_push_str(render_arena, "\x1b[1 q");
        } else {
          arena_push_str(render_arena, "\x1b[2 q");
        }
      }
    }

    status = header.cursor.status;
  }

  arena_push_str(render_arena, "\x1b[?2026l");

  uv_buf_t arena_buf_out = arena_buf(render_arena);

  client_term_write(arena_buf_out);
}

static void client_process(msg_tlv *msg) {
  switch (msg->tag) {
  case TAG_SESSION_SENDKEYS:
    process_sendkeys(msg);
    break;

  case TAG_SESSION_RENDER:
    process_render(msg);
    break;
  }
}

static void client_term_on_read(uv_stream_t *stream, ssize_t nread,
                                const uv_buf_t *buf) {

  if (nread > 0) {
    char keys[sizeof(TERM_READ_BUF)];
    size_t count = 0;

    const char *it = buf->base;
    size_t len = (size_t)nread;

    while (len != 0) {
      const char *cache = it;
      bool forward =
          client_config_process(runtime_config, &prefix_pending, &it, &len);

      if (cache == it) {
        syslog(LOG_ERR, "failed to advance when processing keystroke \"%.*s\"",
               (int)buf->len, buf->base);

        break;
      }

      if (forward) {
        assert(it > cache);
        size_t n = (size_t)(it - cache);
        memcpy(keys + count, cache, n);

        count += n;
      }
    }

    if (count) {
      client_conn_send(TAG_SESSION_SENDKEYS, keys, count);
    }
  }

  if (nread < 0) {
    if (nread == UV_EOF) {
      syslog(LOG_INFO, "terminal disconnected");
    } else {
      syslog(LOG_ERR, "termina read error: %s", uv_strerror((int)nread));
    }

    if (!uv_is_closing((uv_handle_t *)stream))
      uv_close((uv_handle_t *)stream, NULL);
  }
}

static void client_term_mode_reset() {
  uv_tty_reset_mode();

  // may be hacky but on exit make one attempt to exit alternate screen
  static const char leave[] = "\x1b[?1049l";
  write(1, leave, sizeof(leave) - 1);
}

void client_runtime_start(char *path, const char *repository_root,
                          const client_config *config) {
  slab_init();

  uv_loop_t *loop = uv_default_loop();

  runtime_config = config;
  prefix_pending = false;

  render_arena = arena_init(1);
  assert(render_arena);

  if (client_conn_init(loop) < 0) {
    exit(EXIT_FAILURE);
  }
  if (client_term_init(loop) < 0) {
    exit(EXIT_FAILURE);
  }

  atexit(client_term_mode_reset);

  client_conn_connect(path, repository_root, client_process);

  const char term_reset[] = "\x1b[?1049h\x1b[2J\x1b[H";
  uv_buf_t buf = uv_buf_init((void *)term_reset, sizeof(term_reset) - 1);

  client_term_write(buf);
  client_term_read(client_term_on_read);
  client_term_on_resize(client_send_resize);

  uv_run(loop, UV_RUN_DEFAULT);

  uv_walk(loop, client_close_handle, NULL);
}
