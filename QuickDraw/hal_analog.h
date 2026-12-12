/*
 * hal_analog.h - ADC inputs: the difficulty potentiometer and a noise pin.
 */
#ifndef HAL_ANALOG_H
#define HAL_ANALOG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void     hal_analog_init(void);

/* Potentiometer position, 0..1023. */
uint16_t hal_analog_read_pot(void);

/* Reading of an unconnected pin - used only to seed the random generator. */
uint16_t hal_analog_read_noise(void);

#ifdef __cplusplus
}
#endif

#endif /* HAL_ANALOG_H */
