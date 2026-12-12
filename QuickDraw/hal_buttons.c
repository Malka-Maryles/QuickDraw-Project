/*
 * hal_buttons.c - button interrupts, debouncing and shared-data protection.
 *
 * Debounce rule:
 *   Press  - in the ISR: the first edge that finds the pin LOW while the button
 *            counts as released is the press. Its timestamp is the real press
 *            time; every edge after it is ignored until the release.
 *   Release - in hal_buttons_poll(): only after the pin has read HIGH with no
 *            edge for DEBOUNCE_US. Short contact breaks while the button is held
 *            (common in cheap buttons) are therefore never seen as a release, so
 *            they cannot turn one press into two.
 *
 * Shared data:
 *   Variables written by the ISR are volatile. volatile alone does not make
 *   a 32-bit read atomic on an 8-bit CPU (it takes 4 loads), so the main loop
 *   copies them with interrupts disabled for a moment.
 */
#include <Arduino.h>
#include "hal_buttons.h"

static const uint8_t BUTTON_PINS[NUM_PLAYERS] = { PIN_BTN_P1, PIN_BTN_P2 };

/* ---- Shared with the ISR ---- */
static volatile uint8_t  s_event_flags;
static volatile bool     s_pressed[NUM_PLAYERS];
static volatile uint32_t s_last_edge_us[NUM_PLAYERS];
static volatile uint32_t s_press_us[NUM_PLAYERS];
static volatile uint16_t s_isr_max_us;

static bool read_pin_pressed(uint8_t player)
{
    /* INPUT_PULLUP: the pin reads LOW while the button is pressed. */
    return digitalRead(BUTTON_PINS[player]) == LOW;
}

/* ------------------------------------------------------------------ */
/* Interrupt service routines - kept short                             */
/* ------------------------------------------------------------------ */
static void handle_edge(uint8_t player)
{
    uint32_t now = micros();

    if (!s_pressed[player] && read_pin_pressed(player)) {
        s_pressed[player]  = true;
        s_press_us[player] = now;
        s_event_flags |= (uint8_t)(1u << player);
    }
    s_last_edge_us[player] = now;

    /*
     * Timing measurement for the report (ISR body only).
     * With interrupts off, micros() can step back by one timer-0 tick period
     * (~1 ms); such a negative result is not a real duration, so it is skipped.
     */
    int32_t duration_us = (int32_t)(micros() - now);
    if (duration_us >= 0 && (uint32_t)duration_us > s_isr_max_us) {
        s_isr_max_us = (uint16_t)duration_us;
    }
}

static void isr_player1(void) { handle_edge(PLAYER_1); }
static void isr_player2(void) { handle_edge(PLAYER_2); }

/* ------------------------------------------------------------------ */
/* Public functions                                                    */
/* ------------------------------------------------------------------ */
void hal_buttons_init(void)
{
    uint32_t now = micros();

    for (uint8_t p = 0; p < NUM_PLAYERS; p++) {
        pinMode(BUTTON_PINS[p], INPUT_PULLUP);
        s_pressed[p]      = read_pin_pressed(p);
        s_last_edge_us[p] = now;
        s_press_us[p]     = now;
    }
    s_event_flags = 0;
    s_isr_max_us  = 0;

    attachInterrupt(digitalPinToInterrupt(PIN_BTN_P1), isr_player1, CHANGE);
    attachInterrupt(digitalPinToInterrupt(PIN_BTN_P2), isr_player2, CHANGE);
}

void hal_buttons_poll(void)
{
    for (uint8_t p = 0; p < NUM_PLAYERS; p++) {
        noInterrupts();

        uint32_t now      = micros();
        uint32_t quiet_us = now - s_last_edge_us[p];

        if (quiet_us >= DEBOUNCE_US) {
            bool level = read_pin_pressed(p);
            if (s_pressed[p] && !level) {
                s_pressed[p] = false;                  /* stable release */
            } else if (!s_pressed[p] && level && quiet_us >= RESYNC_QUIET_US) {
                /* Held and stable, but the ISR missed the press edge: count it now. */
                s_pressed[p]  = true;
                s_press_us[p] = now;
                s_event_flags |= (uint8_t)(1u << p);
            }
            /* Keep the age bounded so micros() wrap-around cannot fake a recent edge. */
            if (quiet_us > EDGE_AGE_LIMIT_US) {
                s_last_edge_us[p] = now - EDGE_AGE_LIMIT_US;
            }
        }

        interrupts();
    }
}

void hal_buttons_take_events(ButtonEvents *out)
{
    noInterrupts();
    out->flags = s_event_flags;
    s_event_flags = 0;
    for (uint8_t p = 0; p < NUM_PLAYERS; p++) {
        out->press_us[p] = s_press_us[p];
    }
    interrupts();
}

bool hal_buttons_is_pressed(uint8_t player)
{
    return s_pressed[player];   /* one byte: a single read is already atomic */
}

uint32_t hal_buttons_held_ms(uint8_t player)
{
    noInterrupts();
    bool     pressed  = s_pressed[player];
    uint32_t since_us = s_press_us[player];
    interrupts();

    return pressed ? (micros() - since_us) / 1000u : 0;
}

uint16_t hal_buttons_isr_max_us(void)
{
    noInterrupts();
    uint16_t value = s_isr_max_us;
    interrupts();
    return value;
}
