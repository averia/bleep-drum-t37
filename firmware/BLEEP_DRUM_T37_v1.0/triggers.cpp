#include <Arduino.h>
#include <util/atomic.h>
#include "triggers.h"
#include "BLEEP_DRUM_gpio.h"

// Compartidas con la ISR de audio -> volatile
volatile bool clkState = false;
volatile bool reverse[4] = {0, 0, 0, 0}; // reproducir el sample al reves (SHIFT + boton)
volatile int indexKick = 0, indexSnare = 0, indexHat = 0, indexClap = 0;
volatile uint32_t accKick = 0, accSnare = 0, accHat = 0, accClap = 0;
volatile bool isTriggered1 = 0, isTriggered2 = 0, isTriggered3 = 0, isTriggered4 = 0;

Button debouncer1 = Button();
Button debouncer2 = Button();
Button debouncer3 = Button();
Button debouncer4 = Button();
Button debouncerShift = Button();
Button debouncerTap = Button();
Button debouncerRec = Button();
Button debouncerPlay = Button();

bool states[] = {0, 0, 0, 0, 0, 0, 0, 0};
bool isPlaying[] = {0, 0, 0, 0};
bool triggered[] = {0, 0, 0, 0};
bool push[] = {0, 0, 0, 0};
int indexes[] = {0, 0, 0, 0};
int indexNoise = 0;
int indexKickR = 0, indexSnareR = 0, indexHatR = 0, indexNoiseR = 0, indexClapR = 0;
bool push1 = 0, push2 = 0, push3 = 0, push4 = 0;
bool state1 = 0, state2 = 0, state3 = 0, state4 = 0;
bool statePlay = 0, stateRec = 0, stateTap = 0;
bool stateShift = 1; // 1 = suelto
bool playmode = 1;
bool mode = 0;
bool recmode = 1;
bool stepTriggered[] = {0, 0, 0, 0};
unsigned long clockMillis = 0;

// Reinicia un canal de forma atomica (la ISR de audio lee/escribe estas variables)
void restartSound(byte sound, bool rev) {
	ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
		reverse[sound] = rev;
		switch (sound) {
			case 0: indexKick = 0;  accKick = 0;  isTriggered1 = 1; break;
			case 1: indexSnare = 0; accSnare = 0; isTriggered2 = 1; break;
			case 2: indexHat = 0;   accHat = 0;   isTriggered3 = 1; break;
			case 3: indexClap = 0;  accClap = 0;  isTriggered4 = 1; break;
		}
	}
}

// ---- Reloj: externo (jack CLOCK) o interno (tap tempo), mas reset (jack RESET) ----
const unsigned long EXT_CLOCK_TIMEOUT = 1500; // ms sin pulsos externos -> vuelve al reloj interno
const unsigned long TAP_MIN = 100, TAP_MAX = 2000; // intervalo valido entre taps (ms)
unsigned long lastExtClock = 0;   // 0 = nunca se ha recibido reloj externo
unsigned long tapLast = 0;
// El ritmo corre solo desde el encendido. Con reloj externo manda el externo y, si se para,
// el ritmo se para (salvo que se haya marcado un tempo con TAP).
const unsigned long DEFAULT_STEP = 125;    // ms por paso: 120 BPM en semicorcheas
unsigned long stepPeriod = DEFAULT_STEP;   // ms por paso (0 = sin reloj interno)
unsigned long tempo = DEFAULT_STEP;        // ultimo tempo elegido, para reanudar
unsigned long nextStep = 0;
bool userTempo = false;                    // se ha marcado un tempo con TAP
bool sequenceStopped = false;              // parado con SHIFT + PLAY
bool clockStarted = false;
bool lastResetPin = HIGH;

void advanceStep() {
	step = (step + 1) % 16;
	for (int i = 0; i < 4; ++i) {
		stepTriggered[i] = 0;
	}
}

// Cada tap = una negra = 4 pasos (semicorcheas)
void tapTempo() {
	unsigned long now = audioMillis();
	unsigned long dt = now - tapLast;
	if (tapLast != 0 && dt >= TAP_MIN && dt <= TAP_MAX) {
		stepPeriod = tempo = dt / 4;
		userTempo = true;
		sequenceStopped = false;
		nextStep = now + stepPeriod;
	}
	tapLast = now;
}

void updateClock() {
	unsigned long now = audioMillis();
	if (!clockStarted) {              // el primer paso suena entero antes de avanzar
		clockStarted = true;
		nextStep = now + stepPeriod;
	}

	// Reset: flanco de subida de la señal de entrada (el transistor invierte el pin).
	// El siguiente pulso de reloj llevara la secuencia al paso 0.
	bool r = digitalRead(RESET_CLOCK_PIN);
	if (lastResetPin && !r) {
		step = 15;
		for (int i = 0; i < 4; ++i) stepTriggered[i] = 0;
		nextStep = now + stepPeriod;
	}
	lastResetPin = r;

	bool tick;
	ATOMIC_BLOCK(ATOMIC_RESTORESTATE) {
		tick = clkState;
		clkState = false;
	}
	if (tick) {
		lastExtClock = now;
		if (!userTempo) stepPeriod = 0;  // sin TAP: al parar el reloj externo, se para el ritmo
		nextStep = now + stepPeriod; // mantiene la fase interna sincronizada
		advanceStep();
		return;
	}

	bool extActive = (lastExtClock != 0) && (now - lastExtClock < EXT_CLOCK_TIMEOUT);
	if (!extActive && stepPeriod && (long)(now - nextStep) >= 0) {
		nextStep += stepPeriod;
		advanceStep();
	}
}

// SHIFT + PLAY: para o reanuda el reloj interno. Al reanudar empieza en el paso 1.
void toggleSequence() {
	if (!sequenceStopped && stepPeriod) {
		sequenceStopped = true;
		stepPeriod = 0;
	} else {
		sequenceStopped = false;
		stepPeriod = tempo;
		step = 15;
		nextStep = audioMillis();
	}
}

void updateTriggers() {
	updateClock();

	debouncer1.update();
	state1 = debouncer1.read();
	debouncer2.update();
	state2 = debouncer2.read();
	debouncer3.update();
	state3 = debouncer3.read();
	debouncer4.update();
	state4 = debouncer4.read();
	debouncerRec.update();
	stateRec = debouncerRec.read();
	debouncerTap.update();
	stateTap = debouncerTap.read();
	debouncerPlay.update();
	statePlay = debouncerPlay.read();
	debouncerShift.update();
	stateShift = debouncerShift.read();

	// Los interruptores cambian solo en el flanco de pulsacion (boton activo a nivel bajo)
	if (debouncerRec.fell()) {
		recmode = !recmode;
	}
	if (debouncerPlay.fell()) {
		if (!stateShift) {
			toggleSequence();      // SHIFT + PLAY: parar / reanudar el ritmo
		} else {
			mode = !mode;          // PLAY: grabacion de pasos
		}
	}
	// TAP: tap tempo (reloj interno). SHIFT + TAP: borra el paso actual.
	if (debouncerTap.fell()) {
		if (!stateShift) {
			clear(step);
		} else {
			tapTempo();
		}
	}

	saveStepCv(0);
	saveStepCv(1);
	saveStepCv(2);
	saveStepCv(3);

	// Disparo desde la secuencia: una sola vez por paso
	bool *sequences[4] = {triggerSequenceA, triggerSequenceB, triggerSequenceC, triggerSequenceD};
	for (byte i = 0; i < 4; ++i) {
		if (sequences[i][step] && !stepTriggered[i]) {
			restartSound(i);
			stepTriggered[i] = 1;
		}
	}

	triggerSound(0, state1);
	triggerSound(1, state2);
	triggerSound(2, state3);
	triggerSound(3, state4);
}

void setupTriggers() {

	pinMode(RED_BUTTON, INPUT_PULLUP);
	pinMode(GREEN_BUTTON, INPUT_PULLUP);
	pinMode(YELLOW_BUTTON, INPUT_PULLUP);
	pinMode(BLUE_BUTTON, INPUT_PULLUP);
	pinMode(PLAY_BUTTON, INPUT_PULLUP);
	pinMode(REC_BUTTON, INPUT_PULLUP);
	pinMode(TAP_BUTTON, INPUT_PULLUP);
	pinMode(SHIFT_BUTTON, INPUT_PULLUP);
	pinMode(CLOCK_IN_PIN, INPUT_PULLUP);
	pinMode(RESET_CLOCK_PIN, INPUT_PULLUP); // PB4/MISO: tras SPI.begin() sigue siendo entrada
	// El transistor de entrada invierte la seÃ±al: un flanco de subida del clock
	// externo es un flanco de bajada en el pin -> un solo paso por pulso.
	attachInterrupt(digitalPinToInterrupt(CLOCK_IN_PIN), clockIn, FALLING);

	// Canal 1 = rojo, 2 = azul, 3 = verde, 4 = amarillo (igual que CV_1..CV_4)
	debouncer1.attach(RED_BUTTON);
	debouncer1.interval(5);
	debouncer2.attach(BLUE_BUTTON);
	debouncer2.interval(5);
	debouncer3.attach(GREEN_BUTTON);
	debouncer3.interval(5);
	debouncer4.attach(YELLOW_BUTTON);
	debouncer4.interval(5);
	debouncerShift.attach(SHIFT_BUTTON);
	debouncerShift.interval(5);
	debouncerTap.attach(TAP_BUTTON);
	debouncerTap.interval(5);
	debouncerRec.attach(REC_BUTTON);
	debouncerRec.interval(5);
	debouncerPlay.attach(PLAY_BUTTON);
	debouncerPlay.interval(5);

}

// state: nivel del boton (0 = pulsado). Dispara solo en la pulsacion.
void triggerSound(byte sound, bool state) {

	if (!state) {
		if (!push[sound]) {
			restartSound(sound, !stateShift); // SHIFT + boton: reverse
			saveStepGate(sound);
			saveStepCv(sound);
		}
		push[sound] = 1;
	} else {
		push[sound] = 0;
	}

}

void playSound(byte sound, bool state) {
	restartSound(sound);
}

void clockIn() {
	clkState = true;
}
