#ifndef __cv_h__
#define __cv_h__
#include <Arduino.h>
#include "BLEEP_DRUM_gpio.h"
#include "triggers.h"

// cvValues1..4: incremento de fase (pitch) de cada canal, 1..512 (64 = tono original)
extern uint32_t cvValues1;
extern uint32_t cvValues2;
extern uint32_t cvValues3;
extern uint32_t cvValues4;
// volume[]: volumen de cada canal, 0..255. Se ajusta con SHIFT + potenciometro
extern volatile uint8_t volume[4];
extern void updateCVs();

#endif
