/*
 * game.c - the Quick Draw state machine.
 *
 *   IDLE --both press within 0.5 s (once per match)--> COUNTDOWN
 *   COUNTDOWN --3 beeps--> WAIT_RANDOM --random time--> BLINKS
 *   BLINKS --GO LED blinks with a beep; the last of 1..3 blinks--> REACT
 *   REACT --each player presses as many times as the blinks; an answer is
 *           final after 0.7 s without a press; first correct answer wins-->
 *           RESULT --2 s--> WAIT_RANDOM of the next round, or IDLE after the last
 *   COUNTDOWN / WAIT_RANDOM / BLINKS --press before the last blink--> FALSE_START
 *           --2 s--> WAIT_RANDOM of the next round, or IDLE after the last
 *   Between rounds there is no countdown: result + random wait = 3..7 s.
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
    STATE_BLINKS,
    STATE_REACT,
    STATE_RESULT,
    STATE_FALSE_START,
    STATE_ERROR
} GameState;

/* Special values of round_winner besides PLAYER_1 / PLAYER_2 */
#define NO_WINNER   (-1)    /* nobody gave the right answer in time */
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
    uint32_t  best_us;                   /* 0 = no record yet */

    /* Start: both players press within START_WINDOW_US */
    uint8_t   start_presses;             /* one bit per player */
    uint32_t  start_press_us[NUM_PLAYERS];

    /* Current round */
    uint8_t   countdown_step;
    uint32_t  wait_ms;
    uint8_t   blinks_target;             /* 1..3: presses each player needs */
    uint8_t   blinks_done;
    uint32_t  go_us;                     /* micros() when the GO LED went on */
    uint8_t   press_count[NUM_PLAYERS];  /* presses since GO */
    uint32_t  last_press_us[NUM_PLAYERS];
    uint8_t   answer_over;               /* one bit per player whose answer is judged */
    int8_t    round_winner;              /* PLAYER_1, PLAYER_2, NO_WINNER or TIE */
    uint32_t  reaction_us;
    uint8_t   early_presses;             /* one bit per player who pressed before GO */
    uint8_t   stuck_player;

    /* Periodic tasks */
    uint32_t  last_activity_ms;
    uint32_t  last_display_ms;
    uint32_t  last_pot_ms;
    uint8_t   pot_level;                 /* last stable level read from the pot */
    uint8_t   pot_candidate;             /* new level being confirmed */
    uint8_t   pot_count;                 /* reads in a row that gave pot_candidate */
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
    case STATE_BLINKS:      return PSTR("BLINKS");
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
static void blink_times_ms(uint8_t level, uint16_t *on_ms, uint16_t *off_ms)
{
    switch (level) {
    case 1:  *on_ms = BLINK_L1_ON_MS; *off_ms = BLINK_L1_OFF_MS; break;
    case 2:  *on_ms = BLINK_L2_ON_MS; *off_ms = BLINK_L2_OFF_MS; break;
    default: *on_ms = BLINK_L3_ON_MS; *off_ms = BLINK_L3_OFF_MS; break;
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

/* Set by the LEVEL command or by the potentiometer. */
static void set_level(uint8_t level)
{
    g.level = level;
    if (g.state == STATE_IDLE) {
        show_idle_screen();
    }
}

/* Raw ADC value -> level 1..3 (three equal parts of 0..1023). */
static uint8_t pot_to_level(uint16_t raw)
{
    return (uint8_t)(LEVEL_MIN + ((uint32_t)raw * (LEVEL_MAX - LEVEL_MIN + 1)) / 1024u);
}

/* Distance from the nearest border between two levels. */
static uint16_t pot_border_distance(uint16_t raw)
{
    uint16_t best = 1024;
    for (uint8_t i = 1; i <= LEVEL_MAX - LEVEL_MIN; i++) {
        uint16_t border = (uint16_t)((1024UL * i) / (LEVEL_MAX - LEVEL_MIN + 1));
        uint16_t d = raw > border ? raw - border : border - raw;
        if (d < best) best = d;
    }
    return best;
}

/*
 * Potentiometer, sampled in IDLE only, so the level never changes in the
 * middle of a match. A new level is accepted only when the reading is
 * POT_HYSTERESIS away from a border and repeats POT_STABLE_SAMPLES times:
 * noise or a shaky contact cannot make the level jump back and forth.
 * The pot wins only when it moves to a new level, so a LEVEL command stays
 * in force until someone turns the knob.
 */
static void sample_pot(uint32_t now)
{
    if (g.state != STATE_IDLE || now - g.last_pot_ms < POT_SAMPLE_MS) {
        return;
    }
    g.last_pot_ms = now;

    uint16_t raw   = hal_analog_read_pot();
    uint8_t  level = pot_to_level(raw);

    if (level == g.pot_level || pot_border_distance(raw) < POT_HYSTERESIS) {
        g.pot_count = 0;
        return;
    }
    if (level != g.pot_candidate) {
        g.pot_candidate = level;
        g.pot_count     = 0;
    }
    if (++g.pot_count >= POT_STABLE_SAMPLES) {
        g.pot_level = level;
        g.pot_count = 0;
        note_activity();
        set_level(level);
        report(PSTR("LEVEL %u (POT %u)"), level, raw);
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
 * After the last round: end of match (IDLE); otherwise the next round
 * starts by itself, with no need to press both buttons again. */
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
    enter_state(g.match_over ? STATE_IDLE : STATE_WAIT_RANDOM);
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
/* The result was already shown for RESULT_SHOW_MS, so the pause between
 * rounds is ROUND_PAUSE_MIN_MS..ROUND_PAUSE_MAX_MS in total. */
static void enter_wait_random(void)
{
    uint32_t pause_ms = ROUND_PAUSE_MIN_MS +
                        (uint32_t)random() % (ROUND_PAUSE_MAX_MS - ROUND_PAUSE_MIN_MS + 1);
    g.wait_ms = pause_ms - RESULT_SHOW_MS;
    hal_leds_set_all(false);
    show(0, PSTR("Count blinks!"));
}

static void update_wait_random(const ButtonEvents *events)
{
    if (events->flags & EVENT_PRESS_ANY) {
        false_start(events->flags & EVENT_PRESS_ANY);
        return;
    }
    if (ms_in_state() >= g.wait_ms) {
        enter_state(STATE_BLINKS);
    }
}

/* ================================================================== */
/* State: BLINKS                                                       */
/* ================================================================== */
/* One blink: GO LED on with a beep. It goes off in update_blinks/update_react. */
static void blink_start(void)
{
    uint16_t on_ms, off_ms;
    blink_times_ms(g.level, &on_ms, &off_ms);

    g.blink_on      = true;
    g.last_blink_ms = millis();
    hal_leds_set(LED_GO, true);
    hal_buzzer_beep(TONE_GO_HZ, on_ms);
}

/* The last blink starts the REACT state: from then on, presses count. */
static void next_blink(void)
{
    g.blinks_done++;
    if (g.blinks_done >= g.blinks_target) {
        enter_state(STATE_REACT);
    } else {
        blink_start();
    }
}

static void enter_blinks(void)
{
    g.blinks_target = BLINKS_MIN + (uint8_t)(random() % (BLINKS_MAX - BLINKS_MIN + 1));
    g.blinks_done   = 0;
    next_blink();
}

static void update_blinks(const ButtonEvents *events)
{
    if (events->flags & EVENT_PRESS_ANY) {
        false_start(events->flags & EVENT_PRESS_ANY);
        return;
    }

    uint16_t on_ms, off_ms;
    blink_times_ms(g.level, &on_ms, &off_ms);

    uint32_t now     = millis();
    uint32_t elapsed = now - g.last_blink_ms;

    if (g.blink_on && elapsed >= on_ms) {
        g.blink_on      = false;
        g.last_blink_ms = now;
        hal_leds_set(LED_GO, false);
    } else if (!g.blink_on && elapsed >= off_ms) {
        next_blink();
    }
}

/* ================================================================== */
/* State: REACT                                                        */
/* ================================================================== */
static void enter_react(void)
{
    for (uint8_t p = 0; p < NUM_PLAYERS; p++) {
        g.press_count[p] = 0;
    }
    g.answer_over = 0;

    blink_start();                   /* the last blink */
    g.go_us = micros();              /* reaction time is measured from here */
    /* The display is not touched in this state (see refresh_display). */
}

/* True while a player has pressed but the answer is not final yet. */
static bool answer_pending(void)
{
    for (uint8_t p = 0; p < NUM_PLAYERS; p++) {
        if (g.press_count[p] > 0 && !(g.answer_over & player_bit(p))) {
            return true;
        }
    }
    return false;
}

static void update_react(const ButtonEvents *events)
{
    uint8_t presses = events->flags & EVENT_PRESS_ANY;

    /* End of the last blink. */
    if (g.blink_on) {
        uint16_t on_ms, off_ms;
        blink_times_ms(g.level, &on_ms, &off_ms);
        if (millis() - g.last_blink_ms >= on_ms) {
            g.blink_on = false;
            hal_leds_set(LED_GO, false);
        }
    }

    /* 1. Count presses. One stamped before go_us came just before GO: early. */
    uint8_t early = 0;
    for (uint8_t p = 0; p < NUM_PLAYERS; p++) {
        if (!(presses & player_bit(p))) {
            continue;
        }
        if ((int32_t)(events->press_us[p] - g.go_us) < 0) {
            early |= player_bit(p);
            continue;
        }
        if (g.answer_over & player_bit(p)) {
            continue;                                  /* already judged */
        }
        g.press_count[p]++;
        g.last_press_us[p] = events->press_us[p];
        if (g.press_count[p] > g.blinks_target) {
            g.answer_over |= player_bit(p);            /* too many presses: out */
        }
    }
    if (early != 0 && g.press_count[PLAYER_1] == 0 && g.press_count[PLAYER_2] == 0) {
        false_start(early);
        return;
    }

    /* 2. An answer is final after ANSWER_LOCK_US with no press. Answers become
     *    final in the order of their last press, so the first correct one wins. */
    uint32_t now_us  = micros();
    uint8_t  correct = 0;
    for (uint8_t p = 0; p < NUM_PLAYERS; p++) {
        if ((g.answer_over & player_bit(p)) || g.press_count[p] == 0) {
            continue;
        }
        if (now_us - g.last_press_us[p] < ANSWER_LOCK_US) {
            continue;
        }
        g.answer_over |= player_bit(p);
        if (g.press_count[p] == g.blinks_target) {
            correct |= player_bit(p);
        }
    }

    if (correct != 0) {
        int8_t winner = pick_winner(correct, g.last_press_us);
        if (winner == TIE) {
            finish_round(TIE, 0);
            return;
        }
        hal_leds_win_on_fast((uint8_t)winner);       /* first the LED (10 ms target) */

        /* Measured from the moment the answer became final. */
        uint32_t led_latency_us = micros() - (g.last_press_us[winner] + ANSWER_LOCK_US);
        if (led_latency_us > g.max_win_led_us) {
            g.max_win_led_us = led_latency_us;
        }
        finish_round(winner, g.last_press_us[winner] - g.go_us);
        return;
    }

    /* 3. Nobody can win any more: both answers judged, or time is up. */
    if (g.answer_over == EVENT_PRESS_ANY ||
        (ms_in_state() >= REACT_TIMEOUT_MS && !answer_pending())) {
        finish_round(NO_WINNER, 0);
    }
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
        report(PSTR("ROUND P%u %lu ms BLINKS %u SCORE %u-%u"),
               winner + 1, ms, g.blinks_target, g.score[PLAYER_1], g.score[PLAYER_2]);
    } else if (g.round_winner == TIE) {
        show(0, PSTR("Tie!"));
        report(PSTR("ROUND TIE BLINKS %u SCORE %u-%u"),
               g.blinks_target, g.score[PLAYER_1], g.score[PLAYER_2]);
    } else {
        show(0, PSTR("Nobody! It was %u"), g.blinks_target);
        report(PSTR("ROUND NO_WINNER BLINKS %u SCORE %u-%u"),
               g.blinks_target, g.score[PLAYER_1], g.score[PLAYER_2]);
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

    /* Reported first: an enter function may move on at once (one blink -> REACT). */
    report(PSTR("STATE %S"), state_name_P(next));

    switch (next) {
    case STATE_IDLE:        enter_idle();        break;
    case STATE_COUNTDOWN:   enter_countdown();   break;
    case STATE_WAIT_RANDOM: enter_wait_random(); break;
    case STATE_BLINKS:      enter_blinks();      break;
    case STATE_REACT:       enter_react();       break;
    case STATE_RESULT:      enter_result();      break;
    case STATE_FALSE_START: enter_false_start(); break;
    case STATE_ERROR:       enter_error();       break;
    }
}

static void update_state(const ButtonEvents *events)
{
    switch (g.state) {
    case STATE_IDLE:        update_idle(events);        break;
    case STATE_COUNTDOWN:   update_countdown(events);   break;
    case STATE_WAIT_RANDOM: update_wait_random(events); break;
    case STATE_BLINKS:      update_blinks(events);      break;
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

    g.pot_level        = pot_to_level(hal_analog_read_pot());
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
