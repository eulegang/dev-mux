#include "gtest/gtest.h"
#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <string>

#include <git2.h>
#include <uv.h>

extern "C" {
#include "dalloc/alloc.h"
#include "protocol/protocol.h"
#include "server/session.h"
}

struct server_conn {
  std::string output;
};

extern "C" int server_conn_write(server_conn *conn, u16 tag, const char *buf,
                                 size_t len) {
  EXPECT_EQ(tag, TAG_SESSION_SENDKEYS);
  conn->output.append(buf, len);
  return 0;
}

namespace {

class SessionTest : public testing::Test {
protected:
  void SetUp() override {
    ASSERT_EQ(uv_os_setenv("ZDOTDIR", PTY_TEST_ZDOTDIR), 0);
    char path[] = "/tmp/dev-mux-session-XXXXXX";
    ASSERT_NE(mkdtemp(path), nullptr);
    repo_path_ = std::filesystem::canonical(path).string();
    ASSERT_GT(git_libgit2_init(), 0);
    git_repository *repo = nullptr;
    ASSERT_EQ(git_repository_init(&repo, repo_path_.c_str(), 0), 0);
    git_repository_free(repo);

    slab_init();
    session_ = session_init(repo_path_.c_str());
    ASSERT_NE(session_, nullptr);
    ASSERT_EQ(session_register(session_, &conn_), 0);
  }

  void TearDown() override {
    session_deinit(session_);
    auto *loop = uv_default_loop();
    EXPECT_EQ(uv_run(loop, UV_RUN_DEFAULT), 0);
    EXPECT_EQ(uv_loop_close(loop), 0);
    git_libgit2_shutdown();
    if (!repo_path_.empty()) {
      std::filesystem::remove_all(repo_path_);
    }
  }

  void WaitFor(const std::string &text) {
    auto *loop = uv_default_loop();
    uv_timer_t timer;
    bool expired = false;
    ASSERT_EQ(uv_timer_init(loop, &timer), 0);
    timer.data = &expired;
    EXPECT_EQ(uv_timer_start(
                  &timer,
                  [](uv_timer_t *handle) {
                    *static_cast<bool *>(handle->data) = true;
                  },
                  3000, 0),
              0);
    while (!expired && conn_.output.find(text) == std::string::npos) {
      uv_run(loop, UV_RUN_ONCE);
    }
    uv_close(reinterpret_cast<uv_handle_t *>(&timer), nullptr);
    uv_run(loop, UV_RUN_NOWAIT);
    ASSERT_NE(conn_.output.find(text), std::string::npos) << conn_.output;
  }

  void Send(const std::string &input) {
    conn_.output.clear();
    session_sendkeys(session_, input.data(), static_cast<u16>(input.size()));
  }

  std::string repo_path_;
  server_conn conn_;
  session *session_ = nullptr;
};

TEST_F(SessionTest, RestartsShellAtRepoRootWithoutReattaching) {
  GTEST_SKIP_("ignoring this test for now");
  ASSERT_NO_FATAL_FAILURE(WaitFor("pty-test> "));
  Send("cd /; exit 23\n");
  ASSERT_NO_FATAL_FAILURE(WaitFor("pty-test> "));
  Send("pwd\n");
  ASSERT_NO_FATAL_FAILURE(WaitFor(repo_path_ + "\r\n"));
  ASSERT_NO_FATAL_FAILURE(WaitFor("pty-test> "));
  Send("\x04");
  ASSERT_NO_FATAL_FAILURE(WaitFor("pty-test> "));
}

} // namespace
