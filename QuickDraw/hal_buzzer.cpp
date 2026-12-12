/*
 * hal_buzzer.cpp - thin wrapper: tone() exists only in C++,
 * so this file gives the rest of the (C) program a plain C interface.
 *
 * tone() uses Timer2. That disables analogWrite() on pins 3 and 11;
 * pin 3 is a button input here, so nothing is lost.
 */
#include <Arduino.h>
#include "config.h"
#include "hal_buzzer.h"

void hal_buzzer_init(void)
{
    pinMode(PIN_BUZZER, OUTPUT);
    noTone(PIN_BUZZER);
}

void hal_buzzer_beep(uint16_t frequency_hz, uint16_t duration_ms)
{
    tone(PIN_BUZZER, frequency_hz, duration_ms);
}

void hal_buzzer_off(void)
{
    noTone(PIN_BUZZER);
}
