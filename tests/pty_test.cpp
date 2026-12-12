#include <gtest/gtest.h>

extern "C" {
#include "server/pty.h"
}

namespace {

constexpr int kExitStatus = 23;

TEST(Pty, ReportsShellExitBeforeClosingHandles) {
  // Use the fixture that exits zsh even when the test is run outside CTest.
  ASSERT_EQ(uv_os_setenv("ZDOTDIR", PTY_TEST_ZDOTDIR), 0);

  int callbacks = 0;
  uv_loop_t loop;
  ASSERT_EQ(uv_loop_init(&loop), 0);

  auto on_exit = [](server_pty *exited, int64_t status, int signal) {
    auto *count = static_cast<int *>(*server_pty_data(exited));
    ASSERT_NE(count, nullptr);
    ++*count;
    EXPECT_EQ(status, kExitStatus);
    EXPECT_EQ(signal, 0);
    EXPECT_FALSE(uv_is_closing(
        reinterpret_cast<uv_handle_t *>(server_pty_stream(exited))));
  };
  server_pty *pty = server_pty_fork(&loop, nullptr, on_exit);
  ASSERT_NE(pty, nullptr);
  EXPECT_EQ(server_pty_stream(pty)->loop, &loop);
  *server_pty_data(pty) = &callbacks;

  EXPECT_EQ(uv_run(&loop, UV_RUN_DEFAULT), 0);
  EXPECT_EQ(callbacks, 1);
  // A successful close proves the PTY left no handles registered on the loop.
  EXPECT_EQ(uv_loop_close(&loop), 0);
}

} // namespace
