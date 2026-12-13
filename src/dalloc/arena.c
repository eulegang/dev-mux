#include "arena.h"

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

struct arena {
  void *base;
  size_t len;
  size_t cap;
};

arena_t *arena_init(size_t page_count) {
  long page_size = sysconf(_SC_PAGESIZE);
  if (page_count == 0 || page_size <= 0) {
    errno = EINVAL;
    return NULL;
  }

  arena_t *arena = malloc(sizeof(struct arena));
  if (!arena) {
    return NULL;
  }

  size_t cap = (size_t)page_size * page_count;
  void *base =
      mmap(NULL, cap, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);

  if (base == MAP_FAILED) {
    free(arena);
    return NULL;
  }

  arena->base = base;
  arena->len = 0;
  arena->cap = cap;

  return arena;
}

void arena_deinit(arena_t *arena) {
  if (!arena) {
    return;
  }

  munmap(arena->base, arena->cap);
  free(arena);
}

void arena_clear(arena_t *arena) { arena->len = 0; }

size_t arena_push(arena_t *arena, const u8 *buf, size_t len) {
  size_t remaining = arena->cap - arena->len;
  size_t count = len < remaining ? len : remaining;

  if (count != 0) {
    memcpy(arena_end(arena), buf, count);
  }
  arena->len += count;

  return count;
}

size_t arena_fill(arena_t *arena, size_t len) {
  size_t remaining = arena->cap - arena->len;
  size_t count = len < remaining ? len : remaining;

  if (count != 0) {
    memset(arena_end(arena), 0, count);
  }
  arena->len += count;

  return count;
}

size_t arena_size(arena_t *arena) { return arena->len; }

void *arena_end(arena_t *arena) {
  return (void *)((char *)arena->base + arena->len);
}

uv_buf_t arena_buf(arena_t *arena) {
  uv_buf_t buf;
  buf.base = arena->base;
  buf.len = arena->len;
  return buf;
}
