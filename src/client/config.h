#pragma once

#include "keycode.h"
#include <stdbool.h>
#include <uv.h>

/**
 * @brief Holds configs for the client side
 *
 * @details holds keymaps and prefix key
 */
typedef struct client_config client_config;

/**
 * load a client_config from the home directory.
 *
 * @return a loaded client config
 */
client_config *client_config_load(void);

/**
 * @brief close a client_config
 * @details Closes out anything held onto by a client_config
 *
 * @param[in] config the config to close
 */
void client_config_close(client_config *config);

/**
 * Gives the keycode that was configured
 *
 * @param[in] config a client_config
 * @return the keycode that represents the prefix
 */
keycode client_config_prefix(const client_config *config);

/**
 * @brief process keystrokes, take actions
 *
 * Looks through buf, leaving inert keystrokes and processing configured ones
 *
 * @param[in] config a client_config
 * @param[in,out] pending whether the prefix key was pressed last
 * @param[in,out] buf an iterator over keystrokes
 * @param[in,out] len length of the rest of the keystrokes
 * @return whether or not characters to the terminal
 */
bool client_config_process(const client_config *self, bool *pending,
                           const char **buf, size_t *len);
