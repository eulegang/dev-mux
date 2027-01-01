#include "protocol.h"

#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <unistd.h>
#include <uv.h>

int session_socket_path(char *buffer, size_t capacity) {
  const char *runtime = getenv("XDG_RUNTIME_DIR");
  const char *home = getenv("HOME");
  int length;
  if (runtime != NULL && *runtime != '\0') {
    length = snprintf(buffer, capacity, "%s/dev-mux-%lu.sock", runtime,
                      (unsigned long)getuid());
  } else if (home != NULL && *home != '\0') {
    length = snprintf(buffer, capacity, "%s/.dev-mux.sock", home);
  } else {
    return -1;
  }
  return length >= 0 && (size_t)length < capacity ? 0 : -1;
}

static int ring_backing_open(void) {
  static atomic_uint next_id;
  char name[32];
  int fd;
  do {
    unsigned id = atomic_fetch_add_explicit(&next_id, 1, memory_order_relaxed);
    snprintf(name, sizeof(name), "/dev-mux-%x-%x", (unsigned)getpid(), id);
    fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
  } while (fd == -1 && errno == EEXIST);
  if (fd != -1 && shm_unlink(name) == -1) {
    close(fd);
    return -1;
  }
  return fd;
}

static char *ring_map(size_t span) {
  int fd = ring_backing_open();
  if (fd == -1)
    return MAP_FAILED;

  char *base = MAP_FAILED;
  if (ftruncate(fd, (off_t)span) == 0) {
    // Reserve both ranges before replacing them with views of the same pages.
    base = mmap(NULL, 2 * span, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base != MAP_FAILED &&
        (mmap(base, span, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd,
              0) == MAP_FAILED ||
         mmap(base + span, span, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED,
              fd, 0) == MAP_FAILED)) {
      munmap(base, 2 * span);
      base = MAP_FAILED;
    }
  }
  close(fd);
  return base;
}

buffer *buffer_init(uint16_t cap) {
  long page_size = sysconf(_SC_PAGESIZE);
  if (cap == 0 || page_size <= 0)
    return NULL;

  size_t page = (size_t)page_size;
  size_t span = ((cap - 1u) / page + 1u) * page;
  buffer *self = malloc(sizeof(*self));
  if (!self)
    return NULL;

  char *base = ring_map(span);
  if (base == MAP_FAILED) {
    free(self);
    return NULL;
  }

  *self =
      (buffer){.cap = cap, .last_msg = SIZE_MAX, .span = span, .buffer = base};
  return self;
}

void buffer_deinit(buffer *self) {
  if (self) {
    munmap(self->buffer, 2 * self->span);
    free(self);
  }
}

static char *buffer_head(buffer *self) { return self->buffer + self->head; }

msg_tlv *buffer_message(buffer *self) {
  if (self->len < sizeof(msg_tlv)) {
    return NULL;
  }

  msg_tlv *msg = (msg_tlv *)buffer_head(self);

  if (msg->len + sizeof(msg_tlv) > self->len) {
    return NULL;
  }

  return msg;
}

void buffer_chomp(buffer *self) {
  msg_tlv *msg = buffer_message(self);
  if (msg) {
    size_t len = msg->len + sizeof(msg_tlv);

    self->head = (self->head + len) % self->span;
    self->len -= len;

    if (self->last_msg != SIZE_MAX) {
      self->last_msg = self->last_msg < len ? SIZE_MAX : self->last_msg - len;
    }
  }
}

ssize_t buffer_push_msg(buffer *self, uint16_t tag) {
  if (self->len + sizeof(msg_tlv) > self->cap) {
    return -1;
  }

  self->last_msg = self->len;

  msg_tlv *msg = (msg_tlv *)(buffer_head(self) + self->len);

  msg->tag = tag;
  msg->len = 0;
  self->len += sizeof(msg_tlv);

  return 0;
}

ssize_t buffer_push_data(buffer *self, const char *bytes, size_t len) {
  if (self->last_msg == SIZE_MAX) {
    return -1;
  }

  if (len > (size_t)(self->cap - self->len)) {
    return -1;
  }

  msg_tlv *msg = (msg_tlv *)(buffer_head(self) + self->last_msg);

  memcpy(buffer_head(self) + self->len, bytes, len);
  self->len += len;
  msg->len += (uint16_t)len;

  return 0;
}

ssize_t buffer_push_raw(buffer *self, const char *bytes, size_t len) {
  if (len > (size_t)(self->cap - self->len)) {
    return -1;
  }

  memcpy(buffer_head(self) + self->len, bytes, len);
  self->len += len;
  if (len != 0)
    self->last_msg = SIZE_MAX;

  return 0;
}

uv_buf_t buffer_uv(buffer *self) {
  return uv_buf_init(buffer_head(self), self->len);
}

uv_buf_t msg_uv(msg_tlv *msg) {
  return uv_buf_init((void *)msg, sizeof(msg_tlv) + msg->len);
}

ssize_t buffer_size(buffer *self) { return self->len; }
