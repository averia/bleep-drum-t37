#ifndef __synth_h__
#define __synth_h__
#include <Arduino.h>

// Motor de percusion sintetizada. Canales: 0 kick, 1 caja, 2 hat, 3 tom/bajo
extern void synthTrigger(byte voice, bool rev); // llamar desde el bucle principal
extern void synthUpdate();                      // recalcula el tono a partir de los pots

#endif
