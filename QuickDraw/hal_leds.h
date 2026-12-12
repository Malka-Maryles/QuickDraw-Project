/*
 * hal_leds.h - the GO LED and the two winner LEDs.
 */
#ifndef HAL_LEDS_H
#define HAL_LEDS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    LED_GO = 0,
    LED_WIN_P1,
    LED_WIN_P2,
    LED_COUNT
} LedId;

void  hal_leds_init(void);
void  hal_leds_set(LedId led, bool on);
void  hal_leds_set_all(bool on);

/* The winner LED of a player (PLAYER_1 / PLAYER_2). */
LedId hal_leds_win_led(uint8_t player);

/* Turns a winner LED on by writing the port register directly (fastest path). */
void  hal_leds_win_on_fast(uint8_t player);

#ifdef __cplusplus
}
#endif

#endif /* HAL_LEDS_H */
