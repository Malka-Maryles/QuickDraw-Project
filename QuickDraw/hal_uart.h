/*
 * hal_uart.h - serial port (UART, 9600 baud).
 *
 * Two kinds of text:
 *   hal_uart_write_line()   - a string in RAM (e.g. built with snprintf)
 *   hal_uart_write_line_P() - a constant string kept in Flash with PSTR("...")
 */
#ifndef HAL_UART_H
#define HAL_UART_H

#ifdef __cplusplus
extern "C" {
#endif

void hal_uart_init(void);

/* Next received byte, or -1 when nothing is waiting. */
int  hal_uart_read_byte(void);

void hal_uart_write_line(const char *text);
void hal_uart_write_line_P(const char *text_in_flash);

#ifdef __cplusplus
}
#endif

#endif /* HAL_UART_H */
