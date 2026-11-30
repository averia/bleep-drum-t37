#ifndef __triggers_h__
#define __triggers_h__
#include <Arduino.h>
// #include <Shifter.h>
#include "BLEEP_DRUM_gpio.h"
#include "samples.h"
#include "cv.h"
#include "sequencer.h"
#include "button.h"

// #include "menu.h"

extern Button debouncer1 ; 
extern Button debouncer2 ; 
extern Button debouncer3 ; 
extern Button debouncer4 ; 
extern Button debouncerPlay ; 
extern Button debouncerRec ; 
extern Button debouncerTap ; 
extern Button debouncerShift  ; 
extern unsigned long clockMillis ; 

extern void setupTriggers();
extern void triggerSound(byte sound, bool state);
extern void playSound(byte sound, bool state);

extern void updateTriggers();
extern void updateClock();
extern void restartSound(byte sound, bool rev = false);
extern volatile bool reverse[4];
extern void clockIn();
extern int indexes[];
extern volatile int indexKick, indexSnare, indexHat, indexClap;
extern int indexNoise;
extern int indexKickR , indexSnareR ,  indexHatR , indexNoiseR , indexClapR ;

extern volatile uint32_t accKick, accSnare, accHat, accClap;

extern bool isPlaying[];
extern bool states[];
extern bool state1,state2,state3,state4;
extern bool statePlay,stateRec,stateTap,stateShift;
extern volatile bool isTriggered1, isTriggered2, isTriggered3, isTriggered4;
extern bool push[];
extern bool push1,push2,push3,push4;

extern bool triggered[];
extern bool playmode;
extern bool mode;
extern bool recmode;
extern volatile bool clkState;
extern bool stepTriggered[4];




#endif
