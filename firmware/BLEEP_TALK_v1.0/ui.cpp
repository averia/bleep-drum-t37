// Botones, potenciometros (dos capas), disparos, LED y ajustes
#include <Arduino.h>
#include <Bounce2.h>
#include <EEPROM.h>
#include <util/atomic.h>
#include "BLEEP_DRUM_gpio.h"
#include "ui.h"
#include "speech.h"

static Bounce bPlay, bRec, bTap, bShift;
static const uint8_t potPins[4] = {CV_1_PIN, CV_2_PIN, CV_3_PIN, CV_4_PIN};
// bit de PINC de cada pad: rojo, azul, verde, amarillo
static const uint8_t PAD_BIT[4] = {_BV(3), _BV(2), _BV(4), _BV(5)};

static uint16_t smooth[4], primary[4], shiftRef[4];
static bool locked[4], moved[4], shiftWas = false;
static int8_t lockSide[4];
const uint16_t MOVE_THRESHOLD = 16, PICKUP_WINDOW = 12;

static uint8_t mode = MODE_PHRASE;
static const uint8_t MODE_COLOR[MODE_COUNT] = {0b001, 0b010, 0b100, 0b011}; // bits: R, G, B
static uint8_t blinkCount = 0;
static unsigned long blinkStart = 0, flashUntil = 0;
static volatile uint8_t clockPulses = 0;

struct Settings { uint8_t magic, mode, fmode, voct, speed, tract, intonation, volume; };
const uint8_t MAGIC = 0xC3;
static bool dirty = false;
static unsigned long dirtyAt = 0;
static void markDirty() { dirty = true; dirtyAt = millis(); }

static void loadSettings() {
  Settings s;
  EEPROM.get(SETTINGS_ADDR, s);
  if (s.magic != MAGIC || s.mode >= MODE_COUNT || s.fmode > 2 || s.voct > 1) return;
  mode = s.mode; tc.fmode = s.fmode; tc.voct = s.voct;
  tc.speed = s.speed; tc.tract = s.tract; tc.intonation = s.intonation; tc.volume = s.volume;
}

static void saveSettings() {
  Settings s = {MAGIC, mode, tc.fmode, tc.voct, tc.speed, tc.tract, tc.intonation, tc.volume};
  EEPROM.put(SETTINGS_ADDR, s);
}

static void attach(Bounce &b, uint8_t pin) {
  pinMode(pin, INPUT_PULLUP);
  b.attach(pin);
  b.interval(5);
}

static void onClock() { clockPulses++; }

void setupUi() {
  attach(bPlay, PLAY_BUTTON);
  attach(bRec, REC_BUTTON);
  attach(bTap, TAP_BUTTON);
  attach(bShift, SHIFT_BUTTON);
  pinMode(RED_BUTTON, INPUT_PULLUP);            // los pads los lee la interrupcion de audio
  pinMode(BLUE_BUTTON, INPUT_PULLUP);
  pinMode(GREEN_BUTTON, INPUT_PULLUP);
  pinMode(YELLOW_BUTTON, INPUT_PULLUP);
  pinMode(CLOCK_IN_PIN, INPUT_PULLUP);
  pinMode(RESET_CLOCK_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(CLOCK_IN_PIN), onClock, FALLING);
  pinMode(RED_LED_PIN, OUTPUT);
  pinMode(GREEN_LED_PIN, OUTPUT);
  pinMode(BLUE_LED_PIN, OUTPUT);
  for (uint8_t c = 0; c < 4; ++c) {
    smooth[c] = analogRead(potPins[c]) << 4;
    primary[c] = smooth[c] >> 4;
  }
  loadSettings();
}

static void blink(uint8_t n) { blinkCount = n; blinkStart = millis(); }

static void trigger() {
  speechTrigger(mode);
  flashUntil = millis() + 60;
}

static void updatePots(bool shift) {
  for (uint8_t c = 0; c < 4; ++c) {
    smooth[c] += (analogRead(potPins[c]) << 1) - (smooth[c] >> 3);
    uint16_t raw = smooth[c] >> 4;
    if (shift && !shiftWas) { shiftRef[c] = raw; moved[c] = false; }
    if (shift) {
      if (!moved[c] && abs((int)raw - (int)shiftRef[c]) > MOVE_THRESHOLD) moved[c] = true;
      if (moved[c]) {
        uint8_t v = raw >> 2;
        uint8_t *target = (c == 0) ? &tc.speed : (c == 1) ? &tc.tract : (c == 2) ? &tc.intonation : &tc.volume;
        if (*target != v) { *target = v; markDirty(); }
      }
    } else {
      if (shiftWas && moved[c]) { locked[c] = true; lockSide[c] = raw > primary[c] ? 1 : -1; }
      if (locked[c]) {
        int diff = (int)raw - (int)primary[c];
        if (abs(diff) <= (int)PICKUP_WINDOW || (diff > 0 ? 1 : -1) != lockSide[c]) locked[c] = false;
      }
      if (!locked[c] && (abs((int)raw - (int)primary[c]) > 1 || raw == 0 || raw >= 1022)) primary[c] = raw;
    }
  }
  shiftWas = shift;
  tc.pitch = primary[0];
  tc.voice = primary[1];
  tc.cutoff = primary[2];
  tc.res = primary[3];
}

static void updateLed(bool shift) {
  uint8_t color = shift ? 0b111 : MODE_COLOR[mode];
  if (millis() < flashUntil) color = 0;                  // destello apagado en cada disparo
  if (blinkCount) {
    unsigned long phase = (millis() - blinkStart) / 90;
    if (phase >= (unsigned long)blinkCount * 2 + 1) blinkCount = 0;
    else if (!(phase & 1)) color = 0;
  }
  digitalWrite(RED_LED_PIN, color & 1);
  digitalWrite(GREEN_LED_PIN, (color >> 1) & 1);
  digitalWrite(BLUE_LED_PIN, (color >> 2) & 1);
}

void updateUi() {
  bPlay.update(); bRec.update(); bTap.update(); bShift.update();
  bool shift = !bShift.read();

  uint8_t clocks, pads, rst;
  ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
    clocks = clockPulses; clockPulses = 0;
    pads = padEdges; padEdges = 0;
    rst = resetEdge; resetEdge = 0;
  }
  if (rst) speechReset();
  if (clocks) trigger();
  for (uint8_t k = 0; k < 4; ++k) {
    if (pads & PAD_BIT[k]) { speechSay(shift ? k + 4 : k); flashUntil = millis() + 60; }
  }

  if (bPlay.fell()) {
    if (shift) speechStop(); else trigger();
  }
  if (bTap.fell()) {                        // modo de disparo; SHIFT: vuelve al principio
    if (shift) speechReset();
    else { mode = (mode + 1) % MODE_COUNT; blink(mode + 1); markDirty(); }
  }
  if (bRec.fell()) {                        // filtro; SHIFT: escala del pot de tono
    if (shift) { tc.voct = !tc.voct; blink(tc.voct + 1); }
    else { tc.fmode = (tc.fmode + 1) % 3; blink(tc.fmode + 1); }
    markDirty();
  }

  updatePots(shift);
  updateLed(shift);

  if (dirty && millis() - dirtyAt > 3000) {
    dirty = false;
    saveSettings();
  }
}
