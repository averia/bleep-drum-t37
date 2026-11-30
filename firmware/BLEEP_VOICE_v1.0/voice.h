#ifndef __voice_h__
#define __voice_h__
#include <Arduino.h>

#define MODEL_COUNT 5

// Controles ya filtrados, los rellena ui.cpp
struct Controls {
  uint16_t coarse;   // 0..1023  pot rojo: frecuencia (1 V/oct aproximado con CV)
  uint16_t fine;     // 0..1023  pot azul: afinacion fina, +/-1 semitono
  uint16_t cutoff;   // 0..1023  pot verde: frecuencia de corte
  uint16_t res;      // 0..1023  pot amarillo: resonancia
  uint8_t timbre;    // SHIFT + rojo
  uint8_t decay;     // SHIFT + azul
  uint8_t envAmt;    // SHIFT + verde: envolvente -> corte
  uint8_t volume;    // SHIFT + amarillo
  uint8_t model;     // TAP
  uint8_t wave;      // PLAY
  uint8_t fmode;     // REC: 0 LP, 1 BP, 2 HP
  uint8_t drone;     // pad amarillo
  int8_t octave;     // pads azul / verde
};
extern Controls ctl;

extern const uint8_t WAVE_COUNT[MODEL_COUNT];
extern void voiceUpdate();          // convierte ctl en parametros para la interrupcion
extern void voicePluck();           // dispara la envolvente (jack CLOCK)

#endif
