#include "pty.h"

#include <assert.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <uv.h>

#ifdef __linux__
#include <pty.h>
#else
#include <util.h>
#endif

#include "_internal.h"

static_assert(offsetof(struct termina_screen, pty) == 0);

static void termina_pty_on_close(uv_handle_t *handle) {
  termina_pty *pty = handle->data;

  if (++pty->closed_handles == 2) {
    free(pty);
  }
}

static void termina_pty_on_exit(uv_process_t *req, int64_t exit_status,
                                int term_signal) {
  termina_pty *pty = req->data;

  if (pty->on_exit) {
    pty->on_exit(pty, exit_status, term_signal);
  }
  termina_pty_deinit(pty);
}

termina_pty *termina_pty_fork(termina_pty_options options) {
  termina_pty *self = malloc(sizeof(termina_pty));
  if (!self) {
    return NULL;
  }

  termina_pty_init_result result =
      termina_pty_init(self, options.loop, options.cwd, options.on_exit);
  if (result == TERMINA_PTY_INIT_FAILED) {
    free(self);
  }
  return result == TERMINA_PTY_INIT_OK ? self : NULL;
}

s32 termina_pty_resize(termina_pty *self, u16 cols, u16 lines) {
  struct winsize ws = {
      .ws_row = lines,
      .ws_col = cols,
  };

  return ioctl(self->fd, TIOCSWINSZ, &ws);
}

s32 termina_pty_kill(termina_pty *self, s32 signal) {
  return uv_process_kill(&self->proc, signal);
}

uv_stream_t *termina_pty_stream(termina_pty *self) {
  return (uv_stream_t *)self;
}

void **termina_pty_data(termina_pty *self) {
  return (void *)((char *)self + offsetof(termina_pty, data));
}

void termina_pty_deinit(termina_pty *pty) {
  uv_handle_t *pipe = (uv_handle_t *)&pty->pipe;
  uv_handle_t *proc = (uv_handle_t *)&pty->proc;

  if (!uv_is_closing(pipe)) {
    uv_close(pipe, termina_pty_on_close);
  }
  if (!uv_is_closing(proc)) {
    uv_close(proc, termina_pty_on_close);
  }
}

termina_pty_init_result termina_pty_init(termina_pty *pty, uv_loop_t *loop,
                                         const char *cwd,
                                         termina_pty_exit_cb on_exit) {
  if (!cwd) {
    errno = EINVAL;
    return TERMINA_PTY_INIT_FAILED;
  }

  if (!loop) {
    loop = uv_default_loop();
  }

  int mfd, sfd;
  struct winsize size = {.ws_col = DEFAULT_COLS, .ws_row = DEFAULT_LINES};

  if (openpty(&mfd, &sfd, NULL, NULL, &size) < 0) {
    return TERMINA_PTY_INIT_FAILED;
  }

  fcntl(mfd, F_SETFD, FD_CLOEXEC);
  pty->fd = mfd;
  pty->closed_handles = 0;
  pty->on_exit = on_exit;
  pty->data = NULL;

  if (uv_pipe_init(loop, &pty->pipe, 0) < 0) {
    goto err_close;
  }

  pty->pipe.data = pty;
  if (uv_pipe_open(&pty->pipe, mfd) < 0) {
    close(mfd);
    close(sfd);
    pty->closed_handles = 1; // Only the pipe was initialized.
    uv_close((uv_handle_t *)&pty->pipe, termina_pty_on_close);
    return TERMINA_PTY_INIT_CLOSING;
  }

  uv_process_options_t spawn_opts = {0};

  char *args[3];
  args[0] = "zsh";
  args[1] = "-i";
  args[2] = NULL;

  uv_stdio_container_t stdio[3];
  for (int i = 0; i < 3; i++) {
    stdio[i].data.fd = sfd;
    stdio[i].flags = UV_INHERIT_FD;
  }

  spawn_opts.args = args;
  spawn_opts.cwd = cwd;
  spawn_opts.file = "zsh";
  spawn_opts.flags = UV_PROCESS_DETACHED;
  spawn_opts.stdio = stdio;
  spawn_opts.stdio_count = 3;
  spawn_opts.exit_cb = termina_pty_on_exit;

  int err = uv_spawn(loop, &pty->proc, &spawn_opts);
  close(sfd);
  pty->proc.data = pty;
  if (err < 0) {
    termina_pty_deinit(pty);
    return TERMINA_PTY_INIT_CLOSING;
  }

  return TERMINA_PTY_INIT_OK;

err_close:
  close(mfd);
  close(sfd);
  return TERMINA_PTY_INIT_FAILED;
}
