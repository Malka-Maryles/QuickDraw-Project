/*
 * hal_display.h - 16x2 LCD over I2C.
 *
 * The game writes text into a buffer with hal_display_set_line().
 * hal_display_refresh() sends to the LCD only the characters that changed.
 */
#ifndef HAL_DISPLAY_H
#define HAL_DISPLAY_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void hal_display_init(void);

/* Sets the text of a row (cut or padded with spaces to the row width). */
void hal_display_set_line(uint8_t row, const char *text);

/* Writes the changed characters to the LCD (I2C traffic happens only here). */
void hal_display_refresh(void);

void hal_display_backlight(bool on);

#ifdef __cplusplus
}
#endif

#endif /* HAL_DISPLAY_H */
