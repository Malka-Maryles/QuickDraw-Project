/*
 * commands.c - UART line buffer and command parser.
 *
 * The line buffer has a fixed size (UART_LINE_MAX). A longer line is never
 * written past the buffer: the extra characters are dropped and the whole
 * line is rejected with "ERR LINE TOO LONG".
 */
#include <Arduino.h>
#include <ctype.h>
#include <string.h>
#include "config.h"
#include "commands.h"
#include "hal_uart.h"

static char     s_line[UART_LINE_MAX + 1];   /* +1 for the '\0' */
static uint8_t  s_length;
static bool     s_too_long;
static uint32_t s_line_end_us;

/* ------------------------------------------------------------------ */
/* Parsing helpers                                                     */
/* ------------------------------------------------------------------ */
static char *skip_spaces(char *text)
{
    while (*text == ' ') {
        text++;
    }
    return text;
}

static void trim_end(char *text)
{
    size_t length = strlen(text);
    while (length > 0 && text[length - 1] == ' ') {
        text[--length] = '\0';
    }
}

static void reject(Command *cmd, const char *reason_P)
{
    cmd->type    = CMD_INVALID;
    cmd->error_P = reason_P;
}

/* Splits "WORD ARG" and checks both before the game sees the command. */
static void parse_line(char *line, Command *cmd)
{
    trim_end(line);

    char *word = skip_spaces(line);
    char *arg  = strchr(word, ' ');
    if (arg != NULL) {
        *arg = '\0';                 /* end the word */
        arg  = skip_spaces(arg + 1);
    }
    bool has_arg = (arg != NULL && *arg != '\0');

    cmd->level   = 0;
    cmd->error_P = NULL;

    if (strcmp_P(word, PSTR("LEVEL")) == 0) {
        if (!has_arg) {
            reject(cmd, PSTR("LEVEL NEEDS A NUMBER 1-3"));
        } else if (arg[0] < '0' + LEVEL_MIN || arg[0] > '0' + LEVEL_MAX || arg[1] != '\0') {
            reject(cmd, PSTR("LEVEL MUST BE 1-3"));
        } else {
            cmd->type  = CMD_LEVEL;
            cmd->level = (uint8_t)(arg[0] - '0');
        }
        return;
    }

    if (strcmp_P(word, PSTR("RESET")) == 0) {
        cmd->type = CMD_RESET;
    } else if (strcmp_P(word, PSTR("BEST")) == 0) {
        cmd->type = CMD_BEST;
    } else if (strcmp_P(word, PSTR("STATS")) == 0) {
        cmd->type = CMD_STATS;
    } else {
        reject(cmd, PSTR("UNKNOWN COMMAND"));
        return;
    }

    if (has_arg) {
        reject(cmd, PSTR("UNEXPECTED ARGUMENT"));
    }
}

/* ------------------------------------------------------------------ */
/* Public functions                                                    */
/* ------------------------------------------------------------------ */
bool commands_poll(Command *cmd)
{
    int received;

    while ((received = hal_uart_read_byte()) >= 0) {
        char c = (char)received;

        if (c == '\r' || c == '\n') {
            if (s_length == 0 && !s_too_long) {
                continue;            /* empty line, or the '\n' after a '\r' */
            }
            s_line_end_us     = micros();
            s_line[s_length] = '\0';

            if (s_too_long) {
                reject(cmd, PSTR("LINE TOO LONG"));
            } else {
                parse_line(s_line, cmd);
            }

            s_length   = 0;
            s_too_long = false;
            return true;             /* one command per call; the rest waits */
        }

        if (s_length < UART_LINE_MAX) {
            s_line[s_length++] = (char)toupper((unsigned char)c);
        } else {
            s_too_long = true;       /* bounds check: drop, never overflow */
        }
    }
    return false;
}

uint32_t commands_line_end_us(void)
{
    return s_line_end_us;
}
