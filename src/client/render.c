#include "render.h"
#include "client/term.h"
#include "dalloc/arena.h"

#include <assert.h>
#include <syslog.h>

static arena_t *render;
static u16 cache = 0;

static const char ANSI_TRANSACT_BEGIN[] = "\x1b[?2026h";
static const char ANSI_TRANSACT_END[] = "\x1b[?2026l";

static const char ANSI_CURSOR_RESET[] = "\x1b[0 q";
static const char ANSI_CURSOR_BAR[] = "\x1b[6 q";
static const char ANSI_CURSOR_BAR_BLINK[] = "\x1b[5 q";
static const char ANSI_CURSOR_UNDERLINE[] = "\x1b[4 q";
static const char ANSI_CURSOR_UNDERLINE_BLINK[] = "\x1b[3 q";
static const char ANSI_CURSOR_BLOCK[] = "\x1b[1 q";
static const char ANSI_CURSOR_BLOCK_BLINK[] = "\x1b[2 q";

static s32 client_render_push_cursor_status(u16 status);

s32 client_render_init(void) {
  render = arena_init(1);

  if (!render) {
    syslog(LOG_ERR, "failed to initialize render arena");
    return -1;
  }

  return 0;
}

s32 client_render_process(msg_tlv *msg) {
  size_t it = 0;

  arena_clear(render);
  arena_push_str(render, ANSI_TRANSACT_BEGIN);

  RenderHeader header = *(RenderHeader *)(msg->bytes + it);
  it += sizeof(RenderHeader);
  (void)header;

  char buf[256];
  int len;

  while (it < msg->len) {
    RenderLineHeader line_header = *(RenderLineHeader *)(msg->bytes + it);
    it += sizeof(RenderLineHeader);

    len = snprintf(buf, sizeof(buf), "\x1b[%dH\x1b[K", line_header.line + 1);

    arena_push(render, (const u8 *)buf, (size_t)len);

    arena_push(render, msg->bytes + it, line_header.size);
    it += line_header.size;
  }

  len = snprintf(buf, sizeof(buf), "\x1b[%d;%dH", header.cursor.row + 1,
                 header.cursor.col + 1);

  arena_push(render, (const u8 *)buf, (size_t)len);

  client_render_push_cursor_status(header.cursor.status);

  arena_push_str(render, ANSI_TRANSACT_END);

  uv_buf_t arena_buf_out = arena_buf(render);

  return client_term_write(arena_buf_out);
}

static s32 client_render_push_cursor_status(u16 current) {
  if (cache != current) {
    if (current & RENDER_CURSOR_RESET) {
      arena_push_str(render, ANSI_CURSOR_RESET);
    } else {
      if (current & RENDER_CURSOR_BAR) {
        if (current & RENDER_CURSOR_BLINK) {
          arena_push_str(render, ANSI_CURSOR_BAR_BLINK);
        } else {
          arena_push_str(render, ANSI_CURSOR_BAR);
        }
      } else if (current & RENDER_CURSOR_UNDERLINE) {
        if (current & RENDER_CURSOR_BLINK) {
          arena_push_str(render, ANSI_CURSOR_UNDERLINE_BLINK);
        } else {
          arena_push_str(render, ANSI_CURSOR_UNDERLINE);
        }
      } else if (current & RENDER_CURSOR_BLOCK) {
        if (current & RENDER_CURSOR_BLINK) {
          arena_push_str(render, ANSI_CURSOR_BLOCK_BLINK);
        } else {
          arena_push_str(render, ANSI_CURSOR_BLOCK);
        }
      }
    }

    cache = current;
  }

  return 0;
}
