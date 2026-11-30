#ifndef __speech_h__
#define __speech_h__
#include <Arduino.h>

#define MAX_PHRASES 16
#define PHRASE_AREA 1016        // bytes de EEPROM para frases; el resto son ajustes
#define SETTINGS_ADDR 1016

// Que se dice con cada trigger del canal 1
#define MODE_PHRASE 0
#define MODE_WORD 1
#define MODE_SYLLABLE 2
#define MODE_REPEAT 3
#define MODE_COUNT 4

struct TalkControls {
  uint16_t pitch;      // 0..1023  pot rojo
  uint16_t voice;      // 0..1023  pot azul: tipo de voz (8)
  uint16_t cutoff;     // 0..1023  pot verde
  uint16_t res;        // 0..1023  pot amarillo
  uint8_t speed;       // SHIFT + rojo
  uint8_t tract;       // SHIFT + azul: tamano del tracto vocal (formantes)
  uint8_t intonation;  // SHIFT + verde
  uint8_t volume;      // SHIFT + amarillo
  uint8_t fmode;       // 0 LP, 1 BP, 2 HP
  uint8_t voct;        // 0: pot de 4 octavas, 1: 1 V/oct aproximado
};
extern TalkControls tc;

extern uint8_t phraseCount;
extern uint8_t playing;                  // 1 mientras esta hablando
extern volatile uint8_t framesPending;   // tramas de 5 ms sin procesar (las cuenta la interrupcion)
extern volatile uint8_t padEdges;        // flancos de pads / gates (bits de PINC)
extern volatile uint8_t resetEdge;       // flanco del jack RESET

extern void speechInit();                // localiza las frases en EEPROM (o las de fabrica)
extern void speechTrigger(uint8_t mode); // trigger del canal 1 o boton PLAY
extern void speechSay(uint8_t phrase);   // pad: dice una frase entera
extern void speechReset();
extern void speechStop();
extern void speechFrame();               // avanza 5 ms y actualiza el sintetizador

#endif
