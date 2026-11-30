// BLEEP DRUM SYNTH v1.0 - misma placa V3 y mismos controles que v1.0, con sonidos sintetizados
#include <SPI.h>
#include "button.h"
#include "BLEEP_DRUM_gpio.h"
#include "synth.h"
#include "sequencer.h"
#include "triggers.h"
#include "cv.h"
#include "led.h"

void startupSound();

void setup() {
  pinMode(CV_1_PIN, INPUT);
  pinMode(CV_2_PIN, INPUT);
  pinMode(CV_3_PIN, INPUT);
  pinMode(CV_4_PIN, INPUT);
  setupLed();
  setupTriggers();
  initDac();
  startupSound();
}

// Los cuatro sonidos seguidos al encender, con el tono central y el volumen al maximo
// (todavia no se han leido los potenciometros): confirma que el audio funciona.
void startupSound() {
  for (byte i = 0; i < 4; i++) {
    restartSound(i);
    audioDelay(250);
  }
  audioDelay(450);
}

void loop() {
  updateCVs();
  synthUpdate();
  updateTriggers();
  updateLed();
}

void initDac() {
  pinMode(SPI_PIN, OUTPUT);
  delay(100);
  digitalWrite(SPI_PIN, HIGH);
  SPI.begin();
  SPI.setBitOrder(MSBFIRST);
  SPI.setClockDivider(SPI_CLOCK_DIV2);

  // Timer2 en CTC, clk/32: 16 MHz / 32 / (39+1) = 12500 Hz
  TCCR2A = 1 << WGM21;
  TCCR2B = 1 << CS21 | 1 << CS20;

  // IMPORTANTE: OCR2A se escribe DESPUES de pasar a modo CTC. Arduino deja el Timer2 en PWM,
  // y en ese modo OCR2A va a un bufer: el comparador se quedaria en 0 y la interrupcion de
  // audio saltaria sin parar, dejando sin turno a millis() y casi sin tiempo al programa.
  OCR2A = 39;
  TCNT2 = 0;
  TIFR2 = _BV(OCF2A) | _BV(OCF2B);
  TIMSK2 = (1 << OCIE2A);
}
