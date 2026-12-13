#include "ring.h"

#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

struct ring {
  unsigned char *storage;
  size_t capacity;
  size_t head;
  size_t size;
};

static size_t min_size(size_t a, size_t b) { return a < b ? a : b; }

static int open_backing(void) {
  static atomic_uint next_id;
  char name[32];
  int fd;
  do {
    unsigned id = atomic_fetch_add_explicit(&next_id, 1, memory_order_relaxed);
    snprintf(name, sizeof(name), "/dev-mux-ring-%x-%x", (unsigned)getpid(), id);
    fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
  } while (fd == -1 && errno == EEXIST);
  if (fd != -1 && shm_unlink(name) == -1) {
    int error = errno;
    close(fd);
    errno = error;
    return -1;
  }
  return fd;
}

static void *map_storage(size_t capacity, off_t length) {
  int fd = open_backing();
  if (fd == -1) {
    return MAP_FAILED;
  }

  void *base = MAP_FAILED;
  if (ftruncate(fd, length) == 0) {
    // Only replace addresses inside our reservation.
    base =
        mmap(NULL, 2 * capacity, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base != MAP_FAILED &&
        (mmap(base, capacity, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED,
              fd, 0) == MAP_FAILED ||
         mmap((unsigned char *)base + capacity, capacity,
              PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd,
              0) == MAP_FAILED)) {
      int error = errno;
      munmap(base, 2 * capacity);
      errno = error;
      base = MAP_FAILED;
    }
  }
  int error = errno;
  close(fd);
  errno = error;
  return base;
}

ring_t *ring_init(size_t page_count) {
  long page_size = sysconf(_SC_PAGESIZE);
  if (page_count == 0 || page_size <= 0) {
    errno = EINVAL;
    return NULL;
  }
  if (page_count > SIZE_MAX / 2 / (size_t)page_size) {
    errno = EOVERFLOW;
    return NULL;
  }

  size_t capacity = page_count * (size_t)page_size;
  off_t length = (off_t)capacity;
  if (length <= 0 || (uintmax_t)length != capacity) {
    errno = EOVERFLOW;
    return NULL;
  }

  ring_t *ring = malloc(sizeof(*ring));
  if (ring == NULL) {
    return NULL;
  }
  void *storage = map_storage(capacity, length);
  if (storage == MAP_FAILED) {
    int error = errno;
    free(ring);
    errno = error;
    return NULL;
  }
  *ring = (ring_t){.storage = storage, .capacity = capacity};
  return ring;
}

void ring_deinit(ring_t *ring) {
  if (ring != NULL) {
    munmap(ring->storage, 2 * ring->capacity);
    free(ring);
  }
}

size_t ring_size(const ring_t *ring) { return ring->size; }

size_t ring_space(const ring_t *ring) { return ring->capacity - ring->size; }

size_t ring_write(ring_t *ring, const void *src, size_t len) {
  size_t count = min_size(len, ring_space(ring));
  if (count == 0) {
    return 0;
  }

  memcpy(ring->storage + ring->head + ring->size, src, count);
  ring->size += count;
  return count;
}

size_t ring_read(ring_t *ring, void *dst, size_t len) {
  size_t count = min_size(len, ring_size(ring));
  if (count == 0) {
    return 0;
  }

  memcpy(dst, ring->storage + ring->head, count);
  ring->head += count;
  if (ring->head >= ring->capacity) {
    ring->head -= ring->capacity;
  }
  ring->size -= count;
  return count;
}

size_t ring_commit(ring_t *ring, size_t len) {
  size_t count = min_size(len, ring_size(ring));
  if (count == 0) {
    return 0;
  }

  ring->head += count;
  if (ring->head >= ring->capacity) {
    ring->head -= ring->capacity;
  }
  ring->size -= count;
  return count;
}

void *ring_write_end(ring_t *ring) {
  return ring->storage + ring->head + ring->size;
}

size_t ring_fill(ring_t *ring, size_t len) {
  size_t count = min_size(len, ring_space(ring));
  if (count == 0) {
    return 0;
  }

  void *dst = ring->storage + ring->head + ring->size;
  memset(dst, 0, count);
  ring->size += count;
  return len;
}

uv_buf_t ring_buf(ring_t *ring) {
  uv_buf_t buf;
  buf.base = (char *)(ring->storage + ring->head);
  buf.len = ring->size;
  return buf;
}
