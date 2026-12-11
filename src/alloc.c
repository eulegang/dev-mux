#include "alloc.h"

#include <assert.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <syslog.h>

static u64 bitset[4] = {0, 0, 0, 0x8000'0000'0000'0000};
static atomic_flag alloc_lock = ATOMIC_FLAG_INIT;

// 255 4k buffers, 256 is a hole where we start mallocing
static char *slab_buffer = 0;

static inline void alloc_lock_acquire(void) {
  while (atomic_flag_test_and_set_explicit(&alloc_lock, memory_order_acquire)) {
  }
}

static inline void alloc_lock_release(void) {
  atomic_flag_clear_explicit(&alloc_lock, memory_order_release);
}

static u8 alloc_next_index() {
  u8 idx = 0;

  for (size_t i = 0; i < 4; i++) {
    u64 cur = ~bitset[i];
    if (cur != 0) {
      u64 off = (u64)__builtin_ctzll(cur);
      bitset[i] |= UINT64_C(1) << off;
      idx += off;

      return idx;
    }

    idx += 64;
  }

  return 255;
}

static void release_index(u8 idx) {
  size_t sel = idx >> 6;
  u64 flag = idx & 0x3F;

  bitset[sel] &= ~(UINT64_C(1) << flag);
}

static inline bool in_buffer(void *addr) {
  uintptr_t start = (uintptr_t)slab_buffer;
  uintptr_t ptr = (uintptr_t)addr;
  return slab_buffer && ptr >= start && ptr - start < 255 * 0x1000;
}

void slab_init() {
  slab_buffer = mmap(0, 0x1000 * 255, PROT_READ | PROT_WRITE,
                     MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);

  assert(slab_buffer != MAP_FAILED);
}

void slab_buf_alloc(uv_handle_t *handle, size_t suggested, uv_buf_t *buf) {
  (void)handle;

  void *addr = slab_malloc(suggested);

  if (in_buffer(addr)) {
    buf->base = addr;
    buf->len = 0x1000;
  } else {
    buf->base = addr;
    buf->len = suggested;
  }
}

void *slab_malloc(size_t size) {
  if (size > 0x1000) {
    syslog(LOG_DEBUG, "big buffer requested %lu", size);
    return malloc(size);
  }

  alloc_lock_acquire();
  u8 idx = alloc_next_index();
  alloc_lock_release();

  if (idx == 255) {
    return malloc(size);
  } else {
    return slab_buffer + (idx * 0x1000);
  }
}

void slab_buf_free(uv_buf_t *buf) { slab_free(buf->base); }

void slab_free(void *buf) {
  if (in_buffer(buf)) {
    u8 idx = (u8)((u64)((char *)buf - slab_buffer) / 0x1000);

    alloc_lock_acquire();
    release_index(idx);
    alloc_lock_release();
  } else {
    free(buf);
  }
}
