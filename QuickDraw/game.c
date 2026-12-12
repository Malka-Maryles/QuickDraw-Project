/*
 * game.c - the Quick Draw state machine.
 *
 *   IDLE --both press within 0.5 s--> COUNTDOWN --3 beeps--> WAIT_RANDOM
 *   WAIT_RANDOM --random time--> REACT (GO LED on)
 *   REACT --first valid press / 3 s timeout--> RESULT --2.5 s--> IDLE
 *   COUNTDOWN / WAIT_RANDOM / REACT --press before GO--> FALSE_START --2 s--> IDLE
 *   any state --button held > 5 s--> ERROR --all buttons released--> IDLE
 *
 * Every state has an "enter" function (runs once) and an "update" function
 * (runs on every loop pass). Time is checked with millis()/micros(), never
 * with delay(), so the UART, the display and the buttons keep working.
 */
#include <Arduino.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "config.h"
#include "game.h"
#include "commands.h"
#include "hal_analog.h"
#include "hal_buttons.h"
#include "hal_buzzer.h"
#include "hal_display.h"
#include "hal_leds.h"
#include "hal_uart.h"

/* ================================================================== */
/* Types and data                                                      */
/* ================================================================== */
typedef enum {
    STATE_IDLE,
    STATE_COUNTDOWN,
    STATE_WAIT_RANDOM,
    STATE_REACT,
    STATE_RESULT,
    STATE_FALSE_START,
    STATE_ERROR
} GameState;

/* Special values of round_winner besides PLAYER_1 / PLAYER_2 */
#define NO_WINNER   (-1)    /* nobody pressed in time */
#define TIE         (-2)    /* both presses got the same timestamp,
                               or a match that ended with equal scores */

#define REPORT_LINE_MAX   64

typedef struct {
    GameState state;
    uint32_t  state_start_ms;

    /* Match */
    uint8_t   score[NUM_PLAYERS];
    uint8_t   rounds_played;
    bool      match_over;
    uint8_t   level;
    uint8_t   pot_level;
    uint32_t  best_us;                   /* 0 = no record yet */

    /* Start: both players press within START_WINDOW_US */
    uint8_t   start_presses;             /* one bit per player */
    uint32_t  start_press_us[NUM_PLAYERS];

    /* Current round */
    uint8_t   countdown_step;
    uint32_t  wait_ms;
    uint32_t  go_us;                     /* micros() when the GO LED went on */
    int8_t    round_winner;              /* PLAYER_1, PLAYER_2, NO_WINNER or TIE */
    uint32_t  reaction_us;
    uint8_t   early_presses;             /* one bit per player who pressed before GO */
    uint8_t   stuck_player;

    /* Periodic tasks */
    uint32_t  last_activity_ms;
    uint32_t  last_display_ms;
    uint32_t  last_pot_ms;
    uint32_t  last_blink_ms;
    bool      blink_on;

    /* Timing measurements (STATS command) */
    uint32_t  max_win_led_us;            /* press timestamp -> winner LED on   */
    uint32_t  max_command_us;            /* end of UART line -> answer queued  */
} Game;

/* All game data lives in one static struct: no malloc, size known at build time. */
static Game g;

static void enter_state(GameState next);

/* ================================================================== */
/* Small helpers                                                       */
/* ================================================================== */
static uint8_t player_bit(uint8_t player)
{
    return (uint8_t)(1u << player);
}

static uint8_t opponent_of(uint8_t player)
{
    return (player == PLAYER_1) ? PLAYER_2 : PLAYER_1;
}

static uint32_t ms_in_state(void)
{
    return millis() - g.state_start_ms;
}

static const char *state_name_P(GameState state)
{
    switch (state) {
    case STATE_IDLE:        return PSTR("IDLE");
    case STATE_COUNTDOWN:   return PSTR("COUNTDOWN");
    case STATE_WAIT_RANDOM: return PSTR("WAIT_RANDOM");
    case STATE_REACT:       return PSTR("REACT");
    case STATE_RESULT:      return PSTR("RESULT");
    case STATE_FALSE_START: return PSTR("FALSE_START");
    case STATE_ERROR:       return PSTR("ERROR");
    }
    return PSTR("?");
}

/* Sends one formatted line on the UART. The format string stays in Flash. */
static void report(const char *format_P, ...)
{
    char line[REPORT_LINE_MAX];
    va_list args;

    va_start(args, format_P);
    vsnprintf_P(line, sizeof line, format_P, args);
    va_end(args);

    hal_uart_write_line(line);
}

/* Sets one display row from a format string in Flash. */
static void show(uint8_t row, const char *format_P, ...)
{
    char text[LCD_COLS + 1];
    va_list args;

    va_start(args, format_P);
    vsnprintf_P(text, sizeof text, format_P, args);
    va_end(args);

    hal_display_set_line(row, text);
}

/* Round shown on screen: the one being played, or the last one at the end. */
static uint8_t shown_round(void)
{
    return g.match_over ? ROUNDS_PER_MATCH : (uint8_t)(g.rounds_played + 1);
}

static void show_score(void)
{
    show(1, PSTR("P1 %u  R%u/%u  %u P2"), g.score[PLAYER_1], shown_round(),
         ROUNDS_PER_MATCH, g.score[PLAYER_2]);
}

/* NO_WINNER while rounds remain; then PLAYER_1, PLAYER_2 or TIE (a draw). */
static int8_t match_winner(void)
{
    if (g.rounds_played < ROUNDS_PER_MATCH) {
        return NO_WINNER;
    }
    if (g.score[PLAYER_1] > g.score[PLAYER_2]) return PLAYER_1;
    if (g.score[PLAYER_2] > g.score[PLAYER_1]) return PLAYER_2;
    return TIE;
}

static void reset_match(void)
{
    for (uint8_t p = 0; p < NUM_PLAYERS; p++) {
        g.score[p] = 0;
    }
    g.rounds_played = 0;
    g.match_over = false;
}

/* Wakes the display after a press, a command or a knob turn. */
static void note_activity(void)
{
    g.last_activity_ms = millis();
    hal_display_backlight(true);
}

/* ================================================================== */
/* Difficulty level                                                    */
/* ================================================================== */
static void wait_range_ms(uint8_t level, uint16_t *min_ms, uint16_t *max_ms)
{
    switch (level) {
    case 1:  *min_ms = WAIT_L1_MIN_MS; *max_ms = WAIT_L1_MAX_MS; break;
    case 2:  *min_ms = WAIT_L2_MIN_MS; *max_ms = WAIT_L2_MAX_MS; break;
    default: *min_ms = WAIT_L3_MIN_MS; *max_ms = WAIT_L3_MAX_MS; break;
    }
}

static uint8_t level_from_pot_plain(uint16_t raw)
{
    if (raw < POT_LEVEL2_FROM) return 1;
    if (raw < POT_LEVEL3_FROM) return 2;
    return 3;
}

/* Changes level only after the knob passes a border by POT_HYSTERESIS. */
static uint8_t level_from_pot(uint16_t raw, uint8_t current)
{
    uint8_t plain = level_from_pot_plain(raw);
    if (plain == current) {
        return current;
    }

    if (plain > current) {
        uint16_t border = (current == 1) ? POT_LEVEL2_FROM : POT_LEVEL3_FROM;
        return (raw >= border + POT_HYSTERESIS) ? plain : current;
    } else {
        uint16_t border = (current == 3) ? POT_LEVEL3_FROM : POT_LEVEL2_FROM;
        return (raw + POT_HYSTERESIS < border) ? plain : current;
    }
}

static void show_idle_screen(void)
{
    int8_t winner = match_winner();

    if (g.match_over && winner == TIE) {
        show(0, PSTR("DRAW!        L%u"), g.level);
    } else if (g.match_over && winner != NO_WINNER) {
        show(0, PSTR("P%u WINS!     L%u"), winner + 1, g.level);
    } else {
        show(0, PSTR("Press both   L%u"), g.level);
    }
    show_score();
}

/* The last change wins: a LEVEL command or a turn of the knob. */
static void set_level(uint8_t level)
{
    g.level = level;
    if (g.state == STATE_IDLE) {
        show_idle_screen();
    }
}

/* ================================================================== */
/* Round results                                                       */
/* ================================================================== */
static void false_start(uint8_t early_presses)
{
    g.early_presses = early_presses;

    /* One player early: the point goes to the other. Both early: no point. */
    if (early_presses == player_bit(PLAYER_1)) {
        g.score[PLAYER_2]++;
    } else if (early_presses == player_bit(PLAYER_2)) {
        g.score[PLAYER_1]++;
    }
    enter_state(STATE_FALSE_START);
}

static void finish_round(int8_t winner, uint32_t reaction_us)
{
    g.round_winner = winner;
    g.reaction_us  = reaction_us;

    if (winner >= 0) {
        g.score[winner]++;
        if (g.best_us == 0 || reaction_us < g.best_us) {
            g.best_us = reaction_us;
        }
    }
    enter_state(STATE_RESULT);
}

/* Both pressed after GO in the same loop pass: the earlier timestamp wins. */
static int8_t pick_winner(uint8_t valid_presses, const uint32_t press_us[])
{
    if (valid_presses == player_bit(PLAYER_1)) return PLAYER_1;
    if (valid_presses == player_bit(PLAYER_2)) return PLAYER_2;

    int32_t difference = (int32_t)(press_us[PLAYER_1] - press_us[PLAYER_2]);
    if (difference < 0) return PLAYER_1;
    if (difference > 0) return PLAYER_2;
    return TIE;
}

/* After RESULT or FALSE_START: every round counts, whatever its result.
 * After the last round: end of match; otherwise back to IDLE for the next. */
static void end_round(void)
{
    g.rounds_played++;

    int8_t winner = match_winner();
    if (winner == TIE) {
        g.match_over = true;
        report(PSTR("MATCH DRAW %u-%u"), g.score[PLAYER_1], g.score[PLAYER_2]);
    } else if (winner != NO_WINNER) {
        g.match_over = true;
        report(PSTR("MATCH P%u %u-%u"), winner + 1, g.score[PLAYER_1], g.score[PLAYER_2]);
    }
    enter_state(STATE_IDLE);
}

/* ================================================================== */
/* State: IDLE                                                         */
/* ================================================================== */
static void enter_idle(void)
{
    hal_leds_set_all(false);
    g.start_presses = 0;

    int8_t winner = match_winner();
    if (g.match_over && winner == TIE) {
        hal_leds_set(LED_WIN_P1, true);          /* a draw lights both */
        hal_leds_set(LED_WIN_P2, true);
    } else if (g.match_over && winner != NO_WINNER) {
        hal_leds_set(hal_leds_win_led((uint8_t)winner), true);
    }
    show_idle_screen();
}

static void update_idle(const ButtonEvents *events)
{
    for (uint8_t p = 0; p < NUM_PLAYERS; p++) {
        if (events->flags & player_bit(p)) {
            g.start_presses       |= player_bit(p);
            g.start_press_us[p]    = events->press_us[p];
        }
    }
    if (g.start_presses != EVENT_PRESS_ANY) {
        return;
    }

    int32_t  difference = (int32_t)(g.start_press_us[PLAYER_1] - g.start_press_us[PLAYER_2]);
    uint32_t gap_us     = (uint32_t)(difference < 0 ? -difference : difference);

    if (gap_us <= START_WINDOW_US) {
        /* The exact press times are unpredictable: a good random seed. */
        srandom(g.start_press_us[PLAYER_1] ^ (g.start_press_us[PLAYER_2] << 8));
        enter_state(STATE_COUNTDOWN);
    } else {
        /* Too far apart: keep only the later press and wait for the other player. */
        g.start_presses = (difference < 0) ? player_bit(PLAYER_2) : player_bit(PLAYER_1);
    }
}

/* ================================================================== */
/* State: COUNTDOWN                                                    */
/* ================================================================== */
static void countdown_tick(void)
{
    show(0, PSTR("Get ready...  %u"), COUNTDOWN_STEPS - g.countdown_step);
    hal_leds_set(LED_WIN_P1, true);
    hal_leds_set(LED_WIN_P2, true);
    hal_buzzer_beep(TONE_COUNTDOWN_HZ, TONE_SHORT_MS);
}

static void enter_countdown(void)
{
    if (g.match_over) {
        reset_match();               /* a new match starts */
    }
    hal_leds_set_all(false);
    show_score();
    g.countdown_step = 0;
    countdown_tick();
}

static void update_countdown(const ButtonEvents *events)
{
    if (events->flags & EVENT_PRESS_ANY) {
        false_start(events->flags & EVENT_PRESS_ANY);
        return;
    }

    uint32_t ms_in_step = ms_in_state() - (uint32_t)g.countdown_step * COUNTDOWN_STEP_MS;

    if (ms_in_step >= COUNTDOWN_FLASH_MS) {
        hal_leds_set(LED_WIN_P1, false);
        hal_leds_set(LED_WIN_P2, false);
    }
    if (ms_in_step >= COUNTDOWN_STEP_MS) {
        g.countdown_step++;
        if (g.countdown_step >= COUNTDOWN_STEPS) {
            enter_state(STATE_WAIT_RANDOM);
        } else {
            countdown_tick();
        }
    }
}

/* ================================================================== */
/* State: WAIT_RANDOM                                                  */
/* ================================================================== */
static void enter_wait_random(void)
{
    uint16_t min_ms, max_ms;
    wait_range_ms(g.level, &min_ms, &max_ms);

    g.wait_ms = min_ms + (uint32_t)(random() % (max_ms - min_ms + 1));
    hal_leds_set_all(false);
    show(0, PSTR("Wait for GO..."));
}

static void update_wait_random(const ButtonEvents *events)
{
    if (events->flags & EVENT_PRESS_ANY) {
        false_start(events->flags & EVENT_PRESS_ANY);
        return;
    }
    if (ms_in_state() >= g.wait_ms) {
        enter_state(STATE_REACT);
    }
}

/* ================================================================== */
/* State: REACT                                                        */
/* ================================================================== */
static void enter_react(void)
{
    hal_leds_set(LED_GO, true);
    g.go_us = micros();              /* reaction time is measured from here */
    hal_buzzer_beep(TONE_GO_HZ, TONE_SHORT_MS);
    /* The display is not touched in this state (see refresh_display). */
}

static void update_react(const ButtonEvents *events)
{
    uint8_t presses = events->flags & EVENT_PRESS_ANY;

    if (presses == 0) {
        if (ms_in_state() >= REACT_TIMEOUT_MS) {
            finish_round(NO_WINNER, 0);
        }
        return;
    }

    /* A press stamped before go_us happened just before the GO LED: it is early. */
    uint8_t early = 0;
    uint8_t valid = 0;
    for (uint8_t p = 0; p < NUM_PLAYERS; p++) {
        if (presses & player_bit(p)) {
            if ((int32_t)(events->press_us[p] - g.go_us) < 0) {
                early |= player_bit(p);
            } else {
                valid |= player_bit(p);
            }
        }
    }

    if (valid == 0) {
        false_start(early);
        return;
    }

    /* If one player was early and the other valid, the valid player wins. */
    int8_t winner = pick_winner(valid, events->press_us);
    if (winner == TIE) {
        finish_round(TIE, 0);
        return;
    }

    hal_leds_win_on_fast((uint8_t)winner);           /* first the LED (10 ms target) */

    uint32_t led_latency_us = micros() - events->press_us[winner];
    if (led_latency_us > g.max_win_led_us) {
        g.max_win_led_us = led_latency_us;
    }

    finish_round(winner, events->press_us[winner] - g.go_us);
}

/* ================================================================== */
/* State: RESULT                                                       */
/* ================================================================== */
static void enter_result(void)
{
    hal_leds_set(LED_GO, false);
    show_score();

    if (g.round_winner >= 0) {
        uint8_t  winner = (uint8_t)g.round_winner;
        uint32_t ms     = g.reaction_us / 1000u;

        hal_leds_set(hal_leds_win_led(winner), true);
        hal_buzzer_beep(TONE_WIN_HZ, TONE_LONG_MS);
        show(0, PSTR("P%u wins %lu ms"), winner + 1, ms);
        report(PSTR("ROUND P%u %lu ms SCORE %u-%u"),
               winner + 1, ms, g.score[PLAYER_1], g.score[PLAYER_2]);
    } else if (g.round_winner == TIE) {
        show(0, PSTR("Tie!"));
        report(PSTR("ROUND TIE SCORE %u-%u"), g.score[PLAYER_1], g.score[PLAYER_2]);
    } else {
        show(0, PSTR("No press"));
        report(PSTR("ROUND NO_PRESS SCORE %u-%u"), g.score[PLAYER_1], g.score[PLAYER_2]);
    }
}

static void update_result(void)
{
    if (ms_in_state() >= RESULT_SHOW_MS) {
        end_round();
    }
}

/* ================================================================== */
/* State: FALSE_START                                                  */
/* ================================================================== */
static void enter_false_start(void)
{
    hal_leds_set_all(false);
    hal_buzzer_beep(TONE_FALSE_START_HZ, TONE_LONG_MS);
    show_score();

    if (g.early_presses == EVENT_PRESS_ANY) {
        show(0, PSTR("Both too early"));
        report(PSTR("FALSE_START BOTH SCORE %u-%u"), g.score[PLAYER_1], g.score[PLAYER_2]);
        return;
    }

    uint8_t offender = (g.early_presses == player_bit(PLAYER_1)) ? PLAYER_1 : PLAYER_2;
    hal_leds_set(hal_leds_win_led(opponent_of(offender)), true);
    show(0, PSTR("P%u too early!"), offender + 1);
    report(PSTR("FALSE_START P%u SCORE %u-%u"),
           offender + 1, g.score[PLAYER_1], g.score[PLAYER_2]);
}

static void update_false_start(void)
{
    if (ms_in_state() >= FALSE_START_SHOW_MS) {
        end_round();
    }
}

/* ================================================================== */
/* State: ERROR (stuck button)                                         */
/* ================================================================== */
static bool check_stuck_button(void)
{
    for (uint8_t p = 0; p < NUM_PLAYERS; p++) {
        if (hal_buttons_held_ms(p) >= STUCK_LIMIT_MS) {
            g.stuck_player = p;
            enter_state(STATE_ERROR);
            return true;
        }
    }
    return false;
}

static void enter_error(void)
{
    hal_buzzer_off();                /* buzzer stays silent */
    hal_leds_set_all(false);
    g.blink_on      = false;
    g.last_blink_ms = millis();

    show(0, PSTR("ERROR"));
    show(1, PSTR("P%u button stuck"), g.stuck_player + 1);
    report(PSTR("ERR BUTTON_STUCK P%u"), g.stuck_player + 1);
}

static void update_error(void)
{
    uint32_t now = millis();
    if (now - g.last_blink_ms >= ERROR_BLINK_MS) {
        g.last_blink_ms = now;
        g.blink_on = !g.blink_on;
        hal_leds_set_all(g.blink_on);
    }

    /* Recovery: once no button is held, start over from IDLE. */
    if (!hal_buttons_is_pressed(PLAYER_1) && !hal_buttons_is_pressed(PLAYER_2)) {
        reset_match();
        hal_uart_write_line_P(PSTR("ERROR CLEARED"));
        enter_state(STATE_IDLE);
    }
}

/* ================================================================== */
/* State machine core                                                  */
/* ================================================================== */
static void enter_state(GameState next)
{
    g.state          = next;
    g.state_start_ms = millis();

    switch (next) {
    case STATE_IDLE:        enter_idle();        break;
    case STATE_COUNTDOWN:   enter_countdown();   break;
    case STATE_WAIT_RANDOM: enter_wait_random(); break;
    case STATE_REACT:       enter_react();       break;
    case STATE_RESULT:      enter_result();      break;
    case STATE_FALSE_START: enter_false_start(); break;
    case STATE_ERROR:       enter_error();       break;
    }

    report(PSTR("STATE %S"), state_name_P(next));
}

static void update_state(const ButtonEvents *events)
{
    switch (g.state) {
    case STATE_IDLE:        update_idle(events);        break;
    case STATE_COUNTDOWN:   update_countdown(events);   break;
    case STATE_WAIT_RANDOM: update_wait_random(events); break;
    case STATE_REACT:       update_react(events);       break;
    case STATE_RESULT:      update_result();            break;  /* presses ignored */
    case STATE_FALSE_START: update_false_start();       break;  /* presses ignored */
    case STATE_ERROR:       update_error();             break;  /* presses ignored */
    }
}

/* ================================================================== */
/* UART commands                                                       */
/* ================================================================== */
static void handle_command(void)
{
    Command cmd = { CMD_INVALID, 0, NULL };
    if (!commands_poll(&cmd)) {
        return;
    }
    note_activity();

    switch (cmd.type) {
    case CMD_RESET:
        reset_match();
        hal_buzzer_off();
        if (g.state != STATE_ERROR) {        /* ERROR ends only when the button is released */
            enter_state(STATE_IDLE);
        }
        hal_uart_write_line_P(PSTR("OK RESET"));
        break;

    case CMD_LEVEL:
        set_level(cmd.level);
        report(PSTR("OK LEVEL %u"), cmd.level);
        break;

    case CMD_BEST:
        if (g.best_us == 0) {
            hal_uart_write_line_P(PSTR("BEST NONE"));
        } else {
            report(PSTR("BEST %lu ms (%lu us)"), g.best_us / 1000u, g.best_us);
        }
        break;

    case CMD_STATS:
        report(PSTR("STATS isr_max=%u us win_led_max=%lu us cmd_max=%lu us"),
               hal_buttons_isr_max_us(), g.max_win_led_us, g.max_command_us);
        break;

    case CMD_INVALID:
        report(PSTR("ERR %S"), cmd.error_P);
        break;
    }

    uint32_t answer_us = micros() - commands_line_end_us();
    if (answer_us > g.max_command_us) {
        g.max_command_us = answer_us;
    }
}

/* ================================================================== */
/* Periodic tasks                                                      */
/* ================================================================== */
static void sample_pot(uint32_t now)
{
    if (now - g.last_pot_ms < POT_SAMPLE_MS) {
        return;
    }
    g.last_pot_ms = now;

    uint8_t level = level_from_pot(hal_analog_read_pot(), g.pot_level);
    if (level != g.pot_level) {
        g.pot_level = level;
        set_level(level);
        report(PSTR("LEVEL %u (POT)"), level);
        note_activity();
    }
}

static void refresh_display(uint32_t now)
{
    /* No I2C traffic while waiting for the reaction: the winner LED must not wait for the LCD. */
    if (g.state == STATE_REACT) {
        return;
    }
    if (now - g.last_display_ms < DISPLAY_REFRESH_MS) {
        return;
    }
    g.last_display_ms = now;
    hal_display_refresh();
}

/* Power saving: backlight off after a minute with nothing happening in IDLE. */
static void manage_backlight(uint32_t now)
{
    if (g.state == STATE_IDLE && now - g.last_activity_ms >= BACKLIGHT_TIMEOUT_MS) {
        hal_display_backlight(false);
    }
}

/* ================================================================== */
/* Public functions                                                    */
/* ================================================================== */
void game_init(void)
{
    srandom(hal_analog_read_noise() ^ micros());

    g.pot_level        = level_from_pot_plain(hal_analog_read_pot());
    g.level            = g.pot_level;
    g.last_activity_ms = millis();
    reset_match();

    hal_uart_write_line_P(PSTR("QUICK DRAW READY"));
    enter_state(STATE_IDLE);
    hal_display_refresh();
}

void game_update(void)
{
    uint32_t now = millis();

    /* 1. Buttons first: they carry the time-critical events. */
    ButtonEvents events;
    hal_buttons_poll();
    hal_buttons_take_events(&events);

    if (g.state == STATE_ERROR || !check_stuck_button()) {
        update_state(&events);
    }
    if (events.flags != 0) {
        note_activity();
    }

    /* 2. Everything else, each at its own rate. */
    handle_command();
    sample_pot(now);
    refresh_display(now);
    manage_backlight(now);
}
