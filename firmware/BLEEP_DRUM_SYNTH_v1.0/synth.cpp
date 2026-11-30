// Percusion sintetizada en tiempo real para ATmega328P + MCP4921
//
//  Kick : seno con barrido de tono descendente y click de ataque (estilo 808, Mutable Instruments Peaks)
//  Caja : dos modos de membrana (1 : 1.59) + ruido paso alto con envolvente propia (Peaks snare)
//  Hat  : 6 osciladores cuadrados (frecuencias de Peaks high_hat), paso alto y VCA de media onda
//  Tom  : tres modos de membrana (1 : 1.593 : 2.136) con caida de tono racional y ataque de ruido
//         (separacion sostenido/ataque de Kirby & Sandler, "Advanced Fourier Decomposition
//         for Realistic Drum Synthesis", DAFx-20)
//
// Cada voz recorre su envolvente con una posicion t (0..65535). En reverse se lee al reves.
// La interrupcion no usa multiplicaciones de 32 bits ni llamadas a funciones.

#pragma GCC optimize ("O2")  // la ISR necesita velocidad
#include <Arduino.h>
#include "audio_clock.h"
#include <util/atomic.h>
#include "synth.h"
#include "tables.h"
#include "cv.h"

// Duracion = 65536 / RATE / 12500 s
#define KICK_RATE  12   // ~440 ms
#define SNARE_RATE 21   // ~250 ms
#define HAT_RATE   58   // ~90 ms
#define TOM_RATE    9   // ~580 ms

// Incrementos de fase base (f * 65536 / 12500)
#define KICK_BASE    262  // 50 Hz
#define SNARE_BASE1  944  // 180 Hz
#define SNARE_BASE2 1500  // 286 Hz
#define TOM_BASE     498  // 95 Hz

// Estado compartido con la ISR
uint8_t vActive[4] = {0, 0, 0, 0};
uint8_t vRev[4] = {0, 0, 0, 0};
uint16_t vT[4] = {0, 0, 0, 0};

uint16_t kickInc = KICK_BASE, kickSweep = KICK_BASE * 3;
uint16_t snInc1 = SNARE_BASE1, snInc2 = SNARE_BASE2;
uint16_t hatInc0 = 2831, hatInc1 = 4194, hatInc2 = 2171, hatInc3 = 3182, hatInc4 = 3880, hatInc5 = 5505;
uint16_t tomInc1 = TOM_BASE, tomInc2 = 793, tomInc3 = 1064, tomBend = TOM_BASE / 2;

// Osciladores y filtros (solo la ISR)
static uint16_t kickPh, snPh1, snPh2, tomPh1, tomPh2, tomPh3;
static uint16_t hatPh0, hatPh1, hatPh2, hatPh3, hatPh4, hatPh5;
static uint16_t lfsr = 0xACE1;
static int8_t snPrev = 0;
static int8_t hatX1 = 0, hatY1 = 0, hatZ1 = 0;

#define LOAD_SINE(ph) ((int8_t)pgm_read_byte(&sineTab[(uint8_t)((ph) >> 8)]))
#define LOAD_EXP(i)   (pgm_read_byte(&expTab[(uint8_t)(i)]))

// (a * b) >> 8 con a de 16 bits y b de 8 bits, usando dos MUL de 8x8
static inline __attribute__((always_inline)) uint16_t mul168(uint16_t a, uint8_t b) {
  return (uint16_t)((uint8_t)(a >> 8) * b) + (uint8_t)(((uint8_t)a * b) >> 8);
}
// muestra con signo * envolvente 0..255
static inline __attribute__((always_inline)) int8_t amp(int8_t s, uint8_t e) {
  return (int8_t)(((int16_t)s * e) >> 8);
}
static inline __attribute__((always_inline)) int8_t sat8(int16_t v) {
  if (v > 127) return 127;
  if (v < -127) return -127;
  return (int8_t)v;
}
// posicion * 2^shift saturada a 255: envolventes mas rapidas a partir de la misma posicion
static inline __attribute__((always_inline)) uint8_t fast(uint8_t p, uint8_t shift) {
  return (p >= (uint8_t)(256 >> shift)) ? 255 : (uint8_t)(p << shift);
}
static inline __attribute__((always_inline)) uint8_t envPos(uint8_t v) {
  uint8_t p = vT[v] >> 8;
  return vRev[v] ? (uint8_t)(255 - p) : p;
}
static inline __attribute__((always_inline)) void advance(uint8_t v, uint8_t rate) {
  uint16_t t = vT[v];
  uint16_t n = t + rate;
  if (n < t) { vActive[v] = 0; n = 0; }
  vT[v] = n;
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
  audioFraction += 1000;                    // 12500 muestras = 1000 ms
  if (audioFraction >= 12500) { audioFraction -= 12500; audioMs++; }
  // ruido: xorshift de 16 bits
  uint16_t r = lfsr;
  r ^= r << 7;
  r ^= r >> 9;
  r ^= r << 8;
  lfsr = r;
  int8_t noise = (int8_t)r;

  int16_t mix = 0;

  if (vActive[0]) {                       // ---- KICK
    uint8_t p = envPos(0);
    kickPh += kickInc + mul168(kickSweep, LOAD_EXP(fast(p, 3)));
    int8_t body = amp(LOAD_SINE(kickPh), LOAD_EXP(p));
    int8_t click = amp(noise, LOAD_EXP(fast(p, 6)));
    int8_t s = sat8((int16_t)body + (click >> 2));
    mix += (int16_t)(s * (int16_t)volume[0]) >> 4;
    advance(0, KICK_RATE);
  }

  if (vActive[1]) {                       // ---- CAJA
    uint8_t p = envPos(1);
    snPh1 += snInc1;
    snPh2 += snInc2;
    int8_t tone = (LOAD_SINE(snPh1) >> 1) + (LOAD_SINE(snPh2) >> 2);
    tone = amp(tone, LOAD_EXP(fast(p, 1)));
    int8_t hp = (noise >> 1) - (snPrev >> 1);
    snPrev = noise;
    int8_t snap = amp(hp, LOAD_EXP(p));
    int8_t s = sat8((int16_t)tone + snap);
    mix += (int16_t)(s * (int16_t)volume[1]) >> 4;
    advance(1, SNARE_RATE);
  }

  if (vActive[2]) {                       // ---- HAT
    uint8_t p = envPos(2);
    hatPh0 += hatInc0; hatPh1 += hatInc1; hatPh2 += hatInc2;
    hatPh3 += hatInc3; hatPh4 += hatInc4; hatPh5 += hatInc5;
    uint8_t n = 0;
    if (hatPh0 & 0x8000) n++;
    if (hatPh1 & 0x8000) n++;
    if (hatPh2 & 0x8000) n++;
    if (hatPh3 & 0x8000) n++;
    if (hatPh4 & 0x8000) n++;
    if (hatPh5 & 0x8000) n++;
    int8_t x = (int8_t)(n * 20) - 60;                 // -60..60
    int8_t y = x - hatX1;                             // paso alto 1
    hatX1 = x;
    int8_t z = sat8(((int16_t)y - hatY1));            // paso alto 2
    hatY1 = y;
    if (z < 0) z = 0;                                 // VCA 808: solo media onda positiva
    int8_t w = z - hatZ1;                             // quita la continua
    hatZ1 = z;
    int8_t s = amp(w, LOAD_EXP(p));
    mix += (int16_t)(s * (int16_t)volume[2]) >> 4;
    advance(2, HAT_RATE);
  }

  if (vActive[3]) {                       // ---- TOM / BAJO
    uint8_t p = envPos(3);
    uint16_t bend = mul168(tomBend, pgm_read_byte(&glideTab[p]));
    tomPh1 += tomInc1 + bend;
    tomPh2 += tomInc2 + bend + (bend >> 1);
    tomPh3 += tomInc3 + (bend << 1);
    int8_t m1 = amp(LOAD_SINE(tomPh1), LOAD_EXP(p));
    int8_t m2 = amp(LOAD_SINE(tomPh2), LOAD_EXP(fast(p, 1)));
    int8_t m3 = amp(LOAD_SINE(tomPh3), LOAD_EXP(fast(p, 2)));
    int8_t hit = amp(noise, LOAD_EXP(fast(p, 4)));    // componente de ataque
    int16_t sum = (int16_t)(m1 - (m1 >> 2)) + (m2 >> 2) + (m3 >> 3) + (hit >> 2);
    int8_t s = sat8(sum);
    mix += (int16_t)(s * (int16_t)volume[3]) >> 4;
    advance(3, TOM_RATE);
  }

  // Mezcla a 12 bits centrada en 2048
  int16_t out = (mix >> 1) + 2048;
  if (out < 0) out = 0;
  if (out > 4095) out = 4095;

  uint16_t dac = 0x7000 | (uint16_t)out;  // BUF=1, ganancia x1, activo
  PORTB &= ~_BV(PB2);                     // CS (pin 10)
  SPDR = (uint8_t)(dac >> 8);             // SPI directo (lo configura initDac)
  loop_until_bit_is_set(SPSR, SPIF);
  SPDR = (uint8_t)dac;
  loop_until_bit_is_set(SPSR, SPIF);
  PORTB |= _BV(PB2);
}

void synthTrigger(byte voice, bool rev) {
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    vT[voice] = 0;
    vRev[voice] = rev;
    vActive[voice] = 1;
    // fases a cero para que cada golpe empiece igual
    if (voice == 0) kickPh = 0;
    if (voice == 1) { snPh1 = 0; snPh2 = 0; }
    if (voice == 3) { tomPh1 = 0; tomPh2 = 0; tomPh3 = 0; }
  }
}

// pot (cv 1..512, 64 = tono central) -> factor k/64, de x0.75 a x5.7
static uint16_t scaled(uint16_t base, uint16_t cv) {
  uint16_t factor = (uint16_t)(((uint32_t)(cv + 32) * 171) >> 8);
  if (factor < 48) factor = 48;   // tope grave x0.75: por debajo el bombo y el tom casi no se oyen
  return (uint16_t)(((uint32_t)base * factor) >> 6);
}

void synthUpdate() {
  static uint16_t last[4] = {0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF};
  uint16_t cv0 = cvValues1, cv1 = cvValues2, cv2 = cvValues3, cv3 = cvValues4;

  if (cv0 != last[0]) {
    last[0] = cv0;
    uint16_t a = scaled(KICK_BASE, cv0);
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { kickInc = a; kickSweep = a * 3; }
  }
  if (cv1 != last[1]) {
    last[1] = cv1;
    uint16_t a = scaled(SNARE_BASE1, cv1), b = scaled(SNARE_BASE2, cv1);
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { snInc1 = a; snInc2 = b; }
  }
  if (cv2 != last[2]) {
    last[2] = cv2;
    uint16_t a = scaled(2831, cv2), b = scaled(4194, cv2), c = scaled(2171, cv2);
    uint16_t d = scaled(3182, cv2), e = scaled(3880, cv2), f = scaled(5505, cv2);
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { hatInc0 = a; hatInc1 = b; hatInc2 = c; hatInc3 = d; hatInc4 = e; hatInc5 = f; }
  }
  if (cv3 != last[3]) {
    last[3] = cv3;
    uint16_t a = scaled(TOM_BASE, cv3), b = scaled(793, cv3), c = scaled(1064, cv3);
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) { tomInc1 = a; tomInc2 = b; tomInc3 = c; tomBend = a >> 1; }
  }
}
