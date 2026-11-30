// BLEEP TALK v1.1 (audio mejorado) - la placa BLEEP DRUM V3 como voz sintetica al estilo SpeakJet
#include <SPI.h>
#include "button.h"
#include <EEPROM.h>
#include <util/atomic.h>
#include "BLEEP_DRUM_gpio.h"
#include "speech.h"
#define OCR2B_MID 78
#include "ui.h"

void startupPhrase();

void setup() {
  setupUi();
  speechInit();
  speechFrame();
  initDac();
  startupPhrase();
}

// Dice la primera frase al encender con los controles de serie (tono 100 Hz, voz Hombre,
// filtro abierto) y el volumen al maximo, sin mirar los potenciometros: confirma que el
// audio funciona. Despues recupera los ajustes y el primer trigger vuelve a esa frase.
void startupPhrase() {
  TalkControls saved = tc;
  tc.speed = 128;
  tc.tract = 128;
  tc.intonation = 128;
  tc.volume = 255;
  tc.fmode = 0;
  tc.voct = 0;
  speechSay(0);
  unsigned long start = audioMillis();
  uint8_t tail = 0;
  while (audioMillis() - start < 4000UL && tail < 20) {     // como mucho 4 s
    uint8_t pending;
    ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
      pending = framesPending;
      framesPending = 0;
    }
    while (pending--) {
      speechFrame();
      if (!playing) tail++;
    }
  }
  tc = saved;
  speechReset();
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {                  // se olvidan las pulsaciones del arranque
    padEdges = 0;
    resetEdge = 0;
  }
}

void loop() {
  updateUi();
  uint8_t pending;
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    pending = framesPending;
    framesPending = 0;
  }
  if (pending > 4) pending = 4;          // tras una pausa larga no intenta recuperarlo todo
  while (pending--) speechFrame();
}

void initDac() {
  pinMode(SPI_PIN, OUTPUT);
  digitalWrite(SPI_PIN, HIGH);
  SPI.begin();
  SPI.setBitOrder(MSBFIRST);
  SPI.setClockDivider(SPI_CLOCK_DIV2);

  // Timer2 en CTC, clk/8: 16 MHz / 8 / (143+1) = 13889 Hz. La comparacion B, a mitad de
  // periodo, saca una muestra intermedia: el DAC trabaja a 27778 Hz.
  TCCR2A = 1 << WGM21;
  TCCR2B = 1 << CS21;

  // IMPORTANTE: OCR2A se escribe DESPUES de pasar a modo CTC. Arduino deja el Timer2 en PWM,
  // y en ese modo OCR2A va a un bufer: el comparador se quedaria en 0 y la interrupcion de
  // audio saltaria sin parar, dejando sin turno a millis() y casi sin tiempo al programa.
  OCR2A = 143;
  OCR2B = OCR2B_MID;
  TCNT2 = 0;
  TIFR2 = _BV(OCF2A) | _BV(OCF2B);
  TIMSK2 = (1 << OCIE2A) | (1 << OCIE2B);
}
