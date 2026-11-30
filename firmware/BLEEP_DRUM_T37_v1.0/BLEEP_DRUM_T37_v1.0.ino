  #include <SPI.h>
#include "button.h"
#include "samples.h"
#include "BLEEP_DRUM_gpio.h"
#include "sequencer.h"
#include "triggers.h"
#include "cv.h"
#include "led.h"


void startupSound();

void setup() {
  initDac();
  setupLed();
  setupTriggers();
  // pinMode(PLAY_BUTTON,INPUT_PULLUP);
  // pinMode(REC_BUTTON,INPUT_PULLUP);
  // pinMode(TAP_BUTTON,INPUT_PULLUP);
  // pinMode(SHIFT_BUTTON,INPUT_PULLUP);

  // //SW4 19; INPUT_PULLUP
  // //SW3 18; INPUT_PULLUP

  // //RESET 12; DANGER INPUT_PULLUP
  // //CLOCK IN 2;INPUT_PULLUP

  // //REC 4; INPUT_PULLUP
  // //PLAY 3; INPUT_PULLUP
  // //SHIFT 8; INPUT_PULLUP
  // //TAP 7; INPUT_PULLUP


  // //cambiar ADC2 y ADC3 por ADC6 y ADC7

  pinMode(CV_1_PIN, INPUT);
  pinMode(CV_2_PIN, INPUT);
  pinMode(CV_3_PIN, INPUT);
  pinMode(CV_4_PIN, INPUT);

  startupSound();
}

// Los cuatro sonidos seguidos al encender, con el tono original y el volumen al maximo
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
  updateTriggers();
  updateLed();
  
}

void initDac() {

  pinMode (SPI_PIN, OUTPUT);

  delay(100);

  digitalWrite(SPI_PIN, HIGH);
  SPI.begin();
  SPI.setBitOrder(MSBFIRST);
  SPI.setClockDivider(SPI_CLOCK_DIV2); // 8 MHz (MCP4921 admite hasta 20 MHz)
  /* Interrupcion de Timer2 en CTC, prescaler /32: 16MHz/32/(40+1) = 12.2kHz */
  //OCR2B = 127;

  /* clear/reset timer on match */
  TCCR2A = 1 << WGM21 | 0 << WGM20; /* CTC mode, reset on match */
  TCCR2B = 0 << CS22 | 1 << CS21 | 1 << CS20; /* clk/32 */

  // IMPORTANTE: OCR2A se escribe DESPUES de pasar a modo CTC. Arduino deja el Timer2 en PWM,
  // y en ese modo OCR2A va a un bufer: el comparador se quedaria en 0 y la interrupcion de
  // audio saltaria sin parar, dejando sin turno a millis() y casi sin tiempo al programa.
  OCR2A = 40;
  TCNT2 = 0;
  TIFR2 = _BV(OCF2A) | _BV(OCF2B);
  TIMSK2 = (1 << OCIE2A);

  // No tocar TCCR0B/TCCR1B: cambiar su prescaler rompe millis() (y el debounce).
}
