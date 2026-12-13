#pragma once

#include "dalloc/arena.h"
#include "termina/pty.h"
#include <ghostty/vt.h>
#include <uv.h>
typedef struct termina_screen termina_screen;

typedef struct {
  GhosttyRenderState render;
  GhosttyRenderStateRowIterator row_iter;
  GhosttyRenderStateRowCells row_cells;
} termina_screen_ghostty_render;

typedef void (*termina_screen_render_cb)(termina_screen *,
                                         termina_screen_ghostty_render);

typedef struct {
  uv_loop_t *loop;
  const char *cwd;
  termina_pty_exit_cb on_exit;
  termina_screen_render_cb on_render;
} termina_screen_options;

termina_screen *termina_screen_fork(termina_screen_options options);

s32 termina_screen_resize(termina_screen *, u16 cols, u16 lines);
s32 termina_screen_kill(termina_screen *, s32 signal);

s32 termina_screen_sendkeys(termina_screen *, const char *data, size_t len);
s32 termina_screen_render(termina_screen *, termina_screen_render_cb cb);

void termina_screen_deinit(termina_screen *);
