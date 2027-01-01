#pragma once

#include "protocol/protocol.h"

/**
 * @brief initialize the render subsystem
 * @return 0 if successful, -1 otherwise
 */
s32 client_render_init(void);

/**
 * @brief process a render message from the server
 * @note the message must be a TAG_SESSION_RENDER message
 * @return 0 if successful, -1 otherwise
 */
s32 client_render_process(msg_tlv *msg);
