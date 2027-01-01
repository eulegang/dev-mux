#pragma once

#include <limits.h>
#include <stdint.h>
#include <sys/types.h>
#include <uv.h>

// Wire messages can start at any byte offset in the ring.
typedef struct __attribute__((packed)) msg_tlv {
  uint16_t tag;
  uint16_t len;
  uint8_t bytes[];
} msg_tlv;

/************************************
 * Client Messages
 ************************************/

/// Joins a sessions
/// The content is the string of the working directory of the project we want to
/// join
#define TAG_SESSION_JOIN 0x90

/// Sends keys over to to the session
/// The content is the bytes of the input to be sent to the terminal
#define TAG_SESSION_SENDKEYS 0x91

/// Resize message
/// Resizes
#define TAG_SESSION_RESIZE 0x92

/************************************
 * Server Replies
 ************************************/

/// Ok Message (not currently used)
/// No Payload associated
#define TAG_SESSION_OK 0xA0

/// Render a Terminal screen
/// The payload is as follows
///
/// RenderHeader
///   *RenderLineHeader
#define TAG_SESSION_RENDER 0xA1

/// Error Message
/// The content is a string
#define TAG_SESSION_ERROR 0xAF

int session_socket_path(char *buffer, size_t capacity);

typedef struct buffer {
  uint16_t len;
  uint16_t cap;
  size_t last_msg; // Offset from head, or SIZE_MAX if not building a message.
  size_t head;
  size_t span; // Page-rounded size of each mapping, not the logical capacity.
  char *buffer;
} buffer;

// The ring holds at most cap bytes, including message headers.
buffer *buffer_init(uint16_t cap);
void buffer_deinit(buffer *);

#define RENDER_CURSOR_BLINK 0x1
#define RENDER_CURSOR_BLOCK 0x2
#define RENDER_CURSOR_UNDERLINE 0x4
#define RENDER_CURSOR_BAR 0x8
#define RENDER_CURSOR_RESET 0x16

typedef struct {
  u16 row;
  u16 col;
  u16 status;
} RenderCursor;

typedef struct {
  u16 screen;
  RenderCursor cursor;
} RenderHeader;

typedef struct {
  u16 line;
  u16 size;
  char buf[];
} RenderLineHeader;

typedef struct {
  u16 lines;
  u16 cols;
} Resize;

ssize_t buffer_size(buffer *);
ssize_t buffer_push_msg(buffer *, uint16_t tag);
ssize_t buffer_push_data(buffer *, const char *bytes, size_t len);
ssize_t buffer_push_raw(buffer *, const char *bytes, size_t len);
uv_buf_t buffer_uv(buffer *);
uv_buf_t msg_uv(msg_tlv *);

msg_tlv *buffer_message(buffer *);
void buffer_chomp(buffer *);
