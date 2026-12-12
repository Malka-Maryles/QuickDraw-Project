/*
 * hal_buttons.h - the two player buttons (pins 2 and 3, external interrupts).
 *
 * The ISR only stamps the press time and sets a bit in an event-flags byte.
 * The main loop collects the events with hal_buttons_take_events().
 */
#ifndef HAL_BUTTONS_H
#define HAL_BUTTONS_H

#include <stdbool.h>
#include <stdint.h>
#include "config.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Event-flags byte: bit n means "player n pressed". */
#define EVENT_PRESS_P1   (1u << PLAYER_1)
#define EVENT_PRESS_P2   (1u << PLAYER_2)
#define EVENT_PRESS_ANY  (EVENT_PRESS_P1 | EVENT_PRESS_P2)

typedef struct {
    uint8_t  flags;                   /* EVENT_PRESS_* bits */
    uint32_t press_us[NUM_PLAYERS];   /* micros() at the press, valid when its bit is set */
} ButtonEvents;

void     hal_buttons_init(void);

/* Call every loop: repairs the button state if an edge was missed. */
void     hal_buttons_poll(void);

/* Copies the pending events and clears them (atomic). */
void     hal_buttons_take_events(ButtonEvents *out);

bool     hal_buttons_is_pressed(uint8_t player);

/* How long the button has been held, in ms (0 when released). */
uint32_t hal_buttons_held_ms(uint8_t player);

/* Longest ISR run time seen so far, in microseconds. */
uint16_t hal_buttons_isr_max_us(void);

#ifdef __cplusplus
}
#endif

#endif /* HAL_BUTTONS_H */
