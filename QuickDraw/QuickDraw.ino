/*
 * Quick Draw - a reaction game for two players.
 *
 * This file is only the entry point. The program is split into:
 *   config.h        - pins and time constants
 *   hal_*.c / .cpp  - hardware layer (buttons, LEDs, buzzer, ADC, LCD, UART)
 *   commands.c      - UART command line buffer and parser
 *   game.c          - game logic (state machine)
 */
#include "hal_analog.h"
#include "hal_buttons.h"
#include "hal_buzzer.h"
#include "hal_display.h"
#include "hal_leds.h"
#include "hal_uart.h"
#include "game.h"

void setup(void)
{
    hal_uart_init();
    hal_leds_init();
    hal_buzzer_init();
    hal_analog_init();
    hal_buttons_init();
    hal_display_init();
    game_init();
}

void loop(void)
{
    game_update();
}
