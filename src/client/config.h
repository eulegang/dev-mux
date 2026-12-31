#pragma once

#include "keycode.h"
#include <stdbool.h>
#include <uv.h>

typedef struct client_config client_config;

/**
 * load a client_config from the home directory.
 *
 * @return a loaded client config
 */
client_config *client_config_load(void);

/**
 * Closes out anything held onto by a client_config
 */
void client_config_close(client_config *config);

/**
 * Gives the keycode that was configured
 */
keycode client_config_prefix(const client_config *config);

/**
 * Looks through buf, leaving inert keystrokes and processing configured ones
 */
bool client_config_process(const client_config *self, bool *pending,
                           const char **buf, size_t *len);
