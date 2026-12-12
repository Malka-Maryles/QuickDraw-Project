/*
 * hal_analog.h - ADC input: an unconnected noise pin for the random seed.
 */
#ifndef HAL_ANALOG_H
#define HAL_ANALOG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void     hal_analog_init(void);

/* Reading of an unconnected pin - used only to seed the random generator. */
uint16_t hal_analog_read_noise(void);

#ifdef __cplusplus
}
#endif

#endif /* HAL_ANALOG_H */
