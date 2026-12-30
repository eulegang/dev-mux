#include "runtime.h"

#include "../protocol/protocol.h"
#include "config.h"
#include "dalloc/alloc.h"
#include "dalloc/arena.h"
#include "dalloc/ring.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>
#include <uv.h>

uv_connect_t client_conn_connect;

buffer *conn_out;
buffer *conn_in;
ring_t *term_out_buf;
size_t term_out_len;

uv_write_t client_conn_write;
uv_write_t client_conn_rwrite;
uv_write_t client_conn_twrite;
uv_pipe_t client_conn;
const char *git_path;

uv_signal_t resize_signal;
uv_tty_t term_in;
uv_tty_t term_out;
uv_write_t term_write_phase;
uv_write_t term_out_req;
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

static void client_term_read_alloc_cb(uv_handle_t *, size_t suggested,
                                      uv_buf_t *buf) {

  buf->base = TERM_READ_BUF;
  buf->len = suggested < 1024 ? suggested : 1024;
}

static void client_alloc_buffer(uv_handle_t *handle, size_t suggested,
                                uv_buf_t *buf) {
  (void)handle;
  buf->base = malloc(suggested);
  buf->len = buf->base ? suggested : 0;
}

static void term_write(uv_buf_t buf);

static void client_conn_on_close(uv_handle_t *) {
  buffer_deinit(conn_in);
  buffer_deinit(conn_out);
}

static void client_conn_on_write(uv_write_t *write, int status) {
  if (status < 0) {
    syslog(LOG_ERR, "failed to write out file");
    exit(EXIT_FAILURE);
  }

  syslog(LOG_INFO, "written message");

  buffer_chomp(conn_out);

  msg_tlv *msg = buffer_message(conn_out);
  if (msg) {
    uv_buf_t buf = uv_buf_init((char *)msg, sizeof(*msg) + msg->len);
    uv_write(&client_conn_write, write->handle, &buf, 1, client_conn_on_write);
  }
}

static void client_slab_free(uv_write_t *write, int status) {
  if (status < 0) {
    syslog(LOG_ERR, "failed to write out file");
    exit(EXIT_FAILURE);
  }

  syslog(LOG_INFO, "written message");

  slab_free(write->data);
}

static void client_send_resize(u16 lines, u16 cols) {
  static uv_write_t resize_req;
  msg_tlv *msg = slab_malloc(0x1000);
  assert(msg);
  msg->tag = TAG_SESSION_RESIZE;
  msg->len = sizeof(Resize);
  Resize *resize = (Resize *)(msg + 1);
  resize->cols = cols;
  resize->lines = lines;

  uv_buf_t buf = {.base = (char *)msg, .len = sizeof(msg_tlv) + sizeof(Resize)};
  resize_req.data = msg;

  uv_write(&resize_req, (uv_stream_t *)&client_conn, &buf, 1, client_slab_free);
}

static void client_on_resize(uv_signal_t *watcher, int) {
  uv_tty_t *tty = watcher->data;
  int cols, rows;

  if (uv_tty_get_winsize(tty, &cols, &rows) == 0) {
    client_send_resize((u16)rows, (u16)cols);
  }
}

static void client_process_write_cleanup(uv_write_t *req, int status) {
  (void)status;
  free(req);
}

static void process_sendkeys(msg_tlv *msg) {
  char *buf = malloc(sizeof(uv_write_t) + msg->len);
  assert(buf);
  memcpy(buf + sizeof(uv_write_t), msg->bytes, msg->len);

  uv_buf_t bufs[1] = {
      {.base = buf + sizeof(uv_write_t), .len = msg->len},
  };

  uv_write((uv_write_t *)buf, (uv_stream_t *)&term_out, bufs, 1,
           client_process_write_cleanup);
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

  term_write(arena_buf_out);
}

static void client_process(msg_tlv *msg) {
  syslog(LOG_INFO, "msg: %x len: %i", msg->tag, msg->len);

  switch (msg->tag) {
  case TAG_SESSION_SENDKEYS:
    process_sendkeys(msg);
    break;

  case TAG_SESSION_RENDER:
    process_render(msg);
    break;
  }
}

static void client_conn_on_read(uv_stream_t *stream, ssize_t nread,
                                const uv_buf_t *buf) {
  if (nread > 0) {
    buffer_push_raw(conn_in, buf->base, (size_t)nread);
  }

  if (buf) {
    free(buf->base);
  }

  if (uv_is_closing((uv_handle_t *)stream))
    return;

  msg_tlv *msg = buffer_message(conn_in);
  while (msg) {
    client_process(msg);

    buffer_chomp(conn_in);
    msg = buffer_message(conn_in);
  }

  msg = buffer_message(conn_out);
  if (msg) {
    uv_buf_t bufs[] = {
        {.base = (char *)msg, .len = sizeof(msg_tlv) + msg->len}};

    uv_write(&client_conn_rwrite, stream, bufs, 1, client_conn_on_write);
  }

  if (nread < 0) {
    if (nread == UV_EOF) {
      syslog(LOG_INFO, "client disconnected");
    } else {
      syslog(LOG_ERR, "connection read error: %s", uv_strerror((int)nread));
    }

    if (!uv_is_closing((uv_handle_t *)stream))
      uv_close((uv_handle_t *)stream, client_conn_on_close);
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
      buffer_push_msg(conn_out, TAG_SESSION_SENDKEYS);
      buffer_push_data(conn_out, keys, count);
    }
  }

  msg_tlv *msg = buffer_message(conn_out);
  if (msg) {
    uv_buf_t bufs[] = {
        {.base = (char *)msg, .len = sizeof(msg_tlv) + msg->len}};

    uv_write(&client_conn_twrite, (uv_stream_t *)&client_conn, bufs, 1,
             client_conn_on_write);
  }

  if (nread < 0) {
    if (nread == UV_EOF) {
      syslog(LOG_INFO, "terminal disconnected");
    } else {
      syslog(LOG_ERR, "termina read error: %s", uv_strerror((int)nread));
    }

    if (!uv_is_closing((uv_handle_t *)stream))
      uv_close((uv_handle_t *)stream, client_conn_on_close);
  }

  uv_read_start((uv_stream_t *)&term_in, client_term_read_alloc_cb,
                client_term_on_read);
}

static void client_on_connect(uv_connect_t *conn, int status) {
  const char *path = (const char *)conn->data;

  if (status < 0) {
    syslog(LOG_ERR, "failed to connect to %s", path);
    exit(EXIT_FAILURE);
  }

  syslog(LOG_INFO, "Pushing declare message");
  buffer_push_msg(conn_out, TAG_SESSION_JOIN);
  buffer_push_data(conn_out, git_path, strlen(git_path) + 1);

  int rows, cols;
  if (uv_tty_get_winsize(&term_out, &cols, &rows) == 0) {
    Resize resize = {.lines = (u16)rows, .cols = (u16)cols};
    buffer_push_msg(conn_out, TAG_SESSION_RESIZE);
    buffer_push_data(conn_out, (const char *)&resize, sizeof(resize));
  }

  msg_tlv *msg = buffer_message(conn_out);
  if (msg) {
    syslog(LOG_INFO, "writing message out");
    uv_buf_t buf = uv_buf_init((char *)msg, sizeof(*msg) + msg->len);
    uv_write(&client_conn_write, conn->handle, &buf, 1, client_conn_on_write);
  } else {
    syslog(LOG_ERR, "no message to send");
  }

  uv_read_start(conn->handle, client_alloc_buffer, client_conn_on_read);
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

  git_path = repository_root;
  runtime_config = config;
  prefix_pending = false;

  conn_out = buffer_init(4096);
  conn_in = buffer_init(4096);
  term_out_buf = ring_init(1);

  assert(conn_out);
  assert(conn_in);

  render_arena = arena_init(1);
  assert(render_arena);

  if (uv_pipe_init(uv_default_loop(), &client_conn, 0) < 0) {
    syslog(LOG_ERR, "failed to initialize uv socket");
    exit(EXIT_FAILURE);
  }

  if (uv_tty_init(uv_default_loop(), &term_in, 0, 1) < 0) {
    syslog(LOG_ERR, "failed to initialize term input");
    exit(EXIT_FAILURE);
  }

  if (uv_tty_init(uv_default_loop(), &term_out, 1, 0) < 0) {
    syslog(LOG_ERR, "failed to initialize term output");
    exit(EXIT_FAILURE);
  }

  if (uv_signal_init(uv_default_loop(), &resize_signal) < 0) {
    syslog(LOG_ERR, "failed to initialize resize signal");
    exit(EXIT_FAILURE);
  }

  atexit(client_term_mode_reset);

  if (uv_tty_set_mode(&term_out, UV_TTY_MODE_RAW) != 0) {
    syslog(LOG_ERR, "failed to initialize term output");
    exit(EXIT_FAILURE);
  }

  if (uv_tty_set_mode(&term_in, UV_TTY_MODE_RAW) != 0) {
    syslog(LOG_ERR, "failed to initialize term output");
    exit(EXIT_FAILURE);
  }

  client_conn_connect.data = path;
  uv_pipe_connect(&client_conn_connect, &client_conn, path, client_on_connect);

  uv_buf_t bufs = {.base = "\x1b[?1049h\x1b[2J\x1b[H",
                   .len = sizeof("\x1b[?1049h\x1b[2J\x1b[H") - 1};

  term_write(bufs);

  uv_read_start((uv_stream_t *)&term_in, client_term_read_alloc_cb,
                client_term_on_read);

  resize_signal.data = &term_out;
  uv_signal_start(&resize_signal, client_on_resize, SIGWINCH);

  uv_run(uv_default_loop(), UV_RUN_DEFAULT);

  uv_walk(uv_default_loop(), client_close_handle, NULL);
}

static void client_term_on_write(uv_write_t *req, int status) {
  if (status < 0) {
    syslog(LOG_ERR, "failed to write out file");
    exit(EXIT_FAILURE);
  }

  size_t *len_ptr = (size_t *)req->data;

  ring_commit(term_out_buf, *len_ptr);

  uv_buf_t buf = ring_buf(term_out_buf);

  if (buf.len) {
    *len_ptr = buf.len;
    uv_write(req, req->handle, &buf, 1, client_term_on_write);
  }
}

static void term_write(uv_buf_t buf) {
  static size_t len = 0;
  bool empty = ring_size(term_out_buf) == 0;

  size_t n = ring_write(term_out_buf, buf.base, buf.len);

  if (empty && n > 0) {
    len = buf.len;
    term_out_req.data = &len;

    uv_write(&term_out_req, (uv_stream_t *)&term_out, &buf, 1,
             client_term_on_write);
  }
}
