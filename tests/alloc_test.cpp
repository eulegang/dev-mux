#include <gtest/gtest.h>

#include <unordered_set>

extern "C" {
#include "dalloc/alloc.h"
}

namespace {

constexpr size_t kSlabSize = 4096;
constexpr size_t kSlabCount = 255;

class SlabTest : public testing::Test {
protected:
  static void SetUpTestSuite() { slab_init(); }

  void TearDown() override {
    for (void *ptr : live_) {
      slab_free(ptr);
    }
  }

  void *Allocate(size_t size) {
    void *ptr = slab_malloc(size);
    if (ptr) {
      live_.insert(ptr);
    }
    return ptr;
  }

  void Free(void *ptr) {
    live_.erase(ptr);
    slab_free(ptr);
  }

  uv_buf_t AllocateBuffer(size_t suggested) {
    uv_buf_t buf{};
    slab_buf_alloc(nullptr, suggested, &buf);
    if (buf.base) {
      live_.insert(buf.base);
    }
    return buf;
  }

  void FreeBuffer(uv_buf_t &buf) {
    live_.erase(buf.base);
    slab_buf_free(&buf);
  }

private:
  std::unordered_set<void *> live_;
};

TEST_F(SlabTest, ReusesFreedSlot) {
  auto *first = static_cast<char *>(Allocate(kSlabSize));
  ASSERT_NE(first, nullptr);
  auto *second = static_cast<char *>(Allocate(kSlabSize));
  ASSERT_NE(second, nullptr);
  ASSERT_NE(first, second);

  first[kSlabSize - 1] = 'a';
  second[kSlabSize - 1] = 'b';
  EXPECT_EQ(first[kSlabSize - 1], 'a');

  Free(first);
  EXPECT_EQ(Allocate(kSlabSize), first);
  EXPECT_EQ(second[kSlabSize - 1], 'b');
}

TEST_F(SlabTest, BufferCallbacksReportCapacityAndReleaseSlot) {
  auto small = AllocateBuffer(64);
  ASSERT_NE(small.base, nullptr);
  EXPECT_EQ(small.len, kSlabSize);
  char *slot = small.base;
  FreeBuffer(small);
  EXPECT_EQ(Allocate(kSlabSize), slot);

  auto large = AllocateBuffer(kSlabSize + 1);
  ASSERT_NE(large.base, nullptr);
  EXPECT_EQ(large.len, kSlabSize) << "slab module should ignore the suggestion";
  large.base[kSlabSize] = 'x';
  FreeBuffer(large);
}

TEST_F(SlabTest, FallsBackToHeapWhenAllSlotsAreInUse) {
  constexpr size_t kRequested = 64;
  std::unordered_set<char *> slots;
  char *last = nullptr;
  for (size_t i = 0; i < kSlabCount; ++i) {
    SCOPED_TRACE(i);
    auto buf = AllocateBuffer(kRequested);
    ASSERT_NE(buf.base, nullptr);
    ASSERT_EQ(buf.len, kSlabSize);
    ASSERT_TRUE(slots.insert(buf.base).second) << "Reused a live slot";
    last = buf.base;
  }

  auto overflow = AllocateBuffer(kRequested);
  ASSERT_NE(overflow.base, nullptr);
  EXPECT_EQ(overflow.len, 0x1000) << "slab module should ignore suggestion";
  EXPECT_EQ(slots.count(overflow.base), 0u);

  Free(last);
  auto reused = AllocateBuffer(kRequested);
  EXPECT_EQ(reused.base, last);
  EXPECT_EQ(reused.len, kSlabSize);
}

} // namespace
