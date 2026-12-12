/*
 * hal_analog.c - ADC reads (10 bit, about 110 microseconds each).
 */
#include <Arduino.h>
#include "config.h"
#include "hal_analog.h"

void hal_analog_init(void)
{
    pinMode(PIN_POT, INPUT);
    pinMode(PIN_RANDOM_NOISE, INPUT);
}

uint16_t hal_analog_read_pot(void)
{
    return (uint16_t)analogRead(PIN_POT);
}

uint16_t hal_analog_read_noise(void)
{
    return (uint16_t)analogRead(PIN_RANDOM_NOISE);
}
