# BLEEP DRUM T37

Firmwares para el módulo Eurorack BLEEP DRUM (placa V3, ATmega328P a 16 MHz y DAC MCP4921) y una app local para probarlos en un simulador y grabarlos en la placa.

**[Abrir el simulador online](https://averia.github.io/bleep-drum-t37/)** — solo simulación; para grabar la placa hace falta la app local.

## La app

En Windows, haz doble clic en `app/Iniciar BLEEP DRUM.bat`. En macOS, doble clic en `app/Iniciar BLEEP DRUM.command` (necesita `brew install python avrdude`). Se abre el navegador con:

- el módulo y su simulador, con audio;
- el editor de frases de BLEEP TALK;
- la lista de firmwares y la grabación por ISP;
- las instrucciones, la lista de componentes y el mapa de pines.

El código de cada firmware está en [`firmware/`](firmware).

### Requisitos

- Python 3 (solo la biblioteca estándar).
- avrdude 6.4 o posterior. La app busca el que instala el núcleo **Arduino AVR Boards** y, si no, el del `PATH`.
- Un programador **Atmel-ICE** o **AVRISP mkII**.

La app solo escucha en `127.0.0.1`.

### Antes de grabar

- Alimenta el módulo desde el bus Eurorack: estos programadores no le dan corriente.
- Desenchufa los jacks de RESET y CLOCK.
- Conecta el cable ISP respetando el pin 1. En el Atmel-ICE usa el puerto marcado AVR.
- Antes de grabar, la app puede guardar una copia de la flash, la EEPROM y los fusibles en `app/backups/`.
- **Fusibles:** los recomendados son `lfuse 0xFF`, `hfuse 0xD9` y `efuse 0xFD`. Solo se escriben si lo pides. Sin un resonador de 16 MHz que funcione, el chip deja de responder por ISP.

## Firmwares

| Carpeta | Qué hace |
|---|---|
| `BLEEP_DRUM_T37_v1.0` | Caja de ritmos con cuatro samples y secuenciador de 16 pasos |
| `BLEEP_DRUM_SYNTH_v1.0` | La misma caja de ritmos con kick, caja, hat y tom sintetizados |
| `BLEEP_VOICE_v1.0` | Oscilador con 5 modelos y filtro multimodo resonante |
| `BLEEP_TALK_v1.1` | Voz al estilo SpeakJet: dice tus frases con el trigger del canal 1 |
| `BLEEP_TALK_v1.0` | Versión anterior de la voz, con disparo por CLOCK |
| `BLEEP_TEST_v1.0` | Prueba de hardware: audio, potenciómetros, pads, botones y jacks |

Los canales 1 a 4 son rojo, azul, verde y amarillo. Los controles de cada firmware están explicados en la app.

## Compilar

Los `.hex` que usa la app ya están en `app/firmwares/`. Se generaron con avr-gcc del núcleo Arduino AVR 1.8.7 para ATmega328P a 16 MHz, sin bootloader, con una compilación equivalente a la del IDE de Arduino, pero hecha desde la línea de órdenes. `BLEEP_TALK_v1.0` necesita además la librería Bounce2.

Para añadir tu compilación a la app, usa **Añadir un firmware (.hex)**.

## Una trampa del ATmega328P

Arduino deja el Timer2 en modo PWM, y en ese modo `OCR2A` pasa por un búfer. Hay que **cambiar a CTC antes de escribir `OCR2A`**. Si no, el comparador se queda en 0, la interrupción de audio salta sin parar y `millis()` se congela.

## Créditos y licencias

- **Bleep Drum**, de [Bleep Labs](https://bleeplabs.com) (John-Mike Reed, Dr. Bleep). Los cuatro samples de `BLEEP_DRUM_T37_v1.0/samples.cpp` proceden de su proyecto (la caja, de su archivo de sonidos del *Dam Drum*) y también van incluidos en `app/index.html` y en el `.hex` de samples. Su repositorio los publica con licencia [Creative Commons Atribución-CompartirIgual 3.0](https://creativecommons.org/licenses/by-sa/3.0/). Aquí se usan bajo esa misma licencia.
- **Mutable Instruments** Peaks y Plaits (Émilie Gillet): referencia para los modelos de percusión y las familias de sonido. No se ha incluido su código fuente.
- T. Kirby y M. Sandler, *Advanced Fourier Decomposition for Realistic Drum Synthesis*, DAFx-20: idea de separar cuerpo y ataque y curva de caída de tono.
- **SpeakJet:** la numeración de códigos sigue la cabecera [SpeakJet.h](https://airspayce.com/mikem/arduino/SpeakJet/SpeakJet_8h_source.html) de Mike McCauley. El sintetizador de voz es propio y no emula el chip con exactitud. SpeakJet es una marca de sus propietarios.

Para el resto del contenido de este repositorio todavía no se ha elegido licencia.
