#include <Arduino.h>
#include "cv.h"
#include "BLEEP_DRUM_gpio.h"

uint32_t cvValues1 = 64;
uint32_t cvValues2 = 64;
uint32_t cvValues3 = 64;
uint32_t cvValues4 = 64;
volatile uint8_t volume[4] = {255, 255, 255, 255};

// Cada potenciometro controla dos parametros: pitch (normal) y volumen (con SHIFT).
// Al cambiar de capa, el parametro nuevo no se mueve hasta que el pot "lo recoge"
// (llega a su valor guardado o lo cruza), para que no haya saltos.
static const byte cvPins[4] = {CV_1_PIN, CV_2_PIN, CV_3_PIN, CV_4_PIN};
static int pitchAdc[4] = {126, 126, 126, 126}; // 0..1023, 126 -> cv 64
static int volAdc[4] = {1023, 1023, 1023, 1023};
static bool pickup[4] = {0, 0, 0, 0};
static int pickupSide[4] = {0, 0, 0, 0};
static bool lastLayer = 0; // 0 = pitch, 1 = volumen (SHIFT pulsado)
const int PICKUP_WINDOW = 12;
const uint32_t MIN_PITCH = 32; // 64 = tono original

void updateCVs() {
	bool layer = !stateShift; // SHIFT pulsado = nivel bajo
	bool changed = (layer != lastLayer);
	lastLayer = layer;

	for (byte c = 0; c < 4; c++) {
		int raw = analogRead(cvPins[c]);
		int target = layer ? volAdc[c] : pitchAdc[c];
		int diff = raw - target;
		if (changed) {
			pickup[c] = true;
			pickupSide[c] = (diff > 0) ? 1 : -1;
		}
		if (pickup[c]) {
			bool crossed = (diff > 0 ? 1 : -1) != pickupSide[c];
			if (abs(diff) <= PICKUP_WINDOW || crossed) pickup[c] = false;
		}
		if (!pickup[c]) {
			if (layer) volAdc[c] = raw; else pitchAdc[c] = raw;
		}
	}

	cvValues1 = (pitchAdc[0] >> 1) + 1;
	cvValues2 = (pitchAdc[1] >> 1) + 1;
	cvValues3 = (pitchAdc[2] >> 1) + 1;
	cvValues4 = (pitchAdc[3] >> 1) + 1;
	// tope grave: media velocidad. Por debajo los samples quedan casi inaudibles
	if (cvValues1 < MIN_PITCH) cvValues1 = MIN_PITCH;
	if (cvValues2 < MIN_PITCH) cvValues2 = MIN_PITCH;
	if (cvValues3 < MIN_PITCH) cvValues3 = MIN_PITCH;
	if (cvValues4 < MIN_PITCH) cvValues4 = MIN_PITCH;
	for (byte c = 0; c < 4; c++) volume[c] = volAdc[c] >> 2;
}
