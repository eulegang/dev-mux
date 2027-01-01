#include "runtime.h"

#include "../protocol/protocol.h"
#include "client/conn.h"
#include "client/render.h"
#include "client/term.h"
#include "config.h"
#include "dalloc/alloc.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>
#include <uv.h>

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

  assert(client_term_write(buf) == 0);
}

static void client_process(msg_tlv *msg) {
  switch (msg->tag) {
  case TAG_SESSION_SENDKEYS:
    process_sendkeys(msg);
    break;

  case TAG_SESSION_RENDER:
    client_render_process(msg);
    break;
  }
}

static void client_term_on_read(uv_stream_t *stream, ssize_t nread,
                                const uv_buf_t *buf) {

  if (nread > 0) {
    char keys[1024];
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
      assert(client_conn_send(TAG_SESSION_SENDKEYS, keys, count) == 0);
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

  if (client_conn_init(loop) < 0) {
    exit(EXIT_FAILURE);
  }

  if (client_term_init(loop) < 0) {
    exit(EXIT_FAILURE);
  }

  if (client_render_init() < 0) {
    exit(EXIT_FAILURE);
  }

  atexit(client_term_mode_reset);

  client_conn_connect(path, repository_root, client_process);

  const char term_reset[] = "\x1b[?1049h\x1b[2J\x1b[H";
  uv_buf_t buf = uv_buf_init((void *)term_reset, sizeof(term_reset) - 1);

  assert(client_term_write(buf) == 0);
  client_term_read(client_term_on_read);
  client_term_on_resize(client_send_resize);

  uv_run(loop, UV_RUN_DEFAULT);

  uv_walk(loop, client_close_handle, NULL);
}
