// BLEEP TALK v1.0 - la placa BLEEP DRUM V3 como voz sintetica al estilo SpeakJet
#include <SPI.h>
#include <Bounce2.h>
#include <EEPROM.h>
#include <util/atomic.h>
#include "BLEEP_DRUM_gpio.h"
#include "speech.h"
#include "ui.h"

void setup() {
  setupUi();
  speechInit();
  speechFrame();
  initDac();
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

  // Timer2 en CTC, clk/8: 16 MHz / 8 / (127+1) = 15625 Hz
  TCCR2A = 1 << WGM21;
  TCCR2B = 1 << CS21;

  // IMPORTANTE: OCR2A se escribe DESPUES de pasar a modo CTC. Arduino deja el Timer2 en PWM,
  // y en ese modo OCR2A va a un bufer: el comparador se quedaria en 0 y la interrupcion de
  // audio saltaria sin parar, dejando sin turno a millis() y casi sin tiempo al programa.
  OCR2A = 127;
  TCNT2 = 0;
  TIFR2 = _BV(OCF2A) | _BV(OCF2B);
  TIMSK2 = (1 << OCIE2A);
}
