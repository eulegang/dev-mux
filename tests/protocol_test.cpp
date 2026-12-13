#include <gtest/gtest.h>

extern "C" {
#include "protocol/protocol.h"
}

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <unistd.h>

namespace {

using Buffer = std::unique_ptr<buffer, decltype(&buffer_deinit)>;

// Restore process-wide variables even when an ASSERT_* exits a test early.
class ScopedEnv {
 public:
  explicit ScopedEnv(const char *name) : name_(name) {
    const char *value = getenv(name);
    if (value) {
      had_value_ = true;
      value_ = value;
    }
  }

  ~ScopedEnv() {
    if (had_value_) setenv(name_, value_.c_str(), 1);
    else unsetenv(name_);
  }

 private:
  const char *name_;
  bool had_value_ = false;
  std::string value_;
};

TEST(ProtocolBuffer, CompleteMessage) {
  Buffer buf(buffer_init(32), buffer_deinit);
  ASSERT_NE(buf, nullptr);
  ASSERT_EQ(buffer_push_msg(buf.get(), TAG_SESSION_JOIN), 0);
  const char payload[] = "repo\0";
  ASSERT_EQ(buffer_push_data(buf.get(), payload, sizeof(payload)), 0);

  msg_tlv *msg = buffer_message(buf.get());
  ASSERT_NE(msg, nullptr);
  EXPECT_EQ(msg->tag, TAG_SESSION_JOIN);
  EXPECT_EQ(msg->len, sizeof(payload));
  EXPECT_EQ(memcmp(msg->bytes, payload, sizeof(payload)), 0);
  EXPECT_EQ(buffer_uv(buf.get()).len, sizeof(msg_tlv) + sizeof(payload));

  buffer_chomp(buf.get());
  EXPECT_EQ(buf->len, 0u);
  EXPECT_EQ(buffer_message(buf.get()), nullptr);
  EXPECT_EQ(buffer_push_data(buf.get(), payload, 1), -1);
}

TEST(ProtocolBuffer, PartialRead) {
  Buffer buf(buffer_init(32), buffer_deinit);
  ASSERT_NE(buf, nullptr);
  const msg_tlv header = {TAG_SESSION_JOIN, 3};
  ASSERT_EQ(buffer_push_raw(buf.get(), (const char *)&header, sizeof(header)), 0);
  EXPECT_EQ(buffer_message(buf.get()), nullptr);
  ASSERT_EQ(buffer_push_raw(buf.get(), "ab", 2), 0);
  EXPECT_EQ(buffer_message(buf.get()), nullptr);
  ASSERT_EQ(buffer_push_raw(buf.get(), "c", 1), 0);
  ASSERT_NE(buffer_message(buf.get()), nullptr);
  EXPECT_EQ(buffer_message(buf.get())->len, 3u);
}

TEST(ProtocolBuffer, ChompFollowing) {
  Buffer buf(buffer_init(32), buffer_deinit);
  ASSERT_NE(buf, nullptr);
  ASSERT_EQ(buffer_push_msg(buf.get(), TAG_SESSION_JOIN), 0);
  ASSERT_EQ(buffer_push_data(buf.get(), "a\0", 2), 0);
  ASSERT_EQ(buffer_push_msg(buf.get(), TAG_SESSION_ERROR), 0);
  ASSERT_EQ(buffer_push_data(buf.get(), "bc\0", 3), 0);

  buffer_chomp(buf.get());
  msg_tlv *msg = buffer_message(buf.get());
  ASSERT_NE(msg, nullptr);
  EXPECT_EQ(msg->tag, TAG_SESSION_ERROR);
  EXPECT_EQ(msg->len, 3u);
  EXPECT_EQ(memcmp(msg->bytes, "bc\0", 3), 0);
  buffer_chomp(buf.get());
  EXPECT_EQ(buf->len, 0u);
}

TEST(ProtocolBuffer, ContiguousAcrossPageWrap) {
  char filler[4096] = {};
  Buffer buf(buffer_init(sizeof(filler)), buffer_deinit);
  ASSERT_NE(buf, nullptr);
  char *base = buffer_uv(buf.get()).base;

  // Move the head to the last byte of the first mapping without filling it.
  for (size_t remaining = buf->span - 1; remaining != 0;) {
    size_t frame_size = remaining <= sizeof(filler)
                            ? remaining
                            : std::min(sizeof(filler), remaining - sizeof(msg_tlv));
    ASSERT_EQ(buffer_push_msg(buf.get(), TAG_SESSION_JOIN), 0);
    ASSERT_EQ(buffer_push_data(buf.get(), filler, frame_size - sizeof(msg_tlv)), 0);
    buffer_chomp(buf.get());
    remaining -= frame_size;
  }

  // Both the header and payload must be readable as one contiguous frame.
  ASSERT_EQ(buffer_push_msg(buf.get(), TAG_SESSION_JOIN), 0);
  ASSERT_EQ(buffer_push_data(buf.get(), "abc", 3), 0);
  ASSERT_EQ(buffer_push_msg(buf.get(), TAG_SESSION_SENDKEYS), 0);
  ASSERT_EQ(buffer_push_data(buf.get(), "xy", 2), 0);
  uv_buf_t view = buffer_uv(buf.get());
  ASSERT_EQ(view.base, base + buf->span - 1);
  EXPECT_EQ(view.len, 2 * sizeof(msg_tlv) + 5);
  const msg_tlv *msg = buffer_message(buf.get());
  ASSERT_NE(msg, nullptr);
  // Pass packed fields by value: EXPECT_EQ would bind unaligned references.
  EXPECT_EQ(static_cast<unsigned>(msg->tag), TAG_SESSION_JOIN);
  EXPECT_EQ(static_cast<unsigned>(msg->len), 3u);
  EXPECT_EQ(memcmp(msg->bytes, "abc", 3), 0);

  // Chomping only moves the head; the next frame is already in the first alias.
  buffer_chomp(buf.get());
  EXPECT_EQ(buffer_uv(buf.get()).base, base + sizeof(msg_tlv) + 2);
  ASSERT_EQ(buffer_push_data(buf.get(), "z", 1), 0);
  msg = buffer_message(buf.get());
  ASSERT_NE(msg, nullptr);
  EXPECT_EQ(static_cast<unsigned>(msg->tag), TAG_SESSION_SENDKEYS);
  EXPECT_EQ(static_cast<unsigned>(msg->len), 3u);
  EXPECT_EQ(memcmp(msg->bytes, "xyz", 3), 0);
  buffer_chomp(buf.get());
  EXPECT_EQ(buffer_message(buf.get()), nullptr);
}

TEST(ProtocolBuffer, CapacityFailures) {
  Buffer buf(buffer_init(sizeof(msg_tlv) + 2), buffer_deinit);
  ASSERT_NE(buf, nullptr);
  EXPECT_EQ(buffer_push_data(buf.get(), "x", 1), -1);
  ASSERT_EQ(buffer_push_msg(buf.get(), TAG_SESSION_JOIN), 0);
  ASSERT_EQ(buffer_push_data(buf.get(), "ab", 2), 0);
  EXPECT_EQ(buffer_push_data(buf.get(), "c", 1), -1);
  EXPECT_EQ(buffer_push_msg(buf.get(), TAG_SESSION_ERROR), -1);
  EXPECT_EQ(buffer_push_raw(buf.get(), "c", 1), -1);
  ASSERT_NE(buffer_message(buf.get()), nullptr);
  EXPECT_EQ(buffer_message(buf.get())->len, 2u);
  EXPECT_EQ(buf->len, sizeof(msg_tlv) + 2);
  buffer_chomp(buf.get());
  const msg_tlv header = {TAG_SESSION_JOIN, 2};
  ASSERT_EQ(buffer_push_raw(buf.get(), reinterpret_cast<const char *>(&header), sizeof(header)), 0);
  ASSERT_EQ(buffer_push_raw(buf.get(), "ab", 2), 0);
  ASSERT_NE(buffer_message(buf.get()), nullptr);
  EXPECT_EQ(buffer_push_raw(buf.get(), "c", 1), -1);
}

TEST(ProtocolSocket, RuntimeDirectory) {
  ScopedEnv runtime("XDG_RUNTIME_DIR"), home("HOME");
  ASSERT_EQ(setenv("XDG_RUNTIME_DIR", "/tmp/mux-runtime", 1), 0);
  ASSERT_EQ(setenv("HOME", "/tmp/mux-home", 1), 0);
  char path[128], expected[128];
  ASSERT_EQ(session_socket_path(path, sizeof(path)), 0);
  snprintf(expected, sizeof(expected), "/tmp/mux-runtime/dev-mux-%u.sock", (unsigned)getuid());
  EXPECT_STREQ(path, expected);
  EXPECT_EQ(session_socket_path(path, 3), -1);
}

TEST(ProtocolSocket, HomeFallback) {
  ScopedEnv runtime("XDG_RUNTIME_DIR"), home("HOME");
  ASSERT_EQ(setenv("XDG_RUNTIME_DIR", "", 1), 0);
  ASSERT_EQ(setenv("HOME", "/tmp/mux-home", 1), 0);
  char path[128];
  ASSERT_EQ(session_socket_path(path, sizeof(path)), 0);
  EXPECT_STREQ(path, "/tmp/mux-home/.dev-mux.sock");
  ASSERT_EQ(unsetenv("HOME"), 0);
  EXPECT_EQ(session_socket_path(path, sizeof(path)), -1);
}

}  // namespace
