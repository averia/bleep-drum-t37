// Pines segun esquema BLEEP_DRUM V3 (colores = serigrafia fisica de la placa)
// Canal 1 = rojo, 2 = azul, 3 = verde, 4 = amarillo
#define RED_BUTTON 17    // PC3
#define BLUE_BUTTON 16   // PC2
#define GREEN_BUTTON 18  // PC4
#define YELLOW_BUTTON 19 // PC5


#define PLAY_BUTTON 3
#define REC_BUTTON 4
#define TAP_BUTTON 7
#define SHIFT_BUTTON 8


#define CV_1_PIN A0 // rojo
#define CV_2_PIN A1 // azul
#define CV_3_PIN A6 // verde
#define CV_4_PIN A7 // amarillo

#define CLOCK_IN_PIN 2
#define RESET_CLOCK_PIN 12 // PB4/MISO: entrada del jack RESET (no usada todavia)

#define SPI_PIN 10 // CS del MCP4921 (PB2)

#define RED_LED_PIN 6
#define GREEN_LED_PIN 5
#define BLUE_LED_PIN 9
