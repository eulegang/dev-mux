
#pragma once

typedef struct session session;

session *session_init(const char *path);
void session_deinit(session *);

void session_sendkeys(session *, const char *buf, u16 len);
const char *session_path(session *);
