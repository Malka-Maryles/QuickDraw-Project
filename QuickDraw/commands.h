/*
 * commands.h - reads text lines from the UART and turns them into commands.
 *
 * Accepted commands (case does not matter, end with Enter):
 *   RESET        - scores to 0, back to IDLE
 *   LEVEL <1-3>  - difficulty level
 *   BEST         - best reaction time of this run
 *   STATS        - measured timing values (for the tests)
 */
#ifndef COMMANDS_H
#define COMMANDS_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CMD_RESET,
    CMD_LEVEL,
    CMD_BEST,
    CMD_STATS,
    CMD_INVALID
} CommandType;

typedef struct {
    CommandType type;
    uint8_t     level;      /* CMD_LEVEL only */
    const char *error_P;    /* CMD_INVALID only: reason, a string in Flash */
} Command;

/* Reads waiting bytes. Returns true when a whole line was parsed into *cmd. */
bool     commands_poll(Command *cmd);

/* micros() at the moment the last line ended (to measure response time). */
uint32_t commands_line_end_us(void);

#ifdef __cplusplus
}
#endif

#endif /* COMMANDS_H */
