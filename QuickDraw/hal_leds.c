/*
 * hal_leds.c - LED output.
 *
 * HAL <-> register example:
 *   On the Uno, digital pin 5 is bit 5 of port D (PD5).
 *   digitalWrite(5, HIGH) looks up the port and the bit of pin 5 in tables,
 *   disables interrupts, and does  PORTD |= (1 << PD5).
 *   hal_leds_win_on_fast() writes that same bit directly: the compiler turns
 *   it into one instruction (sbi), which is also atomic.
 */
#include <Arduino.h>
#include "config.h"
#include "hal_leds.h"

#if (PIN_LED_WIN_P1 != 5) || (PIN_LED_WIN_P2 != 6)
#error "hal_leds_win_on_fast() assumes the winner LEDs are on pins 5 (PD5) and 6 (PD6)"
#endif

static const uint8_t LED_PINS[LED_COUNT] = { PIN_LED_GO, PIN_LED_WIN_P1, PIN_LED_WIN_P2 };

void hal_leds_init(void)
{
    for (uint8_t i = 0; i < LED_COUNT; i++) {
        pinMode(LED_PINS[i], OUTPUT);
        digitalWrite(LED_PINS[i], LOW);
    }
}

void hal_leds_set(LedId led, bool on)
{
    digitalWrite(LED_PINS[led], on ? HIGH : LOW);
}

void hal_leds_set_all(bool on)
{
    for (uint8_t i = 0; i < LED_COUNT; i++) {
        hal_leds_set((LedId)i, on);
    }
}

LedId hal_leds_win_led(uint8_t player)
{
    return (player == PLAYER_1) ? LED_WIN_P1 : LED_WIN_P2;
}

void hal_leds_win_on_fast(uint8_t player)
{
    if (player == PLAYER_1) {
        PORTD |= (1 << PD5);
    } else {
        PORTD |= (1 << PD6);
    }
}
