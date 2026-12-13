#include <gtest/gtest.h>

#include <csignal>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

extern "C" {
#include "termina/pty.h"
}

namespace {

struct WindowSize {
  u16 cols;
  u16 rows;
};

struct ShellCommand {
  std::string input;
  std::optional<WindowSize> resize = std::nullopt;
};

class ShellExchange {
public:
  explicit ShellExchange(std::initializer_list<ShellCommand> commands)
      : commands_(commands), writes_(commands_.size()) {}

  void Run(const char *cwd, int expected_exit, int kill_signal = 0) {
    ASSERT_EQ(uv_os_setenv("ZDOTDIR", PTY_TEST_ZDOTDIR), 0);
    uv_loop_t loop;
    ASSERT_EQ(uv_loop_init(&loop), 0);

    termina_pty_options options = {
        .loop = &loop,
        .cwd = cwd,
        .on_exit = OnExit,
    };

    pty_ = termina_pty_fork(options);
    ASSERT_NE(pty_, nullptr);
    EXPECT_EQ(termina_pty_stream(pty_)->loop, &loop);
    *termina_pty_data(pty_) = this;

    uv_timer_t timeout;
    ASSERT_EQ(uv_timer_init(&loop, &timeout), 0);
    timeout.data = this;
    ASSERT_EQ(uv_timer_start(&timeout, OnTimeout, 3000, 0), 0);
    uv_unref(reinterpret_cast<uv_handle_t *>(&timeout));

    EXPECT_EQ(uv_read_start(termina_pty_stream(pty_), Allocate, Read), 0);
    if (kill_signal != 0) {
      EXPECT_EQ(termina_pty_kill(pty_, kill_signal), 0);
    }
    EXPECT_EQ(uv_run(&loop, UV_RUN_DEFAULT), 0);
    EXPECT_EQ(callbacks_, 1);
    EXPECT_EQ(exit_status_, expected_exit) << output_;
    EXPECT_EQ(term_signal_, kill_signal);
    uv_close(reinterpret_cast<uv_handle_t *>(&timeout), nullptr);
    EXPECT_EQ(uv_run(&loop, UV_RUN_DEFAULT), 0);
    EXPECT_EQ(uv_loop_close(&loop), 0);
  }

  const std::string &Output() const { return output_; }

private:
  static constexpr char kPrompt[] = "pty-test> ";

  static ShellExchange &FromPty(termina_pty *pty) {
    return *static_cast<ShellExchange *>(*termina_pty_data(pty));
  }

  static void OnExit(termina_pty *pty, int64_t status, int signal) {
    auto &shell = FromPty(pty);
    ++shell.callbacks_;
    shell.exit_status_ = status;
    shell.term_signal_ = signal;
    EXPECT_EQ(shell.next_command_, shell.commands_.size()) << shell.output_;
    auto *stream = reinterpret_cast<uv_handle_t *>(termina_pty_stream(pty));
    EXPECT_FALSE(uv_is_closing(stream));
    shell.pty_ = nullptr;
  }

  static void OnTimeout(uv_timer_t *timer) {
    auto &shell = *static_cast<ShellExchange *>(timer->data);
    ADD_FAILURE() << "Shell exchange timed out. PTY output: " << shell.output_;
    if (shell.pty_) {
      EXPECT_EQ(termina_pty_kill(shell.pty_, SIGKILL), 0);
    }
  }

  static void Allocate(uv_handle_t *handle, size_t, uv_buf_t *buf) {
    auto &shell = FromPty(static_cast<termina_pty *>(handle->data));
    *buf = uv_buf_init(shell.read_buffer_, sizeof(shell.read_buffer_));
  }

  static void Read(uv_stream_t *stream, ssize_t nread, const uv_buf_t *buf) {
    auto &shell = FromPty(static_cast<termina_pty *>(stream->data));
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
    if (command.resize) {
      auto [cols, rows] = *command.resize;
      EXPECT_EQ(termina_pty_resize(shell.pty_, cols, rows), 0)
          << "resize to " << cols << " columns and " << rows << " rows";
    }
    uv_buf_t input = uv_buf_init(command.input.data(), command.input.size());
    auto on_write = [](uv_write_t *, int result) {
      EXPECT_EQ(result, 0) << uv_strerror(result);
    };
    int status = uv_write(&shell.writes_[index], stream, &input, 1, on_write);
    EXPECT_EQ(status, 0) << uv_strerror(status);
  }

  std::vector<ShellCommand> commands_;
  std::vector<uv_write_t> writes_;
  termina_pty *pty_ = nullptr;
  std::string output_;
  size_t prompt_offset_ = 0;
  size_t next_command_ = 0;
  int callbacks_ = 0;
  int64_t exit_status_ = -1;
  int term_signal_ = -1;
  char read_buffer_[4096];
};

TEST(Pty, ReportsShellExitBeforeClosingHandles) {
  ShellExchange shell({{"[[ -t 0 && -t 1 && -t 2 ]] || exit 1; exit 23\n"}});
  shell.Run(".", 23);
}

TEST(Pty, RejectsMissingWorkingDirectory) {
  uv_loop_t loop;
  ASSERT_EQ(uv_loop_init(&loop), 0);
  EXPECT_EQ(termina_pty_fork({&loop, nullptr, nullptr}), nullptr);
  EXPECT_EQ(uv_loop_close(&loop), 0);
}

TEST(Pty, ClosesHandlesAfterSpawnFailure) {
  uv_loop_t loop;
  ASSERT_EQ(uv_loop_init(&loop), 0);
  termina_pty_options options = {
      .loop = &loop, .cwd = "/dev/null/not-a-directory", .on_exit = nullptr};

  // A path below /dev/null cannot be a working directory.
  EXPECT_EQ(termina_pty_fork(options), nullptr);
  EXPECT_EQ(uv_run(&loop, UV_RUN_DEFAULT), 0);
  EXPECT_EQ(uv_loop_close(&loop), 0);
}

TEST(Pty, ReportsKillSignalBeforeClosingHandles) {
  ShellExchange shell({});
  shell.Run(".", 0, SIGKILL);
}

TEST(Pty, RunsCdAndPwdThenExits) {
  ShellExchange shell({{"cd /etc && pwd\n"}, {"exit 0\n"}});
  ASSERT_NO_FATAL_FAILURE(shell.Run("/", 0));
  const auto &output = shell.Output();
  EXPECT_TRUE(output.find("\n/etc\r\n") != std::string::npos ||
              output.find("pty-test> /etc\r\n") != std::string::npos)
      << output;
}

TEST(Pty, ReportsDefaultWindowSize) {
  // stty reports rows before columns.
  const auto expected =
      std::to_string(DEFAULT_LINES) + " " + std::to_string(DEFAULT_COLS);
  ShellExchange shell(
      {{"[[ $(stty size) == '" + expected + "' ]] || exit 1\n"}, {"exit 0\n"}});
  shell.Run(".", 0);
}

TEST(Pty, ReportsWindowSizeAfterGrowingAndShrinking) {
  ShellExchange shell(
      {{"[[ $(stty size) == '90 240' ]] || exit 1\n", WindowSize{240, 90}},
       {"[[ $(stty size) == '24 80' ]] || exit 1\n", WindowSize{80, 24}},
       {"exit 0\n"}});
  shell.Run(".", 0);
}

} // namespace
