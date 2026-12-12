#pragma once

#include <uv.h>

typedef struct server_pty server_pty;

// Runs when the child exits, before automatic PTY cleanup.
typedef void (*server_pty_exit_cb)(server_pty *, int64_t exit_status,
                                   int term_signal);

// loop must be initialized and remain open until PTY cleanup completes.
// on_exit may be NULL.
server_pty *server_pty_fork(uv_loop_t *loop, const char *cwd,
                           server_pty_exit_cb on_exit);
s32 server_pty_resize(server_pty *, u16 cols, u16 lines);
s32 server_pty_kill(server_pty *, s32 signal);
uv_stream_t *server_pty_stream(server_pty *);
void **server_pty_data(server_pty *);

void server_pty_deinit(server_pty *);
