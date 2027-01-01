#include "conn.h"
#include "client/term.h"
#include "dalloc/alloc.h"
#include "protocol/protocol.h"

#include <stdlib.h>
#include <syslog.h>
#include <uv.h>

static buffer *conn_out;
static buffer *conn_in;

static uv_pipe_t conn;

static uv_connect_t connect_req;
static uv_write_t write_req;

static const char *unix_path = NULL;
static client_conn_process_cb handler = NULL;

static void client_conn_on_write(uv_write_t *write, int status) {
  if (status < 0) {
    syslog(LOG_ERR, "failed to write out file");
    exit(EXIT_FAILURE);
  }

  buffer_chomp(conn_out);

  msg_tlv *msg = buffer_message(conn_out);
  if (msg) {
    uv_buf_t buf = uv_buf_init((char *)msg, sizeof(*msg) + msg->len);
    uv_write(&write_req, write->handle, &buf, 1, client_conn_on_write);
  }
}

static void client_conn_on_close(uv_handle_t *) {
  buffer_deinit(conn_in);
  buffer_deinit(conn_out);
}

static void client_conn_on_read(uv_stream_t *stream, ssize_t nread,
                                const uv_buf_t *buf) {
  if (nread > 0) {
    buffer_push_raw(conn_in, buf->base, (size_t)nread);
  }

  if (nread < 0) {
    if (nread == UV_EOF) {
      syslog(LOG_INFO, "client disconnected");
    } else {
      syslog(LOG_ERR, "connection read error: %s", uv_strerror((int)nread));
    }

    if (!uv_is_closing((uv_handle_t *)stream))
      uv_close((uv_handle_t *)stream, client_conn_on_close);

    return;
  }

  if (buf) {
    slab_buf_free(buf);
  }

  if (uv_is_closing((uv_handle_t *)stream))
    return;

  msg_tlv *msg = buffer_message(conn_in);
  while (msg) {
    handler(msg);

    buffer_chomp(conn_in);
    msg = buffer_message(conn_in);
  }

  // msg = buffer_message(conn_out);
  // if (msg) {
  //   uv_buf_t bufs[] = {
  //       {.base = (char *)msg, .len = sizeof(msg_tlv) + msg->len}};
  //
  //   uv_write(&write_req, stream, bufs, 1, client_conn_on_write);
  // }
  //
}

static void client_on_connect(uv_connect_t *req, int status) {
  if (status < 0) {
    syslog(LOG_ERR, "failed to connect to %s", unix_path);
    exit(EXIT_FAILURE);
  }

  const char *git_path = req->data;

  syslog(LOG_DEBUG, "Pushing declare message");
  buffer_push_msg(conn_out, TAG_SESSION_JOIN);
  buffer_push_data(conn_out, git_path, strlen(git_path) + 1);

  int rows, cols;
  if (client_term_size(&rows, &cols) == 0) {
    Resize resize = {.lines = (u16)rows, .cols = (u16)cols};
    buffer_push_msg(conn_out, TAG_SESSION_RESIZE);
    buffer_push_data(conn_out, (const char *)&resize, sizeof(resize));
  }

  msg_tlv *msg = buffer_message(conn_out);
  if (msg) {
    syslog(LOG_INFO, "writing message out");
    uv_buf_t buf = uv_buf_init((char *)msg, sizeof(*msg) + msg->len);
    uv_write(&write_req, req->handle, &buf, 1, client_conn_on_write);
  } else {
    syslog(LOG_ERR, "no message to send");
  }

  uv_read_start(req->handle, slab_buf_alloc, client_conn_on_read);
}

s32 client_conn_init(uv_loop_t *loop) {
  if (uv_pipe_init(loop, &conn, 0) < 0) {
    syslog(LOG_ERR, "failed to initialize uv socket");
    return -1;
  }

  conn_out = buffer_init(4096);
  conn_in = buffer_init(4096);

  if (!conn_out || !conn_in) {
    syslog(LOG_ERR, "failed to initialize connection buffers");
    return -1;
  }

  return 0;
}

s32 client_conn_connect(const char *path, const char *project,
                        client_conn_process_cb cb) {
  unix_path = path;
  handler = cb;

  connect_req.data = (void *)project;
  uv_pipe_connect(&connect_req, &conn, path, client_on_connect);
  return 0;
}

s32 client_conn_send(u16 tag, const void *buf, size_t len) {
  bool empty = buffer_size(conn_out) == 0;

  if (buffer_push_msg(conn_out, tag) < 0) {
    return -1;
  }

  if (buffer_push_data(conn_out, buf, len) < 0) {
    return -1;
  }

  if (empty) {
    msg_tlv *msg = buffer_message(conn_out);
    if (!msg) {
      return -1;
    }

    uv_buf_t out = msg_uv(msg);

    return uv_write(&write_req, (uv_stream_t *)&conn, &out, 1,
                    client_conn_on_write);
  }

  return 0;
}
