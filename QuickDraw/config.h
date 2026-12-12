/*
 * config.h - every hardware setting and time constant in one place.
 *
 * Change a pin or a timing value here only; no other file holds raw numbers.
 * Board: Arduino Uno (ATmega328P).
 */
#ifndef CONFIG_H
#define CONFIG_H

/* ------------------------------------------------------------------ */
/* Players                                                            */
/* ------------------------------------------------------------------ */
#define NUM_PLAYERS        2
#define PLAYER_1           0
#define PLAYER_2           1
#define ROUNDS_PER_MATCH   5        /* every round counts; most wins takes the match */

/* ------------------------------------------------------------------ */
/* Pins                                                               */
/* ------------------------------------------------------------------ */
#define PIN_BTN_P1         2        /* external interrupt INT0 */
#define PIN_BTN_P2         3        /* external interrupt INT1 */
#define PIN_LED_GO         4
#define PIN_LED_WIN_P1     5        /* PORTD bit 5 (see hal_leds.c) */
#define PIN_LED_WIN_P2     6        /* PORTD bit 6 (see hal_leds.c) */
#define PIN_BUZZER         8        /* tone() uses Timer2 */
#define PIN_POT            PIN_A0   /* potentiometer -> ADC */
#define PIN_RANDOM_NOISE   PIN_A1   /* left unconnected: noise for the random seed */
/* A4 (SDA) and A5 (SCL) are used by the I2C display. */

/* ------------------------------------------------------------------ */
/* Communication                                                      */
/* ------------------------------------------------------------------ */
#define SERIAL_BAUD        9600UL
#define UART_LINE_MAX      24       /* longest accepted command line (chars) */

#define LCD_I2C_ADDR       0x27     /* some modules use 0x3F */
#define LCD_I2C_TIMEOUT_US 3000UL   /* give up on a silent LCD after 3 ms */
#define LCD_COLS           16
#define LCD_ROWS           2

/* ------------------------------------------------------------------ */
/* Buttons (times in microseconds)                                    */
/* ------------------------------------------------------------------ */
#define DEBOUNCE_US        30000UL    /* 30 ms quiet line before an edge counts */
#define RESYNC_QUIET_US    50000UL    /* poll fixes the state after 50 ms of no edges */
#define EDGE_AGE_LIMIT_US  1000000UL  /* keeps edge ages small (micros() wraps every ~71 min) */
#define START_WINDOW_US    500000UL   /* both start presses within 0.5 s */

/* ------------------------------------------------------------------ */
/* Game timing (milliseconds)                                         */
/* ------------------------------------------------------------------ */
#define COUNTDOWN_STEPS        3
#define COUNTDOWN_STEP_MS      1000UL
#define COUNTDOWN_FLASH_MS     200UL    /* LEDs on at the start of each step */
#define REACT_TIMEOUT_MS       3000UL   /* nobody pressed after GO */
#define RESULT_SHOW_MS         2500UL
#define FALSE_START_SHOW_MS    2000UL
#define STUCK_LIMIT_MS         5000UL   /* held longer than this = stuck button */
#define ERROR_BLINK_MS         250UL

/* Random wait before GO, per difficulty level */
#define WAIT_L1_MIN_MS         4000     /* level 1 - easy   */
#define WAIT_L1_MAX_MS         6000
#define WAIT_L2_MIN_MS         3000     /* level 2 - medium */
#define WAIT_L2_MAX_MS         5000
#define WAIT_L3_MIN_MS         2000     /* level 3 - hard   */
#define WAIT_L3_MAX_MS         6000

/* ------------------------------------------------------------------ */
/* Periodic tasks (milliseconds)                                      */
/* ------------------------------------------------------------------ */
#define DISPLAY_REFRESH_MS     500UL     /* 2 times per second */
#define POT_SAMPLE_MS          100UL     /* 10 times per second */
#define BACKLIGHT_TIMEOUT_MS   60000UL   /* backlight off after 1 min idle */

/* ------------------------------------------------------------------ */
/* Potentiometer -> level (ADC reads 0..1023)                         */
/* ------------------------------------------------------------------ */
#define LEVEL_MIN              1
#define LEVEL_MAX              3
#define POT_LEVEL2_FROM        341
#define POT_LEVEL3_FROM        682
#define POT_HYSTERESIS         24       /* stops the level flickering on a border */

/* ------------------------------------------------------------------ */
/* Sounds                                                             */
/* ------------------------------------------------------------------ */
#define TONE_COUNTDOWN_HZ      880
#define TONE_GO_HZ             1760
#define TONE_WIN_HZ            1320
#define TONE_FALSE_START_HZ    220
#define TONE_SHORT_MS          100
#define TONE_LONG_MS           600

#endif /* CONFIG_H */
