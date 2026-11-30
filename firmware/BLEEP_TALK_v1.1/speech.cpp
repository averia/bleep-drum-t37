// v1.1, menos ruido:
//   * sintesis interna en 16 bits (v1.0 redondeaba a 8 bits en cada paso)
//   * los volumenes cambian poco a poco, muestra a muestra, en lugar de a saltos cada 5 ms
//   * el DAC se actualiza al principio de la interrupcion, siempre en el mismo instante
//   * salida a 27,8 kHz con interpolacion: atenua las frecuencias imagen
//
// BLEEP TALK: sintetizador de voz al estilo del SpeakJet para ATmega328P + MCP4921
//
// Interpreta los codigos del SpeakJet (pausas, comandos, alofonos 128..199 y efectos 200..254,
// numeracion segun SpeakJet.h de M. McCauley) con su propio sintetizador: tres osciladores de
// formante reiniciados en cada periodo del tono, ruido en banda y el filtro resonante del modulo.
// No es el algoritmo del chip original: suena parecido en caracter, no identico.
//
// Extension propia: 32 = separador de silaba y 33 = separador de palabra (reservados en el chip).

#pragma GCC optimize ("O2")
#include <Arduino.h>
#include "audio_clock.h"
#include <util/atomic.h>
#include <avr/eeprom.h>
#include "speech.h"
#include "sj_tables.h"

TalkControls tc = {512, 40, 1023, 150, 128, 128, 128, 255, 0, 0};

// ---------------- parametros de la interrupcion ----------------
uint16_t pPitch = 420, pF1 = 2097, pF2 = 4824, pF3 = 10234, pNoise = 0;
uint8_t pA1 = 0, pA2 = 0, pA3 = 0, pNoiseA = 0, pExc = 0, pDamp = 200, pInGain = 230, pVol = 255, pFmode = 0, pBypass = 1;
uint16_t pCoef = 30000;
volatile uint8_t framesPending = 0, padEdges = 0, resetEdge = 0;

// ---------------- estado de la interrupcion ----------------
uint16_t phPitch, ph1, ph2, ph3, phNoise;
uint16_t lfsr = 0xACE1;
int16_t fLp = 0, fBp = 0;
int8_t noiseLp = 0;
uint8_t frameDiv = 0, lastPads = 0, lastRst = 1;
uint8_t tickCount = 0, rA1 = 0, rA2 = 0, rA3 = 0, rNoise = 0;   // volumenes que se acercan a pA1.. pNoiseA
uint16_t dacNow = 0x7800, dacNext = 0x7800;                     // palabras para el DAC ya calculadas
volatile uint16_t dacMid = 0x7800;

static inline __attribute__((always_inline)) int8_t amp8(int8_t s, uint8_t g) {
  return (int8_t)(((int16_t)s * g) >> 8);
}
static inline __attribute__((always_inline)) int8_t sat8(int16_t v) {
  if (v > 127) return 127;
  if (v < -127) return -127;
  return (int8_t)v;
}
static inline __attribute__((always_inline)) int16_t mulS16U8(int16_t a, uint8_t b) {
  return (int16_t)((int8_t)(a >> 8) * (int16_t)b) + (int16_t)(uint8_t)(((uint16_t)(uint8_t)a * b) >> 8);
}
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
#define SINE(ph) ((int8_t)pgm_read_byte(&sineTab[(uint8_t)((ph) >> 8)]))

#define SINE9(ph) ((int8_t)pgm_read_byte(&sine9Tab[(uint16_t)(ph) >> 7]))

static inline __attribute__((always_inline)) void writeDac(uint16_t word) {
  PORTB &= ~_BV(PB2);
  SPDR = (uint8_t)(word >> 8);
  loop_until_bit_is_set(SPSR, SPIF);
  SPDR = (uint8_t)word;
  loop_until_bit_is_set(SPSR, SPIF);
  PORTB |= _BV(PB2);
}
// acerca value a target como mucho up (subiendo) o down (bajando)
static inline __attribute__((always_inline)) uint8_t ramp(uint8_t value, uint8_t target, uint8_t up, uint8_t down) {
  if (value < target) return ((uint8_t)(target - value) > up) ? value + up : target;
  if (value > target) return ((uint8_t)(value - target) > down) ? value - down : target;
  return value;
}

// muestra intermedia, a mitad de periodo
ISR(TIMER2_COMPB_vect) {
  writeDac(dacMid);
}

static volatile uint32_t audioMs = 0;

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
  // 1) salida: lo calculado antes sale ya, siempre con el mismo retraso
  uint16_t word = dacNow;
  writeDac(word);
  uint16_t following = dacNext;
  dacMid = (word + following) >> 1;          // los 4 bits de control coinciden, se pueden promediar
  dacNow = following;
  // 2) se permite la interrupcion B, pero no que esta se vuelva a llamar a si misma
  TIMSK2 = _BV(OCIE2B);
  sei();

  // tareas lentas repartidas entre cuatro muestras
  uint8_t slot = ++tickCount & 3;
  if (slot == 0) {                           // pads/gates en PC2..PC5, activos a nivel bajo
    uint8_t pads = (uint8_t)(~PINC) & 0x3C;
    uint8_t edges = pads & (uint8_t)~lastPads;
    lastPads = pads;
    if (edges) padEdges |= edges;
  } else if (slot == 1) {                    // jack RESET en PB4
    uint8_t rst = (PINB & _BV(PB4)) ? 1 : 0;
    if (lastRst && !rst) resetEdge = 1;
    lastRst = rst;
  } else if (slot == 2) {
    rA1 = ramp(rA1, pA1, 4, 4);
    rA2 = ramp(rA2, pA2, 4, 4);
  } else {
    rA3 = ramp(rA3, pA3, 4, 4);
    rNoise = ramp(rNoise, pNoiseA, 32, 4);   // las explosiones siguen atacando deprisa
  }
  if (++frameDiv >= 69) { frameDiv = 0; framesPending++; audioMs += 5; }   // 4,97 ms

  uint16_t r = lfsr;
  r ^= r << 7;
  r ^= r >> 9;
  r ^= r << 8;
  lfsr = r;

  // excitacion: cada periodo del tono reinicia los tres formantes
  uint8_t exc = pExc;
  uint16_t before = phPitch;
  phPitch += pPitch;
  bool restart = phPitch < before;
  if (exc == 1) restart = false;                              // tonos libres (pitidos, DTMF)
  else if (exc == 3) restart = (uint8_t)(r >> 8) < 24;        // susurro: fase aleatoria
  if (restart) { ph1 = 0; ph2 = 0; ph3 = 0; }
  else { ph1 += pF1; ph2 += pF2; ph3 += pF3; }

  uint8_t t = phPitch >> 8;
  uint8_t w;
  if (exc == 0) w = pgm_read_byte(&winTab[phPitch >> 6]);     // pulso natural (tabla de 1024)
  else if (exc == 2) w = (t < 128) ? 220 : 0;                 // robot
  else if (exc == 4) w = (t < 128) ? (uint8_t)(t << 1) : (uint8_t)((uint8_t)(255 - t) << 1);   // SpeakJet
  else w = (exc == 3) ? 170 : 255;

  // en 16 bits: la escala es 128 veces la de v1.0
  int16_t sum = ((int16_t)(SINE9(ph1) * (int16_t)rA1) >> 1) + ((int16_t)(SINE9(ph2) * (int16_t)rA2) >> 1)
              + ((int16_t)(SINE9(ph3) * (int16_t)rA3) >> 1);
  int16_t voiced = mulS16U8(sum, w);

  // ruido en banda: ruido suavizado desplazado a la frecuencia de la consonante
  noiseLp = (int8_t)(noiseLp - (noiseLp >> 2) + ((int8_t)r >> 2));
  phNoise += pNoise;
  int8_t band = sat8((int16_t)((int16_t)noiseLp * SINE(phNoise)) >> 6);
  int16_t s = satAdd(voiced, (int16_t)(band * (int16_t)rNoise) >> 1);

  // filtro de estado variable, dos pasadas por muestra
  int16_t in = mulS16U8(s, pInGain) >> 2;
  int16_t lp = fLp, bp = fBp, hp;
  uint16_t f = pCoef;
  lp = satAdd(lp, mulS16U16(bp, f));
  hp = satSub(satSub(in, lp), mulS16U8(bp, pDamp));
  bp = satAdd(bp, mulS16U16(hp, f));
  lp = satAdd(lp, mulS16U16(bp, f));
  hp = satSub(satSub(in, lp), mulS16U8(bp, pDamp));
  bp = satAdd(bp, mulS16U16(hp, f));
  fLp = lp;
  fBp = bp;

  int16_t y = pBypass ? (s >> 2) : (pFmode == 0) ? lp : (pFmode == 1) ? bp : hp;
  int16_t out = (mulS16U8(y, pVol) >> 1) + 2048;
  if (out < 0) out = 0;
  if (out > 4095) out = 4095;

  cli();
  dacNext = 0x7000 | (uint16_t)out;
  TIMSK2 = _BV(OCIE2A) | _BV(OCIE2B);
}

// ================= interprete de codigos SpeakJet =================
uint8_t phraseCount = 0;
static uint16_t phraseStart[MAX_PHRASES];
static uint8_t fromEeprom = 0;

static uint8_t readByte(uint16_t addr) {
  if (fromEeprom) return eeprom_read_byte((const uint8_t *)addr);
  return pgm_read_byte(&defaultImage[addr]);
}

// los comandos 20..30 llevan un octeto de argumento, que puede valer cualquier cosa
static uint8_t hasArgument(uint8_t c) {
  return c >= 20 && c <= 30 && c != 27;
}

static bool imageIsValid() {
  if (readByte(0) != 'S' || readByte(1) != 'J' || readByte(2) != 1) return false;
  uint8_t n = readByte(3);
  uint16_t len = readByte(4) | ((uint16_t)readByte(5) << 8);
  if (n == 0 || n > MAX_PHRASES || len == 0 || len > PHRASE_AREA - 8) return false;
  uint8_t sum = 0;
  for (uint16_t i = 0; i < len; ++i) sum += readByte(8 + i);
  return sum == readByte(6);
}

void speechInit() {
  fromEeprom = 1;
  if (!imageIsValid()) fromEeprom = 0;
  uint8_t n = readByte(3);
  uint16_t len = readByte(4) | ((uint16_t)readByte(5) << 8);
  uint16_t addr = 8, end = 8 + len;
  phraseCount = 0;
  while (phraseCount < n && addr < end) {
    phraseStart[phraseCount++] = addr;
    while (addr < end) {
      uint8_t c = readByte(addr++);
      if (c == 255) break;
      if (hasArgument(c)) addr++;
    }
  }
}

// ---- estado del interprete ----
uint8_t playing = 0, hasCursor = 0;
static uint8_t nextPhrase = 0, selected = 0, unitStop = 0;   // unitStop: 0 frase, 33 palabra, 32 silaba
static uint16_t cursor = 0, returnAddr = 0;
static uint16_t framesLeft = 0, framesTotal = 0, closureFrames = 0, spokenFrames = 0;
static Sound current;
static uint8_t lengthNext = 16, stressNext = 0, softNext = 0, repeatNext = 0, repeatLeft = 0, repeatCode = 0;
static uint8_t stressNow = 0, softNow = 0;
static uint8_t cmdVolume = 96, cmdSpeed = 114, cmdPitch = 88, cmdBend = 5;
// valores suavizados
static int16_t curF[3] = {500, 1500, 2500}, curA[3] = {0, 0, 0}, curNoiseA = 0;
static uint16_t curNoiseF = 3000;
static uint8_t voiceType = 0, vibrato = 0;

static void resetCommands() {
  cmdVolume = 96; cmdSpeed = 114; cmdPitch = 88; cmdBend = 5;
}

static void startPhrase(uint8_t p) {
  if (!phraseCount) return;
  if (p >= phraseCount) p = 0;
  cursor = phraseStart[p];
  nextPhrase = (p + 1) % phraseCount;
  playing = 1; hasCursor = 1;
  framesLeft = 0; spokenFrames = 0; returnAddr = 0; repeatLeft = 0;
  lengthNext = 16; stressNext = 0; softNext = 0; repeatNext = 0;
  resetCommands();
}

// avanza el cursor hasta pasar el final de la unidad que se estaba diciendo
static void skipUnit() {
  for (uint16_t guard = 0; guard < PHRASE_AREA; ++guard) {
    uint8_t c = readByte(cursor);
    if (c == 255) { hasCursor = 0; return; }
    cursor++;
    if (c == 33 || (c == 32 && unitStop == 32)) return;
    if (hasArgument(c)) cursor++;
  }
}

void speechTrigger(uint8_t mode) {
  if (!phraseCount) return;
  if (mode == MODE_PHRASE) { unitStop = 0; startPhrase(nextPhrase); }
  else if (mode == MODE_REPEAT) { unitStop = 0; startPhrase(selected); }
  else {
    if (playing && unitStop) skipUnit();                 // llega el pulso antes de acabar la unidad
    unitStop = (mode == MODE_WORD) ? 33 : 32;
    if (!hasCursor) startPhrase(nextPhrase);
    playing = 1; framesLeft = 0; repeatLeft = 0;
  }
}

void speechSay(uint8_t phrase) {
  if (phrase >= phraseCount) return;
  selected = phrase;
  unitStop = 0;
  startPhrase(phrase);
}

void speechStop() {
  playing = 0; hasCursor = 0; framesLeft = 0;
}

void speechReset() {
  speechStop();
  nextPhrase = 0; selected = 0;
}

static uint16_t scaleDuration(uint16_t frames) {
  uint8_t factor = 128 - (uint8_t)(((uint16_t)tc.speed * 96) >> 8);   // 64 = normal
  uint16_t n = (uint16_t)(((uint32_t)frames * factor) >> 6);
  n = (uint16_t)(((uint32_t)n * 114) / (cmdSpeed < 20 ? 20 : cmdSpeed));
  return n ? n : 1;
}

static void silence(uint16_t frames) {
  memset(&current, 0, sizeof(current));
  framesTotal = framesLeft = scaleDuration(frames);
  closureFrames = 0; stressNow = 0; softNow = 0;
}

static void beginSound(uint8_t code) {
  memcpy_P(&current, &sounds[code - 128], sizeof(Sound));
  uint16_t frames = ((uint16_t)current.dur * lengthNext) >> 4;
  if (stressNext) frames += frames >> 2;
  framesTotal = framesLeft = scaleDuration(frames ? frames : 1);
  closureFrames = (current.flags & SOUND_STOP) ? (framesTotal >> 1) : 0;
  stressNow = stressNext; softNow = softNext;
  lengthNext = 16; stressNext = 0; softNext = 0;
}

static void loadNext() {
  static const uint8_t PAUSE[7] = {0, 20, 40, 140, 6, 12, 18};
  if (repeatLeft) { repeatLeft--; beginSound(repeatCode); return; }
  for (uint8_t guard = 0; guard < 32; ++guard) {
    uint8_t c = readByte(cursor++);
    if (c == 255) {
      if (returnAddr) { cursor = returnAddr; returnAddr = 0; continue; }
      playing = 0; hasCursor = 0; return;
    }
    if (c == 32 || c == 33) {
      if (unitStop && (c == 33 || unitStop == 32)) {
        playing = 0;
        if (readByte(cursor) == 255) hasCursor = 0;
        return;
      }
      continue;
    }
    if (c <= 6) { if (PAUSE[c]) { silence(PAUSE[c]); return; } continue; }
    uint8_t arg = 0;
    if (hasArgument(c)) arg = readByte(cursor++);
    if (c >= 128) {
      if (repeatNext > 1) { repeatLeft = repeatNext - 1; repeatCode = c; }
      repeatNext = 0;
      beginSound(c);
      return;
    }
    switch (c) {
      case 7: lengthNext = 8; break;                     // Fast
      case 8: lengthNext = 24; break;                    // Slow
      case 14: stressNext = 1; break;
      case 15: case 18: softNext = 1; break;             // Relax, Soft
      case 16: playing = 0; return;                      // Wait: sigue con el proximo pulso
      case 20: cmdVolume = arg > 127 ? 127 : arg; break;
      case 21: cmdSpeed = arg > 127 ? 127 : arg; break;
      case 22: cmdPitch = arg; break;
      case 23: cmdBend = arg & 15; break;
      case 26: repeatNext = arg; break;
      case 28: if (arg < phraseCount && !returnAddr) { returnAddr = cursor; cursor = phraseStart[arg]; } break;
      case 29: if (arg < phraseCount) cursor = phraseStart[arg]; break;
      case 30: if (arg) { silence((uint16_t)arg * 2); return; } break;
      case 31: resetCommands(); break;
      default: break;                                    // puertos y codigos no usados
    }
  }
  silence(1);   // demasiados codigos seguidos sin sonido (p. ej. un bucle de GOTO)
}

static uint16_t formantInc(uint16_t hz, uint8_t scale) {
  uint32_t v = (((uint32_t)hz * scale) >> 7) * 4832UL >> 10;   // Hz -> incremento de 16 bits
  return v > 30000 ? 30000 : (uint16_t)v;
}

static void approach(int16_t &value, int16_t target) {
  value += (target - value) >> 1;
}

void speechFrame() {
  if (playing && !framesLeft) loadNext();

  uint16_t f[3] = {(uint16_t)curF[0], (uint16_t)curF[1], (uint16_t)curF[2]};
  uint16_t a[3] = {0, 0, 0}, noiseA = 0;
  uint8_t tone = 0, active = 0;

  if (playing && framesLeft) {
    active = 1;
    uint16_t t = framesTotal - framesLeft;
    framesLeft--;
    if (spokenFrames < 400) spokenFrames++;
    if (current.a1 || current.noiseA) {                  // no es una pausa
      f[0] = current.f1; f[1] = current.f2; f[2] = current.f3;
      if (current.flags & SOUND_GLIDE) {                 // se mantiene, desliza entre el 30 % y el 80 %
        int16_t k = ((int16_t)(((uint32_t)t << 8) / framesTotal) - 77) * 2;
        if (k < 0) k = 0;
        if (k > 256) k = 256;
        f[0] += (int16_t)(((int32_t)((int16_t)current.g1 - (int16_t)current.f1) * k) >> 8);
        f[1] += (int16_t)(((int32_t)((int16_t)current.g2 - (int16_t)current.f2) * k) >> 8);
        f[2] += (int16_t)(((int32_t)((int16_t)current.g3 - (int16_t)current.f3) * k) >> 8);
      }
      a[0] = current.a1; a[1] = current.a2; a[2] = current.a3;
      noiseA = current.noiseA;
      if (current.noiseA) curNoiseF = (uint16_t)current.noiseF * 40;
      if (t < closureFrames) {                           // cierre de la oclusiva
        noiseA = 0;
        if (a[0]) { a[0] = 45; a[1] = 0; a[2] = 0; f[0] = 220; }
      }
      if (current.flags & SOUND_PERC) {
        uint16_t level = (uint16_t)(((uint32_t)(framesTotal - t) << 8) / framesTotal);
        for (uint8_t i = 0; i < 3; ++i) a[i] = (a[i] * level) >> 8;
        noiseA = (noiseA * level) >> 8;
      }
      for (uint8_t i = 0; i < 3; ++i) {
        if (stressNow) a[i] += a[i] >> 3;
        if (softNow) a[i] -= a[i] >> 2;
        if (a[i] > 255) a[i] = 255;
      }
      if (softNow) noiseA -= noiseA >> 2;
      tone = current.flags & SOUND_TONE;
    }
  }

  // transiciones suaves entre sonidos (coarticulacion)
  for (uint8_t i = 0; i < 3; ++i) {
    if (tone) { curF[i] = f[i]; curA[i] = a[i]; }
    else { approach(curF[i], (int16_t)f[i]); approach(curA[i], (int16_t)a[i]); }
    if (!active && curA[i] < 3) curA[i] = 0;
  }
  if ((int16_t)noiseA > curNoiseA) curNoiseA = noiseA;   // las explosiones atacan de golpe
  else approach(curNoiseA, (int16_t)noiseA);
  if (!active && curNoiseA < 3) curNoiseA = 0;

  // tipo de voz, con histeresis para que no salte entre dos
  int16_t centre = (int16_t)voiceType * 128 + 64;
  if ((int16_t)tc.voice > centre + 72 || (int16_t)tc.voice < centre - 72) voiceType = tc.voice >> 7;
  uint8_t formant = pgm_read_byte(&voiceTypes[voiceType].formant);
  uint8_t pitchMul = pgm_read_byte(&voiceTypes[voiceType].pitch);
  uint8_t excitation = pgm_read_byte(&voiceTypes[voiceType].excitation);

  uint16_t tract = 96 + (tc.tract >> 2);                           // 96..159, 128 = normal
  uint16_t scale = ((uint16_t)formant * tract) >> 7;
  scale = (uint16_t)(((uint32_t)scale * (uint16_t)(128 + ((int8_t)cmdBend - 5) * 4)) >> 7);
  if (tone) scale = 128;                                           // los tonos DTMF no se transponen
  else if (scale > 255) scale = 255;

  // tono: 1024 unidades por octava desde 25 Hz
  // tope grave 50 Hz (1024): la mitad izquierda del pot va de 50 a 100 Hz y la derecha de 100 a 400 Hz
  int16_t units = tc.voct ? ((int16_t)tc.pitch - 512) * 10 + 2048
                : (tc.pitch < 512) ? (int16_t)(1024 + tc.pitch * 2) : (int16_t)(tc.pitch * 4);
  if (units < 1024) units = 1024;
  if (units > 5120) units = 5120;
  uint8_t octave = units >> 10;
  uint16_t frac = units & 1023, i = frac >> 2;
  uint16_t lo = pgm_read_word(&expTab[i]), hi = pgm_read_word(&expTab[i + 1]);
  uint32_t m = lo + (((hi - lo) * (frac & 3)) >> 2);
  uint32_t pitch = (((PITCH_BASE_Q8 * m) >> 15) << octave) >> 8;
  pitch = (pitch * pitchMul) >> 6;
  pitch = (pitch * (cmdPitch ? cmdPitch : 1)) / 88;                // 88 Hz es el valor por defecto del SpeakJet

  vibrato++;
  int16_t bendQ8 = 256;
  if (excitation != 2 && excitation != 4) {                        // entonacion (Robot y SpeakJet son planos)
    bendQ8 -= (int16_t)(((uint32_t)spokenFrames * tc.intonation) >> 11);   // cae a lo largo de la frase
    if (stressNow && active) bendQ8 += tc.intonation >> 3;
  }
  if (voiceType == 6) {                                            // Alien: vibrato rapido
    uint8_t v = vibrato & 15;
    bendQ8 += ((int8_t)(v < 8 ? v : 15 - v) - 4) * 6;
  }
  pitch = (pitch * (uint16_t)bendQ8) >> 8;
  if (pitch < 100) pitch = 100;
  if (pitch > 4200) pitch = 4200;

  uint16_t volume = ((uint16_t)tc.volume * cmdVolume) / 96;
  if (volume > 255) volume = 255;

  // el recorrido del corte se limita segun el filtro para que la voz nunca quede muda
  uint8_t cutIndex = tc.cutoff >> 2;
  if (tc.fmode == 0) cutIndex = 128 + (cutIndex >> 1);                    // paso bajo: desde 400 Hz
  else if (tc.fmode == 1) cutIndex = 128 + (cutIndex >> 2);               // paso banda: 400 Hz .. 1,6 kHz
  else cutIndex = (uint8_t)(((uint16_t)cutIndex * 170) >> 8);             // paso alto: hasta 1,1 kHz
  uint8_t res = tc.res >> 2;
  uint16_t coef = pgm_read_word(&fTab[cutIndex]);
  uint8_t damp = pgm_read_byte(&dampTab[res]);
  uint8_t gain = 255 - (uint8_t)(((uint16_t)res * 3) >> 2);
  uint8_t bypass = (tc.fmode == 0 && cutIndex >= 250);             // paso bajo abierto: sin filtro

  uint16_t i1 = formantInc(curF[0], scale), i2 = formantInc(curF[1], scale), i3 = formantInc(curF[2], scale);
  uint16_t noiseInc = formantInc(curNoiseF, 128);
  uint8_t exc = tone ? 1 : excitation;

  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    pPitch = pitch; pF1 = i1; pF2 = i2; pF3 = i3; pNoise = noiseInc;
    pA1 = curA[0]; pA2 = curA[1]; pA3 = curA[2]; pNoiseA = curNoiseA > 255 ? 255 : curNoiseA;
    pExc = exc; pCoef = coef; pDamp = damp; pInGain = gain; pVol = volume;
    pFmode = tc.fmode; pBypass = bypass;
  }
}
