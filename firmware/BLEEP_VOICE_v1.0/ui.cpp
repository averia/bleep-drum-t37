// Botones, potenciometros (dos capas), LED y memoria de ajustes
#include <Arduino.h>
#include "button.h"
#include <EEPROM.h>
#include "BLEEP_DRUM_gpio.h"
#include "ui.h"
#include "voice.h"

static Button bPlay, bRec, bTap, bShift, bOctDown, bOctUp, bDrone;

static const uint8_t potPins[4] = {CV_1_PIN, CV_2_PIN, CV_3_PIN, CV_4_PIN};
static uint16_t smooth[4];            // lectura suavizada x16
static uint16_t primary[4];           // pitch, fine, corte, resonancia (0..1023)
static bool locked[4];                // capa primaria esperando a que el pot recoja el valor
static int8_t lockSide[4];
static bool moved[4];                 // el pot se ha usado en la capa SHIFT
static uint16_t shiftRef[4];
static bool shiftWas = false;
const uint16_t MOVE_THRESHOLD = 16, PICKUP_WINDOW = 12;

// LED: color del modelo, con parpadeos para indicar onda o filtro
static const uint8_t MODEL_COLOR[MODEL_COUNT] = {0b001, 0b010, 0b100, 0b011, 0b101}; // bits: R, G, B
static uint8_t blinkCount = 0;
static unsigned long blinkStart = 0;

// ---- ajustes en EEPROM ----
struct Settings {
  uint8_t magic, model, wave[MODEL_COUNT], fmode, drone, timbre, decay, envAmt, volume;
};
const uint8_t MAGIC = 0xB7;
static uint8_t waveOf[MODEL_COUNT] = {2, 0, 0, 0, 0};
static bool dirty = false;
static unsigned long dirtyAt = 0;

static void markDirty() { dirty = true; dirtyAt = audioMillis(); }

static void loadSettings() {
  Settings s;
  EEPROM.get(0, s);
  if (s.magic != MAGIC || s.model >= MODEL_COUNT || s.fmode > 2) return;
  for (uint8_t i = 0; i < MODEL_COUNT; ++i) waveOf[i] = s.wave[i] < WAVE_COUNT[i] ? s.wave[i] : 0;
  ctl.model = s.model;
  ctl.fmode = s.fmode;
  ctl.drone = s.drone ? 1 : 0;
  ctl.timbre = s.timbre; ctl.decay = s.decay; ctl.envAmt = s.envAmt; ctl.volume = s.volume;
}

static void saveSettings() {
  Settings s;
  s.magic = MAGIC; s.model = ctl.model;
  for (uint8_t i = 0; i < MODEL_COUNT; ++i) s.wave[i] = waveOf[i];
  s.fmode = ctl.fmode; s.drone = ctl.drone;
  s.timbre = ctl.timbre; s.decay = ctl.decay; s.envAmt = ctl.envAmt; s.volume = ctl.volume;
  EEPROM.put(0, s);                   // put solo escribe los bytes que cambian
}

static void attach(Button &b, uint8_t pin) {
  pinMode(pin, INPUT_PULLUP);
  b.attach(pin);
  b.interval(5);
}

static void onClock() { voicePluck(); }

void setupUi() {
  attach(bPlay, PLAY_BUTTON);
  attach(bRec, REC_BUTTON);
  attach(bTap, TAP_BUTTON);
  attach(bShift, SHIFT_BUTTON);
  attach(bOctDown, BLUE_BUTTON);
  attach(bOctUp, GREEN_BUTTON);
  attach(bDrone, YELLOW_BUTTON);
  pinMode(RED_BUTTON, INPUT_PULLUP);          // gate: lo lee la interrupcion de audio
  pinMode(CLOCK_IN_PIN, INPUT_PULLUP);
  pinMode(RESET_CLOCK_PIN, INPUT_PULLUP);     // sync: lo lee la interrupcion de audio
  attachInterrupt(digitalPinToInterrupt(CLOCK_IN_PIN), onClock, FALLING);

  pinMode(RED_LED_PIN, OUTPUT);
  pinMode(GREEN_LED_PIN, OUTPUT);
  pinMode(BLUE_LED_PIN, OUTPUT);

  for (uint8_t c = 0; c < 4; ++c) {
    smooth[c] = analogRead(potPins[c]) << 4;
    primary[c] = smooth[c] >> 4;
  }
  loadSettings();
  ctl.wave = waveOf[ctl.model];
}

static void blink(uint8_t n) {
  blinkCount = n;
  blinkStart = audioMillis();
}

static void updatePots(bool shift) {
  for (uint8_t c = 0; c < 4; ++c) {
    // filtro paso bajo: quita el ruido del ADC, que en el tono se oiria
    smooth[c] += (analogRead(potPins[c]) << 1) - (smooth[c] >> 3);
    uint16_t raw = smooth[c] >> 4;

    if (shift && !shiftWas) { shiftRef[c] = raw; moved[c] = false; }

    if (shift) {
      // capa SHIFT: no cambia nada hasta que se mueve el pot
      if (!moved[c] && abs((int)raw - (int)shiftRef[c]) > MOVE_THRESHOLD) moved[c] = true;
      if (moved[c]) {
        uint8_t v = raw >> 2;
        uint8_t *target = (c == 0) ? &ctl.timbre : (c == 1) ? &ctl.decay : (c == 2) ? &ctl.envAmt : &ctl.volume;
        if (*target != v) { *target = v; markDirty(); }
      }
    } else {
      if (shiftWas && moved[c]) {     // al soltar: los pots usados esperan a recoger su valor
        locked[c] = true;
        lockSide[c] = raw > primary[c] ? 1 : -1;
      }
      if (locked[c]) {
        int diff = (int)raw - (int)primary[c];
        if (abs(diff) <= (int)PICKUP_WINDOW || (diff > 0 ? 1 : -1) != lockSide[c]) locked[c] = false;
      }
      if (!locked[c]) {
        // histeresis de un paso para que la nota no tiemble
        if (abs((int)raw - (int)primary[c]) > 1 || raw == 0 || raw >= 1022) primary[c] = raw;
      }
    }
  }
  shiftWas = shift;
  ctl.coarse = primary[0];
  ctl.fine = primary[1];
  ctl.cutoff = primary[2];
  ctl.res = primary[3];
}

static void updateLed(bool shift) {
  uint8_t color = shift ? 0b111 : MODEL_COLOR[ctl.model];
  if (blinkCount) {
    unsigned long phase = (audioMillis() - blinkStart) / 90;
    if (phase >= (unsigned long)blinkCount * 2 + 1) blinkCount = 0;
    else if (!(phase & 1)) color = 0;         // apagado, destello, apagado...
  }
  digitalWrite(RED_LED_PIN, color & 1);
  digitalWrite(GREEN_LED_PIN, (color >> 1) & 1);
  digitalWrite(BLUE_LED_PIN, (color >> 2) & 1);
}

void updateUi() {
  bPlay.update(); bRec.update(); bTap.update(); bShift.update();
  bOctDown.update(); bOctUp.update(); bDrone.update();
  bool shift = !bShift.read();

  if (bPlay.fell()) {                 // onda siguiente (con SHIFT, anterior)
    uint8_t n = WAVE_COUNT[ctl.model];
    ctl.wave = (ctl.wave + (shift ? n - 1 : 1)) % n;
    waveOf[ctl.model] = ctl.wave;
    blink(ctl.wave + 1);
    markDirty();
  }
  if (bTap.fell()) {                  // modelo siguiente (con SHIFT, anterior)
    ctl.model = (ctl.model + (shift ? MODEL_COUNT - 1 : 1)) % MODEL_COUNT;
    ctl.wave = waveOf[ctl.model];
    blink(ctl.wave + 1);
    markDirty();
  }
  if (bRec.fell()) {                  // tipo de filtro: LP, BP, HP
    ctl.fmode = (ctl.fmode + 1) % 3;
    blink(ctl.fmode + 1);
    markDirty();
  }
  if (bDrone.fell()) {                // pad amarillo: drone si / no
    ctl.drone = !ctl.drone;
    markDirty();
  }
  ctl.octave = (int8_t)(bOctUp.read() ? 0 : 1) - (int8_t)(bOctDown.read() ? 0 : 1);

  updatePots(shift);
  updateLed(shift);

  if (dirty && audioMillis() - dirtyAt > 3000) {
    dirty = false;
    saveSettings();
  }
}
