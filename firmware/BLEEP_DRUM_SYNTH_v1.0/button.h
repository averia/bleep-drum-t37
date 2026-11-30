#ifndef __button_h__
#define __button_h__
#include <Arduino.h>
#include "audio_clock.h"

// Antirrebote con el reloj de audio (sustituye a Bounce2, que usa millis())
class Button {
 public:
  void attach(uint8_t p) { pin = p; state = last = digitalRead(p); changedAt = audioMillis(); }
  void interval(uint16_t ms) { wait = ms; }
  void update() {
    bool raw = digitalRead(pin);
    uint32_t now = audioMillis();
    pressedNow = false;
    if (raw != last) { last = raw; changedAt = now; }
    if (raw != state && now - changedAt >= wait) { state = raw; pressedNow = !raw; }
  }
  bool read() const { return state; }
  bool fell() const { return pressedNow; }
 private:
  uint8_t pin = 0;
  uint16_t wait = 5;
  bool state = true, last = true, pressedNow = false;
  uint32_t changedAt = 0;
};

#endif
