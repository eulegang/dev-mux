#include "term.h"
#include "dalloc/alloc.h"
#include "dalloc/ring.h"

#include <stdlib.h>
#include <syslog.h>

static uv_tty_t term_in;
static uv_tty_t term_out;
uv_signal_t resize_signal;

static ring_t *term_out_buf;

static uv_write_t term_out_req;
static uv_read_cb user_read_handle;
static client_term_resize_cb resize_cb;

s32 client_term_init(uv_loop_t *loop) {
  if (uv_tty_init(loop, &term_in, 0, 1) < 0) {
    syslog(LOG_ERR, "failed to initialize term input");
    return -1;
  }

  if (uv_tty_init(loop, &term_out, 1, 0) < 0) {
    syslog(LOG_ERR, "failed to initialize term output");
    return -1;
  }

  if (uv_signal_init(loop, &resize_signal) < 0) {
    syslog(LOG_ERR, "failed to initialize resize signal");
    return -1;
  }

  if (uv_tty_set_mode(&term_out, UV_TTY_MODE_RAW) != 0) {
    syslog(LOG_ERR, "failed to set raw mode term output");
    return -1;
  }

  if (uv_tty_set_mode(&term_in, UV_TTY_MODE_RAW) != 0) {
    syslog(LOG_ERR, "failed to set raw mode term input");
    return -1;
  }

  term_out_buf = ring_init(1);
  if (!term_out_buf) {
    syslog(LOG_ERR, "failed to initialize output ring");
    return -1;
  }

  return 0;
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

s32 client_term_write(uv_buf_t buf) {
  static size_t len = 0;
  bool empty = ring_size(term_out_buf) == 0;

  size_t n = ring_write(term_out_buf, buf.base, buf.len);

  if (empty && n > 0) {
    len = buf.len;
    term_out_req.data = &len;

    uv_write(&term_out_req, (uv_stream_t *)&term_out, &buf, 1,
             client_term_on_write);
  }

  return 0;
}

s32 client_term_size(s32 *rows, s32 *cols) {
  return uv_tty_get_winsize(&term_out, cols, rows);
}

static void client_term_on_read(uv_stream_t *stream, ssize_t nread,
                                const uv_buf_t *buf) {
  if (user_read_handle) {
    user_read_handle(stream, nread, buf);
  }

  slab_buf_free(buf);
}

s32 client_term_read(uv_read_cb cb) {
  user_read_handle = cb;
  return uv_read_start((uv_stream_t *)&term_in, slab_buf_alloc,
                       client_term_on_read);
}

static void client_on_resize(uv_signal_t *watcher, int) {
  uv_tty_t *tty = watcher->data;
  int cols, rows;

  if (resize_cb && uv_tty_get_winsize(tty, &cols, &rows) == 0) {
    resize_cb((u16)rows, (u16)cols);
  }
}

s32 client_term_on_resize(client_term_resize_cb cb) {
  resize_cb = cb;
  resize_signal.data = &term_out;
  return uv_signal_start(&resize_signal, client_on_resize, SIGWINCH);
}
