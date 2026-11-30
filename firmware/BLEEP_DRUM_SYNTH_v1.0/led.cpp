#include <Arduino.h>
#include "led.h"
#include "triggers.h"
#include "sequencer.h"

void setupLed(){
	pinMode(RED_LED_PIN, OUTPUT);
	pinMode(GREEN_LED_PIN, OUTPUT);
	pinMode(BLUE_LED_PIN, OUTPUT);
}

void updateLed(){
	// El avance de paso por reloj se hace en updateClock() (triggers.cpp)

	// ROJO: REC activo, o SHIFT pulsado
	digitalWrite(RED_LED_PIN, (!recmode || !stateShift) ? HIGH : LOW);

	// VERDE: indicador de modo (se enciende cuando mode == 0)
	digitalWrite(GREEN_LED_PIN, !mode ? HIGH : LOW);

	// AZUL: SHIFT pulsado
	digitalWrite(BLUE_LED_PIN, !stateShift ? HIGH : LOW);
}
