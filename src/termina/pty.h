#pragma once

#define DEFAULT_LINES 65
#define DEFAULT_COLS 200

#include <uv.h>

typedef struct termina_pty termina_pty;

typedef void (*termina_pty_exit_cb)(termina_pty *, int64_t exit_status,
                                    int term_signal);
typedef struct {
  uv_loop_t *loop;
  const char *cwd;
  termina_pty_exit_cb on_exit;
} termina_pty_options;

termina_pty *termina_pty_fork(termina_pty_options options);
s32 termina_pty_resize(termina_pty *, u16 cols, u16 lines);
s32 termina_pty_kill(termina_pty *, s32 signal);
uv_stream_t *termina_pty_stream(termina_pty *);
void **termina_pty_data(termina_pty *);

void termina_pty_deinit(termina_pty *);
