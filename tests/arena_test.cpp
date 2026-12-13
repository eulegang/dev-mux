#include <gtest/gtest.h>

#include <cerrno>
#include <limits>
#include <memory>
#include <string>
#include <unistd.h>

#include "dalloc/arena.h"

namespace {

using Arena = std::unique_ptr<arena_t, decltype(&arena_deinit)>;

TEST(ArenaTest, RejectsZeroPages) {
  Arena arena(arena_init(0), arena_deinit);
  EXPECT_EQ(errno, EINVAL);
  EXPECT_EQ(arena, nullptr);
}

TEST(ArenaTest, AppendsAndZeroFillsWithoutOverwritingExistingData) {
  Arena arena(arena_init(1), arena_deinit);
  ASSERT_NE(arena, nullptr);
  const auto empty = arena_buf(arena.get());
  EXPECT_EQ(empty.len, 0u);
  EXPECT_EQ(arena_end(arena.get()), empty.base);

  const u8 first[] = {'a', 'b'};
  const u8 second[] = {'c'};
  ASSERT_EQ(arena_push(arena.get(), first, sizeof(first)), sizeof(first));
  ASSERT_EQ(arena_push(arena.get(), second, sizeof(second)), sizeof(second));
  // Dirty the unused bytes so a fresh zeroed mapping can't hide a no-op fill.
  auto *end = static_cast<char *>(arena_end(arena.get()));
  end[0] = end[1] = 'x';
  ASSERT_EQ(arena_fill(arena.get(), 2), 2u);

  const auto buf = arena_buf(arena.get());
  ASSERT_EQ(buf.len, 5u);
  EXPECT_EQ(std::string(buf.base, buf.len), std::string("abc\0\0", 5));
  EXPECT_EQ(arena_end(arena.get()), buf.base + buf.len);
}

TEST(ArenaTest, PushAndFillStopAtCapacityAndClearAllowsReuse) {
  const long page_size = sysconf(_SC_PAGESIZE);
  ASSERT_GT(page_size, 2);
  const size_t capacity = static_cast<size_t>(page_size);
  Arena arena(arena_init(1), arena_deinit);
  ASSERT_NE(arena, nullptr);
  const auto base = arena_buf(arena.get()).base;
  const std::string data(capacity + 1, 'x');
  const auto *bytes = reinterpret_cast<const u8 *>(data.data());

  ASSERT_EQ(arena_push(arena.get(), bytes, data.size()), capacity);
  EXPECT_EQ(arena_push(arena.get(), bytes, 1), 0u);
  EXPECT_EQ(arena_fill(arena.get(), 1), 0u);
  ASSERT_EQ(arena_buf(arena.get()).len, capacity);
  EXPECT_EQ(std::string(base, capacity), data.substr(0, capacity));

  arena_clear(arena.get());
  EXPECT_EQ(arena_buf(arena.get()).base, base);
  EXPECT_EQ(arena_buf(arena.get()).len, 0u);
  EXPECT_EQ(arena_end(arena.get()), base);
  ASSERT_EQ(arena_push(arena.get(), bytes, 1), 1u);
  ASSERT_EQ(arena_fill(arena.get(), std::numeric_limits<size_t>::max()),
            capacity - 1);
  ASSERT_EQ(arena_buf(arena.get()).len, capacity);
  EXPECT_EQ(base[0], 'x');
  EXPECT_EQ(std::string(base + 1, capacity - 1),
            std::string(capacity - 1, '\0'));
  EXPECT_EQ(arena_end(arena.get()), base + capacity);
}

TEST(ArenaTest, PushStruct) {
  struct Header {
    u8 size;
    u8 cap;
  };

  Arena arena(arena_init(1), arena_deinit);

  Header *header = (Header *)arena_end(arena.get());
  arena_fill(arena.get(), sizeof(Header));
  arena_push(arena.get(), (const u8 *)"hello", 5);
  header->size = 5;
  header->cap = 5;

  EXPECT_EQ(arena_size(arena.get()), sizeof(Header) + 5);

  uv_buf_t buf = arena_buf(arena.get());

  EXPECT_EQ(buf.len, sizeof(Header) + 5);
  EXPECT_STRCASEEQ(buf.base, "\x05"
                             "\x05"
                             "hello");
}

} // namespace
