#include <gtest/gtest.h>

#include <csignal>
#include <initializer_list>
#include <string>
#include <vector>

extern "C" {
#include "server/pty.h"
}

namespace {

class ShellExchange {
public:
  explicit ShellExchange(std::initializer_list<std::string> commands)
      : commands_(commands), writes_(commands_.size()) {}

  void Run(const char *cwd, int expected_exit) {
    ASSERT_EQ(uv_os_setenv("ZDOTDIR", PTY_TEST_ZDOTDIR), 0);
    uv_loop_t loop;
    ASSERT_EQ(uv_loop_init(&loop), 0);

    pty_ = server_pty_fork(&loop, cwd, OnExit);
    ASSERT_NE(pty_, nullptr);
    EXPECT_EQ(server_pty_stream(pty_)->loop, &loop);
    *server_pty_data(pty_) = this;

    uv_timer_t timeout;
    ASSERT_EQ(uv_timer_init(&loop, &timeout), 0);
    timeout.data = this;
    ASSERT_EQ(uv_timer_start(&timeout, OnTimeout, 3000, 0), 0);
    uv_unref(reinterpret_cast<uv_handle_t *>(&timeout));

    EXPECT_EQ(uv_read_start(server_pty_stream(pty_), Allocate, Read), 0);
    EXPECT_EQ(uv_run(&loop, UV_RUN_DEFAULT), 0);
    EXPECT_EQ(callbacks_, 1);
    EXPECT_EQ(exit_status_, expected_exit);
    EXPECT_EQ(term_signal_, 0);
    uv_close(reinterpret_cast<uv_handle_t *>(&timeout), nullptr);
    EXPECT_EQ(uv_run(&loop, UV_RUN_DEFAULT), 0);
    EXPECT_EQ(uv_loop_close(&loop), 0);
  }

  const std::string &Output() const { return output_; }

private:
  static constexpr char kPrompt[] = "pty-test> ";

  static ShellExchange &FromPty(server_pty *pty) {
    return *static_cast<ShellExchange *>(*server_pty_data(pty));
  }

  static void OnExit(server_pty *pty, int64_t status, int signal) {
    auto &shell = FromPty(pty);
    ++shell.callbacks_;
    shell.exit_status_ = status;
    shell.term_signal_ = signal;
    EXPECT_EQ(shell.next_command_, shell.commands_.size()) << shell.output_;
    auto *stream = reinterpret_cast<uv_handle_t *>(server_pty_stream(pty));
    EXPECT_FALSE(uv_is_closing(stream));
    shell.pty_ = nullptr;
  }

  static void OnTimeout(uv_timer_t *timer) {
    auto &shell = *static_cast<ShellExchange *>(timer->data);
    ADD_FAILURE() << "Shell exchange timed out. PTY output: " << shell.output_;
    if (shell.pty_) {
      EXPECT_EQ(server_pty_kill(shell.pty_, SIGKILL), 0);
    }
  }

  static void Allocate(uv_handle_t *handle, size_t, uv_buf_t *buf) {
    auto &shell = FromPty(static_cast<server_pty *>(handle->data));
    *buf = uv_buf_init(shell.read_buffer_, sizeof(shell.read_buffer_));
  }

  static void Read(uv_stream_t *stream, ssize_t nread, const uv_buf_t *buf) {
    auto &shell = FromPty(static_cast<server_pty *>(stream->data));
    if (nread <= 0 || shell.next_command_ == shell.commands_.size()) {
      return;
    }
    shell.output_.append(buf->base, static_cast<size_t>(nread));
    auto prompt = shell.output_.find(kPrompt, shell.prompt_offset_);
    if (prompt == std::string::npos) {
      return;
    }
    shell.prompt_offset_ = prompt + sizeof(kPrompt) - 1;

    // Wait for a prompt before each command, especially exit, which closes the
    // PTY before it can deliver any remaining output.
    auto index = shell.next_command_++;
    auto &command = shell.commands_[index];
    uv_buf_t input = uv_buf_init(command.data(), command.size());
    auto on_write = [](uv_write_t *, int result) {
      EXPECT_EQ(result, 0) << uv_strerror(result);
    };
    int status = uv_write(&shell.writes_[index], stream, &input, 1, on_write);
    EXPECT_EQ(status, 0) << uv_strerror(status);
  }

  std::vector<std::string> commands_;
  std::vector<uv_write_t> writes_;
  server_pty *pty_ = nullptr;
  std::string output_;
  size_t prompt_offset_ = 0;
  size_t next_command_ = 0;
  int callbacks_ = 0;
  int64_t exit_status_ = -1;
  int term_signal_ = -1;
  char read_buffer_[4096];
};

TEST(Pty, ReportsShellExitBeforeClosingHandles) {
  ShellExchange shell({"[[ -t 0 && -t 1 && -t 2 ]] || exit 1; exit 23\n"});
  shell.Run(nullptr, 23);
}

TEST(Pty, RunsCdAndPwdThenExits) {
  ShellExchange shell({"cd /etc && pwd\n", "exit 0\n"});
  ASSERT_NO_FATAL_FAILURE(shell.Run("/", 0));
  const auto &output = shell.Output();
  EXPECT_TRUE(output.find("\n/etc\r\n") != std::string::npos ||
              output.find("pty-test> /etc\r\n") != std::string::npos)
      << output;
}

} // namespace
