// BLEEP VOICE: oscilador + filtro multimodo para ATmega328P + MCP4921
//
// Modelos (TAP) y ondas (PLAY), con ideas tomadas de Mutable Instruments Plaits:
//   0 ANALOG : seno, triangulo, sierra, pulso (PWM), sierra + sub, dos sierras desafinadas
//   1 FM     : dos operadores, ratio 1, 2, 3, 0.5, 3.5, 7  (indice reducido en agudos)
//   2 FOLD   : seno, triangulo y seno+octava a traves de un plegador de onda
//   3 ACORDE : tres sierras: enjambre, octavas, quinta, mayor, menor, sus4
//   4 RUIDO  : blanco, a reloj, metalico, polvo
//
// Sierra, pulso y acordes usan tablas de banda limitada (una por octava).
// Filtro de estado variable (Chamberlin) ejecutado dos veces por muestra.

#pragma GCC optimize ("O2")
#include <Arduino.h>
#include "audio_clock.h"
#include <util/atomic.h>
#include "voice.h"
#include "tables.h"

Controls ctl = {512, 512, 800, 200, 96, 120, 96, 255, 0, 2, 0, 1, 0};
const uint8_t WAVE_COUNT[MODEL_COUNT] = {6, 6, 3, 6, 4};
static const uint8_t OSC_BASE[MODEL_COUNT] = {0, 6, 12, 15, 21};

// ---- parametros que lee la interrupcion (se escriben en bloque atomico) ----
uint8_t pOsc = 2, pTimbre = 96, pCut = 200, pDamp = 200, pInGain = 230, pEnvAmt = 96, pDecK = 20, pVol = 255, pDrone = 1, pFmode = 0;
__uint24 pInc1 = 70225UL, pInc2 = 70225UL, pInc3 = 70225UL;
uint16_t pSaw = 0;                       // direccion en flash de la tabla de sierra activa
volatile uint8_t pPluck = 0;

// ---- estado de la interrupcion ----
__uint24 ph1, ph2, ph3;
uint16_t lfsr = 0xACE1, env = 0, fCoef = 3000;
int16_t fLp = 0, fBp = 0;
uint8_t tickCount = 0, attacking = 0, lastGate = 0, lastRst = 1, ampNow = 255;
int8_t held = 0;

// ---- aritmetica ----
static inline __attribute__((always_inline)) int8_t amp8(int8_t s, uint8_t g) {
  return (int8_t)(((int16_t)s * g) >> 8);
}
// (a * b) >> 8, a con signo de 16 bits, b sin signo de 8
static inline __attribute__((always_inline)) int16_t mulS16U8(int16_t a, uint8_t b) {
  return (int16_t)((int8_t)(a >> 8) * (int16_t)b) + (int16_t)(uint8_t)(((uint16_t)(uint8_t)a * b) >> 8);
}
// (a * b) >> 16, a con signo, b sin signo
static inline __attribute__((always_inline)) int16_t mulS16U16(int16_t a, uint16_t b) {
  int16_t result;
  uint8_t zero, r16, r17, r19;
  asm volatile(
    "clr %[z]            \n\t"
    "mul %A[a], %A[b]    \n\t"
    "mov %[r17], r1      \n\t"
    "mulsu %B[a], %B[b]  \n\t"
    "movw %A[res], r0    \n\t"
    "mulsu %B[a], %A[b]  \n\t"
    "sbc %[r19], %[r19]  \n\t"
    "add %[r17], r0      \n\t"
    "adc %A[res], r1     \n\t"
    "adc %B[res], %[r19] \n\t"
    "mul %B[b], %A[a]    \n\t"
    "add %[r17], r0      \n\t"
    "adc %A[res], r1     \n\t"
    "adc %B[res], %[z]   \n\t"
    "clr r1              \n\t"
    : [res] "=&r" (result), [z] "=&r" (zero), [r17] "=&r" (r17), [r19] "=&r" (r19)
    : [a] "a" (a), [b] "a" (b));
  return result;
}
static inline __attribute__((always_inline)) int16_t satAdd(int16_t a, int16_t b) {
  int16_t r;
  if (__builtin_add_overflow(a, b, &r)) r = (b < 0) ? -32767 : 32767;
  return r;
}
static inline __attribute__((always_inline)) int16_t satSub(int16_t a, int16_t b) {
  int16_t r;
  if (__builtin_sub_overflow(a, b, &r)) r = (b < 0) ? 32767 : -32767;
  return r;
}

#define SINE(i)  ((int8_t)pgm_read_byte(&sineTab[(uint8_t)(i)]))
#define SAW(i)   ((int8_t)pgm_read_byte(pSaw + (uint8_t)(i)))
#define TOP(ph)  ((uint8_t)((ph) >> 16))
static inline __attribute__((always_inline)) int8_t triangle(uint8_t i) {
  return (i < 128) ? (int8_t)((int16_t)i * 2 - 128) : (int8_t)(382 - (int16_t)i * 2);
}
static inline __attribute__((always_inline)) uint16_t noiseNext() {
  uint16_t r = lfsr;
  r ^= r << 7;
  r ^= r >> 9;
  r ^= r << 8;
  lfsr = r;
  return r;
}

static inline __attribute__((always_inline)) int8_t oscillator() {
  uint8_t osc = pOsc;
  __uint24 before2 = ph2;
  ph1 += pInc1;
  ph2 += pInc2;
  uint8_t a = TOP(ph1);

  if (osc < 6) {                                          // ---- ANALOG
    if (osc == 0) return SINE(a);
    if (osc == 1) return triangle(a);
    if (osc == 2) return SAW(a);
    if (osc == 3) {                                       // pulso = diferencia de dos sierras (50 % .. 5 %)
      uint8_t width = 128 - (uint8_t)(((uint16_t)pTimbre * 115) >> 8);
      return (int8_t)(((int16_t)SAW(a) - SAW(a + width)) >> 1);
    }
    if (osc == 4) return (int8_t)((SAW(a) >> 1) + amp8((TOP(ph2) & 0x80) ? -63 : 63, pTimbre));
    return (int8_t)((SAW(a) >> 1) + (SAW(TOP(ph2)) >> 1));
  }
  if (osc < 12) {                                         // ---- FM
    int16_t mod = (int16_t)SINE(TOP(ph2)) * pTimbre;
    uint16_t p = (uint16_t)(ph1 >> 8) + (uint16_t)(mod << 1);
    return SINE(p >> 8);
  }
  if (osc < 15) {                                         // ---- FOLD
    int8_t src;
    if (osc == 12) src = SINE(a);
    else if (osc == 13) src = triangle(a);
    else src = (int8_t)((SINE(a) >> 1) + (SINE(a << 1) >> 1));
    int16_t x = ((int16_t)src * pTimbre) >> 5;            // pTimbre aqui es la ganancia
    return SINE((uint8_t)x);
  }
  if (osc < 21) {                                         // ---- ACORDE (tres sierras)
    ph3 += pInc3;
    return (int8_t)((SAW(a) >> 1) + (SAW(TOP(ph2)) >> 2) + (SAW(TOP(ph3)) >> 2));
  }
  if (osc == 21) return (int8_t)noiseNext();              // ---- RUIDO blanco
  if (osc == 22) {                                        // a reloj: valor nuevo al dar la vuelta ph2
    if (ph2 < before2) held = (int8_t)noiseNext();
    return held;
  }
  if (osc == 23) {                                        // metalico: XOR de tres cuadradas
    ph3 += pInc3;
    return ((a ^ TOP(ph2) ^ TOP(ph3)) & 0x80) ? 100 : -100;
  }
  uint16_t r = noiseNext();                               // polvo: impulsos aleatorios
  return ((uint8_t)(r >> 8) <= (uint8_t)(pTimbre >> 4)) ? (int8_t)r : 0;
}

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
  audioFraction += 1000;                    // 15625 muestras = 1000 ms
  if (audioFraction >= 15625) { audioFraction -= 15625; audioMs++; }
  // RESET: sincronismo duro (el transistor invierte la senal de entrada)
  uint8_t rst = (PINB & _BV(PB4)) ? 1 : 0;
  if (lastRst && !rst) { ph1 = 0; ph2 = 0; ph3 = 0; }
  lastRst = rst;

  // Pad / gate rojo (PC3, activo a nivel bajo) y jack CLOCK
  uint8_t gate = (PINC & _BV(PC3)) ? 0 : 1;
  if (gate && !lastGate) attacking = 1;
  lastGate = gate;
  if (pPluck) { pPluck = 0; attacking = 1; }

  // tareas lentas repartidas: una por muestra
  uint8_t slot = ++tickCount & 3;
  if (slot == 0) {                                        // envolvente
    if (attacking) {
      if (env >= 65535u - 4096u) { env = 65535u; attacking = 0; }
      else env += 4096;
    } else if (gate) {
      env = 65535u;
    } else if (env) {
      uint16_t d = (uint16_t)(((uint16_t)(uint8_t)(env >> 8) * pDecK) >> 6) + 1;
      env = (env > d) ? env - d : 0;
    }
  } else if (slot == 1) {                                 // corte del filtro
    uint16_t idx = pCut + (uint8_t)(((uint16_t)(uint8_t)(env >> 8) * pEnvAmt) >> 8);
    if (idx > 255) idx = 255;
    fCoef = pgm_read_word(&fTab[idx]);
  } else if (slot == 2) {                                 // amplificador
    ampNow = pDrone ? pVol : (uint8_t)(((uint16_t)(uint8_t)(env >> 8) * pVol) >> 8);
  }

  // oscilador -> filtro
  int16_t in = ((int16_t)oscillator() * pInGain) >> 3;
  int16_t lp = fLp, bp = fBp, hp;
  uint16_t f = fCoef;
  lp = satAdd(lp, mulS16U16(bp, f));
  hp = satSub(satSub(in, lp), mulS16U8(bp, pDamp));
  bp = satAdd(bp, mulS16U16(hp, f));
  lp = satAdd(lp, mulS16U16(bp, f));
  hp = satSub(satSub(in, lp), mulS16U8(bp, pDamp));
  bp = satAdd(bp, mulS16U16(hp, f));
  fLp = lp;
  fBp = bp;

  int16_t y = (pFmode == 0) ? lp : (pFmode == 1) ? bp : hp;
  int16_t out = (mulS16U8(y, ampNow) >> 1) + 2048;
  if (out < 0) out = 0;
  if (out > 4095) out = 4095;

  uint16_t dac = 0x7000 | (uint16_t)out;
  PORTB &= ~_BV(PB2);                                     // CS (pin 10)
  SPDR = (uint8_t)(dac >> 8);
  loop_until_bit_is_set(SPSR, SPIF);
  SPDR = (uint8_t)dac;
  loop_until_bit_is_set(SPSR, SPIF);
  PORTB |= _BV(PB2);
}

void voicePluck() {
  pPluck = 1;
}

// incremento de fase para una altura en unidades de 1/1024 de octava (0 = 8,18 Hz)
static uint32_t pitchToInc(int16_t pitch) {
  if (pitch < 0) pitch = 0;
  uint8_t octave = pitch >> 10;
  uint16_t frac = pitch & 1023;
  uint16_t i = frac >> 2;
  uint16_t a = pgm_read_word(&expTab[i]), b = pgm_read_word(&expTab[i + 1]);
  uint16_t m = a + (((b - a) * (frac & 3)) >> 2);        // 32768..65535 = 1..2
  uint32_t inc = ((uint32_t)INC_BASE * m) >> 15;
  inc <<= octave;
  return (inc > INC_MAX) ? INC_MAX : inc;
}

static uint32_t limitInc(uint32_t inc) {
  return (inc > INC_MAX) ? INC_MAX : inc;
}

// relacion en Q10 (1024 = 1.0)
static uint32_t times(uint32_t inc, uint16_t ratio) {
  return limitInc((inc >> 4) * ratio >> 6);
}

// reduce un parametro de 0..255 en notas agudas (como "hf_taming" / "Tame" en Plaits)
static uint8_t tame(uint8_t amount, uint32_t inc) {
  const uint32_t lo = INC_MAX / 8, hi = INC_MAX / 2;
  if (inc <= lo) return amount;
  if (inc >= hi) return 0;
  return (uint8_t)(((uint32_t)amount * ((hi - inc) >> 8)) / ((hi - lo) >> 8));
}

void voiceUpdate() {
  uint8_t model = ctl.model < MODEL_COUNT ? ctl.model : 0;
  uint8_t wave = ctl.wave < WAVE_COUNT[model] ? ctl.wave : 0;
  uint8_t osc = OSC_BASE[model] + wave;

  // 102,3 pasos de ADC por voltio en el nodo CV+pot  ->  coarse * 10 = 1 V/oct aprox.
  int16_t fine = (int16_t)ctl.fine - 512;
  if (fine > 10) fine -= 10; else if (fine < -10) fine += 10; else fine = 0;   // zona muerta central
  int16_t pitch = (int16_t)(ctl.coarse * 10) + fine / 6 + ctl.octave * 1024;
  uint32_t inc1 = pitchToInc(pitch), inc2 = inc1, inc3 = inc1;
  uint32_t top = inc1;                                    // la voz mas aguda elige la tabla
  uint8_t timbre = ctl.timbre;

  if (osc == 3) {
    // pulso: el timbre estrecha el ancho desde el 50 %
  } else if (osc == 4) {
    inc2 = inc1 >> 1;
  } else if (osc == 5) {
    inc2 = limitInc(inc1 + (((inc1 >> 8) * timbre) >> 6));
    top = inc2;
  } else if (model == 1) {
    static const uint16_t FM_RATIO[6] = {1024, 2048, 3072, 512, 3584, 7168};
    inc2 = times(inc1, FM_RATIO[wave]);
    timbre = tame(timbre, inc2 > inc1 ? inc2 : inc1);
  } else if (model == 2) {
    timbre = 16 + tame((uint8_t)(((uint16_t)timbre * 239) >> 8), inc1);       // ganancia del plegador
  } else if (model == 3) {
    static const uint16_t CHORD2[6] = {1024, 2048, 1534, 1290, 1218, 1367};
    static const uint16_t CHORD3[6] = {1024, 512, 2048, 1534, 1534, 1534};
    uint32_t det = ((inc1 >> 8) * timbre) >> (wave == 0 ? 5 : 8);
    inc2 = limitInc(times(inc1, CHORD2[wave]) + det);
    inc3 = times(inc1, CHORD3[wave]);
    inc3 = inc3 > det ? inc3 - det : inc3;
    top = inc2 > inc3 ? inc2 : inc3;
    if (inc1 > top) top = inc1;
  } else if (model == 4) {
    inc2 = limitInc(inc1 << 3);                           // reloj del ruido
    if (wave == 2) {                                      // metalico: relaciones no enteras
      inc2 = times(inc1, 1519);
      inc3 = times(inc1, 2140);
    }
  }

  // tabla de sierra con tantos armonicos como quepan por debajo de Nyquist
  uint8_t band = 0;
  uint16_t harmonics = 128;
  while (band < SAW_BANDS - 1 && top * harmonics > 0x800000UL) { band++; harmonics >>= 1; }

  uint8_t res = ctl.res >> 2;
  uint8_t damp = pgm_read_byte(&dampTab[res]);
  uint8_t gain = 255 - (uint8_t)(((uint16_t)res * 3) >> 2);  // deja margen cuando hay resonancia
  uint8_t decK = pgm_read_byte(&decayTab[ctl.decay]);
  uint16_t saw = (uint16_t)&sawTab[band][0];

  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    pOsc = osc; pTimbre = timbre;
    pInc1 = inc1; pInc2 = inc2; pInc3 = inc3;
    pSaw = saw;
    pCut = ctl.cutoff >> 2; pDamp = damp; pInGain = gain;
    pEnvAmt = ctl.envAmt; pDecK = decK; pVol = ctl.volume;
    pDrone = ctl.drone; pFmode = ctl.fmode;
  }
}
