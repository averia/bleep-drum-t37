#ifndef __audio_clock_h__
#define __audio_clock_h__
#include <Arduino.h>
// Reloj en milisegundos contado por la interrupcion de audio. En el modulo, millis()
// (Timer0) se paraba despues del arranque; este reloj no depende de el.
extern uint32_t audioMillis();
extern void audioDelay(uint16_t ms);
#endif
