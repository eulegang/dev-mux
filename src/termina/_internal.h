#pragma once

#include "dalloc/ring.h"
#include "termina/pty.h"
#include "termina/screen.h"
#include <ghostty/vt.h>
#include <uv.h>

typedef enum {
  TERMINA_PTY_INIT_OK,
  TERMINA_PTY_INIT_FAILED,
  TERMINA_PTY_INIT_CLOSING, // Pending close callbacks own the allocation.
} termina_pty_init_result;

termina_pty_init_result termina_pty_init(termina_pty *pty, uv_loop_t *loop,
                                         const char *cwd,
                                         termina_pty_exit_cb on_exit);

struct termina_pty {
  uv_pipe_t pipe;
  uv_process_t proc;
  int fd;
  unsigned int closed_handles;
  termina_pty_exit_cb on_exit;
  void *data;
};

struct termina_screen {
  termina_pty pty;
  ring_t *ring;
  termina_screen_render_cb on_render;
  uv_write_t wreq;
  GhosttyTerminal term;
  GhosttyRenderState render;
  GhosttyRenderStateRowIterator row_iter;
  GhosttyRenderStateRowCells row_cells;
};
