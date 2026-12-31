#pragma once

#include <stddef.h>

/**
 * @brief the control key
 */
#define KEYCODE_CONTROL (1u << 0)

/**
 * @brief the option/alt key
 */
#define KEYCODE_OPTION (1u << 1)

/**
 * @brief represents a keystroke from the keyboard
 */
typedef struct {
  /**
   * @brief the ascii character of the key that was pressed
   */
  unsigned char ascii;

  /**
   * @brief Modifiers that were held down on key press
   */
  unsigned char modifiers;
} keycode;

/**
 * @brief parse a textual representation of a keycode
 *
 * @param[in] value string value representing a keycode
 * @param[out] result the resulting keycode if successful
 *
 * @return 0 on success, -1 otherwise
 */
int parse_keycode(const char *value, keycode *result);

/**
 * @brief parse a keycode from an input buffer
 *
 * @param[in,out] len the length of the rest of the buffer
 * @param[in,out] value an iterator over the input buffer
 * @param[out] result the resulting keycode if successful
 *
 * @return 0 on success, -1 otherwise
 */
int parse_keycode_input(size_t *len, const char **value, keycode *result);
