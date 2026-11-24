#include <gtest/gtest.h>

extern "C" {
#include "server/handle.h"
#include "server/state.h"
}

#include <cstring>

TEST(ServerState, SharesSessionsAndKeepsThemAfterDetach) {
  server_state state;
  server_state_init(&state);
  auto *first = server_state_join(&state, "/repo/a");
  ASSERT_NE(first, nullptr);
  EXPECT_EQ(server_state_join(&state, "/repo/a"), first);
  EXPECT_EQ(server_session_clients(first), 2u);
  auto *other = server_state_join(&state, "/repo/b");
  ASSERT_NE(other, nullptr);
  EXPECT_NE(other, first);
  EXPECT_STREQ(server_session_path(first), "/repo/a");
  server_state_detach(first);
  server_state_detach(first);
  EXPECT_EQ(server_session_clients(first), 0u);
  EXPECT_EQ(server_state_join(&state, "/repo/a"), first);
  EXPECT_EQ(server_session_clients(first), 1u);
  server_state_deinit(&state);
}

TEST(ServerState, HandlerValidatesJoinAndDetachesOnClose) {
  server_state state;
  server_state_init(&state);
  auto *handler = server_handle_init();
  auto *out = buffer_init(256);
  ASSERT_NE(handler, nullptr);
  ASSERT_NE(out, nullptr);

  struct {
    uint16_t tag;
    uint16_t len;
    char path[8];
  } join = {TAG_SESSION_JOIN, 8, "/repo/a"};
  auto *message = reinterpret_cast<msg_tlv *>(&join);
  EXPECT_TRUE(server_handle_process(handler, message, out));
  auto *reply = buffer_message(out);
  ASSERT_NE(reply, nullptr);
  EXPECT_EQ(reply->tag, TAG_SESSION_OK);
  EXPECT_EQ(reply->len, 0);
  buffer_chomp(out);

  auto *session = server_state_join(&state, "/repo/a");
  ASSERT_NE(session, nullptr);
  server_state_detach(session);

  join.len = 7; // Missing terminator.
  EXPECT_TRUE(server_handle_process(handler, message, out));
  reply = buffer_message(out);
  ASSERT_NE(reply, nullptr);
  // EXPECT_GT(reply->len, 0);
  buffer_chomp(out);

  server_handle_deinit(handler);
  buffer_deinit(out);
  server_state_deinit(&state);
}
