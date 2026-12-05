#pragma once

#include <stddef.h>
typedef struct server_conn server_conn;

int server_runtime_start(char *path);

int server_conn_write(server_conn *self, u16 tag, const char *buf, size_t len);
