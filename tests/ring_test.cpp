#include <gtest/gtest.h>

#include <cerrno>
#include <limits>
#include <string>
#include <string_view>
#include <unistd.h>

#include "dalloc/ring.h"

class RingTest : public testing::Test {
protected:
  void TearDown() override { ring_deinit(ring); }

  ring_t *ring = nullptr;
};

TEST_F(RingTest, PartialTransfersPreserveUnreadBytes) {
  ring = ring_init(1);
  ASSERT_NE(ring, nullptr);
  const size_t capacity = ring_space(ring);
  ASSERT_GT(capacity, 0u);
  std::string input(capacity + 1, 'a');
  input.back() = 'b';

  EXPECT_EQ(ring_size(ring), 0u);
  EXPECT_EQ(ring_read(ring, nullptr, 1), 0u);
  EXPECT_EQ(ring_write(ring, nullptr, 0), 0u);
  EXPECT_EQ(ring_write(ring, input.data(), input.size()), capacity);
  EXPECT_EQ(ring_size(ring), capacity);
  EXPECT_EQ(ring_space(ring), 0u);
  EXPECT_EQ(ring_write(ring, "x", 1), 0u);

  std::string out(capacity + 1, '!');
  ASSERT_EQ(ring_read(ring, out.data(), out.size()), capacity);
  EXPECT_EQ(out, std::string(capacity, 'a') + '!');
  EXPECT_EQ(ring_size(ring), 0u);
  EXPECT_EQ(ring_space(ring), capacity);
}

TEST_F(RingTest, ReadsAndWritesAcrossTheEnd) {
  ring = ring_init(2);
  ASSERT_NE(ring, nullptr);
  const size_t capacity = ring_space(ring);
  ASSERT_GE(capacity, 2u);
  std::string prefix(capacity - 2, 'a');
  ASSERT_EQ(ring_write(ring, prefix.data(), prefix.size()), prefix.size());
  ASSERT_EQ(ring_read(ring, prefix.data(), prefix.size()), prefix.size());

  char out[5];
  ASSERT_EQ(ring_write(ring, "abcd", 4), 4u);
  ASSERT_EQ(ring_write(ring, "e", 1), 1u);
  ASSERT_EQ(ring_read(ring, out, 3), 3u);
  ASSERT_EQ(ring_read(ring, out + 3, 2), 2u);
  EXPECT_EQ(std::string_view(out, sizeof(out)), "abcde");

  ASSERT_EQ(ring_write(ring, "ij", 2), 2u);
  ASSERT_EQ(ring_read(ring, out, sizeof(out)), 2u);
  EXPECT_EQ(std::string_view(out, 2), "ij");
}

TEST_F(RingTest, OverfillAcrossWrapPreservesUnreadBytes) {
  ring = ring_init(1);
  ASSERT_NE(ring, nullptr);
  const size_t capacity = ring_space(ring);
  ASSERT_GT(capacity, 3u);

  const std::string initial(capacity - 1, 'a');
  ASSERT_EQ(ring_write(ring, initial.data(), initial.size()), initial.size());
  char consumed[2];
  ASSERT_EQ(ring_read(ring, consumed, sizeof(consumed)), sizeof(consumed));
  ASSERT_EQ(ring_space(ring), 3u);

  EXPECT_EQ(ring_write(ring, "bcdef", 5), 3u);
  EXPECT_EQ(ring_size(ring), capacity);
  EXPECT_EQ(ring_space(ring), 0u);
  EXPECT_EQ(ring_write(ring, "x", 1), 0u);

  std::string out(capacity, '\0');
  ASSERT_EQ(ring_read(ring, out.data(), out.size()), capacity);
  EXPECT_EQ(out, std::string(capacity - 3, 'a') + "bcd");
  EXPECT_EQ(ring_space(ring), capacity);
}

TEST_F(RingTest, RepeatedlyFillsAndDrainsAcrossWrap) {
  ring = ring_init(1);
  ASSERT_NE(ring, nullptr);
  const size_t capacity = ring_space(ring);
  ASSERT_GT(capacity, 1u);

  // Move the head off the start so each full transfer wraps.
  char byte;
  ASSERT_EQ(ring_write(ring, "x", 1), 1u);
  ASSERT_EQ(ring_read(ring, &byte, 1), 1u);

  std::string input(capacity, '\0');
  std::string output(capacity, '\0');
  for (size_t cycle = 0; cycle < 12; ++cycle) {
    SCOPED_TRACE(cycle);
    for (size_t i = 0; i < capacity; ++i) {
      input[i] = static_cast<char>('a' + (i + cycle) % 26);
    }

    ASSERT_EQ(ring_write(ring, input.data(), input.size()), capacity);
    EXPECT_EQ(ring_size(ring), capacity);
    EXPECT_EQ(ring_space(ring), 0u);

    ASSERT_EQ(ring_read(ring, output.data(), output.size()), capacity);
    EXPECT_EQ(output, input);
    EXPECT_EQ(ring_size(ring), 0u);
    EXPECT_EQ(ring_space(ring), capacity);
  }
}

TEST_F(RingTest, CapacityMatchesPageCount) {
  const long page_size = sysconf(_SC_PAGESIZE);
  ASSERT_GT(page_size, 0);
  ring = ring_init(3);
  ASSERT_NE(ring, nullptr);
  EXPECT_EQ(ring_space(ring), 3 * static_cast<size_t>(page_size));

  ring_deinit(ring);
  ring = ring_init(1);
  ASSERT_NE(ring, nullptr);
  EXPECT_EQ(ring_space(ring), static_cast<size_t>(page_size));
}

TEST_F(RingTest, RejectsInvalidPageCounts) {
  ring = ring_init(0);
  const int zero_error = errno;
  ASSERT_EQ(ring, nullptr);
  EXPECT_EQ(zero_error, EINVAL);

  ring = ring_init(std::numeric_limits<size_t>::max());
  const int overflow_error = errno;
  EXPECT_EQ(ring, nullptr);
  EXPECT_EQ(overflow_error, EOVERFLOW);
}
