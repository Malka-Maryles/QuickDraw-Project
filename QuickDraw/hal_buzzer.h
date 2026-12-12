/*
 * hal_buzzer.h - passive buzzer driven by a PWM square wave (tone()).
 */
#ifndef HAL_BUZZER_H
#define HAL_BUZZER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void hal_buzzer_init(void);

/* Starts a tone and returns at once; the timer stops it after duration_ms. */
void hal_buzzer_beep(uint16_t frequency_hz, uint16_t duration_ms);

void hal_buzzer_off(void);

#ifdef __cplusplus
}
#endif

#endif /* HAL_BUZZER_H */
