#include "handle.h"
#include "protocol/protocol.h"
#include "server/session.h"
#include "server/state.h"

#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>

#define SESSION_UNINIT 0xFF
#define SESSION_INIT 0xFE

struct server_handle {
  session_id session;
  uint16_t phase;
};

server_handle *server_handle_init() {
  server_handle *self = malloc(sizeof(server_handle));

  if (!self)
    return NULL;

  self->session = NULL_SESSION;

  return self;
}

void server_handle_deinit(server_handle *self) { free(self); }

static ssize_t server_handle_send_err(buffer *out, const char *msg) {
  ssize_t res = buffer_push_msg(out, TAG_SESSION_ERROR);

  if (res < 0)
    return res;

  res = buffer_push_data(out, msg, strlen(msg) + 1);

  if (res < 0)
    return res;

  return 0;
}

bool server_handle_process(server_handle *self, server_conn *conn, msg_tlv *msg,
                           buffer *out) {
  syslog(LOG_INFO, "Handling a message: %#02x", msg->tag);

  switch (msg->tag) {
  case TAG_SESSION_JOIN: {
    const char *path = (const char *)msg->bytes;

    session_id id = server_state_attach(path);

    if (id) {

      if (self->session != NULL_SESSION && self->session != id) {
        server_state_unregister(self->session, conn);
      }

      self->session = id;
      server_state_register(id, conn);

      session *session = server_state_resolve(id);
      buffer_push_msg(out, TAG_SESSION_RENDER);
      session_buffer(session, out);
    } else {
      server_handle_send_err(out, "failed to select a session");
    }
  } break;

  case TAG_SESSION_SENDKEYS: {
    for (size_t i = 0; i < msg->len; i++) {
      uint8_t ch = msg->bytes[i];
      if (ch >= ' ' && ch <= '~') {
        syslog(LOG_INFO, "key sent: %c", ch);
      } else {
        syslog(LOG_INFO, "key sent: %#02x", ch);
      }
    }

    if (self->session) {
      server_state_sendkeys(self->session, (const char *)msg->bytes, msg->len);
    }
  } break;

  case TAG_SESSION_RESIZE: {
    session *session = server_state_resolve(self->session);
    Resize *resize = (Resize *)msg->bytes;

    session_resize(session, resize->lines, resize->cols);

  } break;

  default:
    server_handle_send_err(out, "improper message sent");
    syslog(LOG_ERR, "found unhandled tag %#02x", msg->tag);
    break;
  }

  return true;
}

void server_handle_disconnect(server_handle *self, server_conn *conn) {
  if (self->session != NULL_SESSION) {
    server_state_unregister(self->session, conn);
    self->session = NULL_SESSION;
  }
}
