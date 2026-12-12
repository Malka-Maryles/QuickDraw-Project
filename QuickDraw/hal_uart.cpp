/*
 * hal_uart.cpp - thin wrapper: the Arduino Serial object is C++,
 * so this file gives the rest of the (C) program a plain C interface.
 *
 * Serial keeps a 64-byte receive buffer and a 64-byte transmit buffer,
 * both filled and emptied by the UART interrupts.
 */
#include <Arduino.h>
#include "config.h"
#include "hal_uart.h"

void hal_uart_init(void)
{
    Serial.begin(SERIAL_BAUD);
}

int hal_uart_read_byte(void)
{
    return Serial.read();   /* -1 when the receive buffer is empty */
}

void hal_uart_write_line(const char *text)
{
    Serial.println(text);
}

void hal_uart_write_line_P(const char *text_in_flash)
{
    Serial.println(reinterpret_cast<const __FlashStringHelper *>(text_in_flash));
}
