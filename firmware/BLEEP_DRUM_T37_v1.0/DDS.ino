int kick_sample, snare_sample, hat_sample, bass_sample;
int sample_sum;

// Lee una muestra de la tabla en PROGMEM (valor con signo, centrado en 0).
// Devuelve 0 si el canal no esta sonando (evita offset DC y lecturas inutiles).
// rev: reproduce al reves (canal disparado con SHIFT). vol: volumen del canal (0..255).
// Se limita al rango valido de la tabla: nunca lee fuera de ella.
static inline int readSample(const char *table, int length, int index, bool active, bool rev, uint8_t vol) {
  if (!active) return 0;
  int last = length - 2;
  if (rev) index = last - index;
  if (index < 0) index = 0;
  if (index > last) index = last;
  return (((int)pgm_read_byte(table + index) - 127) * vol) >> 8;  // volumen 0..255
}

// Avanza un canal: acumulador de fase (pitch = CV) -> indice de la tabla.
#define ADVANCE(trig, acc, idx, cv, len)  \
  if (trig) {                             \
    acc += cv;                            \
    idx = (acc >> 6);                     \
    if (idx >= (len) - 2) {               \
      trig = 0;                           \
      idx = 0;                            \
      acc = 0;                            \
    }                                     \
  }

// Frecuencia de muestreo: 16 MHz / 32 / (OCR2A+1) = 12.2 kHz
#include <util/atomic.h>
#include "audio_clock.h"

static volatile uint32_t audioMs = 0;
static uint16_t audioFraction = 0;

uint32_t audioMillis() {
  uint32_t value;
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { value = audioMs; }
  return value;
}

void audioDelay(uint16_t ms) {
  uint32_t start = audioMillis();
  while (audioMillis() - start < ms) {}
}

ISR(TIMER2_COMPA_vect) {
  audioFraction += 1000;                    // 12195 muestras = 1000 ms
  if (audioFraction >= 12195) { audioFraction -= 12195; audioMs++; }

  kick_sample = readSample(kick_table, kick_length, indexKick, isTriggered1, reverse[0], volume[0]);
  snare_sample = readSample(snare_table, snare_length, indexSnare, isTriggered2, reverse[1], volume[1]);
  hat_sample = readSample(hat_table, hat_length, indexHat, isTriggered3, reverse[2], volume[2]);
  bass_sample = readSample(bass_table, bass_length, indexClap, isTriggered4, reverse[3], volume[3]);

  ADVANCE(isTriggered1, accKick, indexKick, cvValues1, kick_length)
  ADVANCE(isTriggered2, accSnare, indexSnare, cvValues2, snare_length)
  ADVANCE(isTriggered3, accHat, indexHat, cvValues3, hat_length)
  ADVANCE(isTriggered4, accClap, indexClap, cvValues4, bass_length)

  // Mezcla: suma con signo, escalada y desplazada al centro del DAC (128).
  sample_sum = snare_sample + kick_sample + hat_sample + bass_sample;
  byte sample_out = constrain((sample_sum >> 1) + 128, 0, 255);

  // MCP4921: 0 | BUF=1 | GA=1 (x1) | SHDN=1 | 12 bits de dato (8 bits << 4)
  uint16_t dac_out = (1 << 14) | (1 << 13) | (1 << 12) | (sample_out << 4);
  PORTB &= ~_BV(PB2); // CS (pin 10) a nivel bajo
  SPI.transfer(dac_out >> 8);
  SPI.transfer(dac_out & 255);
  PORTB |= _BV(PB2);  // CS a nivel alto

  ///////////////////////////////////////////////////////////////////////////////
  ///////////////////////////////////////////////////////////////////////////////

  // if (playmode == 0) {
  //   indexSnare = (index3 - snare_length) * -1;
  //   indexkick = (index4 - kick_length) * -1;
  //   indexHat = (index - hat_length) * -1;
  //   indexClap = (index2 - bass_length) * -1;
  //   index2vr = (index_freq_1 - tick_length) * -1;
  //   index4vr = (index_freq_2 - bass_length) * -1;

  // }

  // if (B1_latch == 1) {
  //   accumulator += pot1;

  //   index = (accumulator >> (6));
  //   if (index > tick_length) {

  //     index = 0;
  //     accumulator = 0;
  //     B1_latch = 0;
  //   }
  // }

  // if (B2_latch == 1) {

  //   accumulator2 += pot2;
  //   index2 = (accumulator2 >> (6));
  //   if (index2 > bass_length) {

  //     index2 = 0;
  //     accumulator2 = 0;
  //     B2_latch = 0;
  //   }
  // }

  // if (B3_latch == 1) {

  //   index3 = (accumulator3 >> 6);
  //   if (index3 > snare_length) {

  //     index3 = 0;
  //     accumulator3 += pot3;
  //     B3_latch = 0;
  //   }
  // }

  // if (B4_latch == 1) {

  //   // index4b=(accumulator4 >> (6));
  //   index4 = (accumulator4 >> (6));
  //   if (index4 > kick_length) {

  //     index4 = 0;
  //     accumulator4 += pot4;
  //     B4_latch = 0;
  //   }
  // }

  // accu_freq_1 += kf;
  // index_freq_1 = (accu_freq_1 >> (6));
  // if (B1_seq_trigger == 1 && tiggertempo == 0) {
  //   kf = B1_freq_sequence[loopstepf + banko];
  //   kfe = kf;
  // }

  // if (B1_seq_trigger == 1 && tiggertempo == 1) {
  //   kf = B1_freq_sequence[loopstep + banko];
  //   kfe = kf;
  // }

  // if (index_freq_1 > tick_length) {
  //   kf = 0;
  //   index_freq_1 = 0;
  //   accu_freq_1 = 0;
  //   B1_seq_latch = 0;
  // }


  // accu_freq_2 += pf;
  // index_freq_2 = (accu_freq_2 >> (6));

  // if (B2_seq_trigger == 1 && tiggertempo == 0) {
  //   pf = B2_freq_sequence[loopstepf + banko];
  // }

  // if (B2_seq_trigger == 1 && tiggertempo == 1) {
  //   pf = B2_freq_sequence[loopstep + banko];
  // }
  // if (index_freq_2 > bass_length) {
  //   pf = 0;
  //   index_freq_2 = 0;
  //   accu_freq_2 = 0;
  //   B2_seq_latch = 0;
  // }


  // if (noise_mode == 1) {
  //   accumulator5 += (pot3);
  //   // index4b=(accumulator4 >> (6));
  //   index5 = (accumulator5 >> (6));
  //   if (index5 > pot4) {
  //     index5 = 0;
  //     accumulator5 = 0;
  //   }
  // }
}


