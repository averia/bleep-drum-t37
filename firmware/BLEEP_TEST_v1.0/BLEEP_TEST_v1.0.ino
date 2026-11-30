// BLEEP TEST v1.0 - prueba de hardware de la placa BLEEP DRUM V3
//
// Al encender: LED rojo, verde y azul, 0,6 s cada uno (el chip arranca y el LED funciona).
// Despues suena un tono continuo (DAC y salida de audio funcionan).
//   Mover un pot            -> cambia el tono (de 110 a 1130 Hz)
//   Mantener un pad o gate  -> 330 / 440 / 550 / 660 Hz y LED de su color (rojo, azul, verde, amarillo)
//   PLAY / REC / TAP / SHIFT -> 880 / 990 / 1100 / 1210 Hz y LED magenta o cian
//   Pulso en CLOCK          -> pitido de 1500 Hz y LED blanco
//   Pulso en RESET          -> pitido de 2000 Hz y LED blanco
// En reposo el LED verde da un destello cada 2 segundos.

#include <SPI.h>

#define SAMPLE_RATE 15625UL

const uint8_t padPins[4] = {17, 16, 18, 19};        // rojo, azul, verde, amarillo
const uint8_t padColor[4] = {0b001, 0b100, 0b010, 0b011};   // bits del LED: R, G, B
const uint8_t buttonPins[4] = {3, 4, 7, 8};         // PLAY, REC, TAP, SHIFT
const uint8_t potPins[4] = {A0, A1, A6, A7};

volatile uint16_t phaseStep = 0;
volatile bool clockSeen = false;
uint16_t phase = 0;
int lastPot[4];
uint16_t potTone = 220;
unsigned long beepUntil = 0;
uint16_t beepTone = 0;
bool lastReset = true;

ISR(TIMER2_COMPA_vect) {
  phase += phaseStep;
  uint8_t t = phase >> 8;
  uint16_t triangle = (t < 128) ? t : 255 - t;      // 0..127
  uint16_t value = 1032 + triangle * 16;            // triangular centrada, media amplitud
  uint16_t word = 0x7000 | value;
  PORTB &= ~_BV(PB2);                               // CS del MCP4921 (pin 10)
  SPI.transfer(word >> 8);
  SPI.transfer(word & 255);
  PORTB |= _BV(PB2);
}

void onClock() { clockSeen = true; }

void led(uint8_t color) {
  digitalWrite(6, color & 1);                       // rojo
  digitalWrite(5, (color >> 1) & 1);                // verde
  digitalWrite(9, (color >> 2) & 1);                // azul
}

void tone16(uint16_t hz) {
  uint16_t step = ((uint32_t)hz << 16) / SAMPLE_RATE;
  noInterrupts();
  phaseStep = step;
  interrupts();
}

void setup() {
  pinMode(6, OUTPUT);
  pinMode(5, OUTPUT);
  pinMode(9, OUTPUT);
  led(0b001); delay(600);
  led(0b010); delay(600);
  led(0b100); delay(600);
  led(0);

  for (uint8_t i = 0; i < 4; ++i) {
    pinMode(padPins[i], INPUT_PULLUP);
    pinMode(buttonPins[i], INPUT_PULLUP);
    lastPot[i] = analogRead(potPins[i]);
  }
  pinMode(2, INPUT_PULLUP);                         // CLOCK
  attachInterrupt(digitalPinToInterrupt(2), onClock, FALLING);

  pinMode(10, OUTPUT);
  digitalWrite(10, HIGH);
  SPI.begin();
  SPI.setClockDivider(SPI_CLOCK_DIV2);
  pinMode(12, INPUT_PULLUP);                        // RESET (MISO)

  TCCR2A = 1 << WGM21;
  TCCR2B = 1 << CS21;

  // IMPORTANTE: OCR2A se escribe DESPUES de pasar a modo CTC. Arduino deja el Timer2 en PWM,
  // y en ese modo OCR2A va a un bufer: el comparador se quedaria en 0 y la interrupcion de
  // audio saltaria sin parar, dejando sin turno a millis() y casi sin tiempo al programa.
  OCR2A = 127;                                      // 16 MHz / 8 / 128 = 15625 Hz
  TCNT2 = 0;
  TIFR2 = _BV(OCF2A) | _BV(OCF2B);
  TIMSK2 = 1 << OCIE2A;
}

void loop() {
  unsigned long now = millis();

  for (uint8_t i = 0; i < 4; ++i) {
    int value = analogRead(potPins[i]);
    if (abs(value - lastPot[i]) > 12) {
      lastPot[i] = value;
      potTone = 110 + value;
    }
  }

  if (clockSeen) {
    clockSeen = false;
    beepTone = 1500;
    beepUntil = now + 150;
  }
  bool reset = digitalRead(12);
  if (lastReset && !reset) {
    beepTone = 2000;
    beepUntil = now + 150;
  }
  lastReset = reset;

  uint16_t hz = potTone;
  uint8_t color = (now % 2000 < 40) ? 0b010 : 0;
  for (uint8_t i = 0; i < 4; ++i) {
    if (!digitalRead(buttonPins[i])) {
      hz = 880 + 110 * i;
      color = (i & 1) ? 0b110 : 0b101;
    }
    if (!digitalRead(padPins[i])) {
      hz = 330 + 110 * i;
      color = padColor[i];
    }
  }
  if (now < beepUntil) {
    hz = beepTone;
    color = 0b111;
  }
  tone16(hz);
  led(color);
  delay(2);
}
