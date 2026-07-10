#include <Arduino.h>
#include <Wire.h>
#include <U8g2lib.h> 

// Constructor original estable (SSD1306, Full Buffer, HW I2C)
U8G2_SSD1306_128X64_NONAME_F_HW_I2C display(U8G2_R0, /* reset=*/ U8X8_PIN_NONE);

// --- ASIGNACIÓN DE PINES ORDENADA ---
const int pinInductIn   = 2;   // D2 lee la señal del comparador LM339
const int pinInductOut  = 3;   // D3 envía el pulso de carga al tanque LC
const int btnMenu       = 4;   // D4 Botón de menú selector
const int btnSelect     = 5;   // D5 Botón SELECT
const int btnUp         = 6;   // D6 Botón UP (Cambiar escala Time/Div)
const int btnDown       = 7;   // D7 Botón DOWN (Cambiar escala Time/Div)
const int pinReferencia = 13;  // D13 Generador de señal de autocalibración cuadrada

// Pines analógicos
const int pinOsc        = A0; // Entrada Osciloscopio y Frecuencímetro
const int pinVoltAlta   = A1; // Entrada Voltímetro Escala Única Segura
const int pinPotTrigger = A3; // Entrada analógica del nivel de Trigger (0 - 1023)

// --- VARIABLES DE INTERFAZ DE USUARIO ---
bool enMenu = false;         
int funcionSeleccionada = 0;  
int modoActual = 0;         

const char* nombresFunciones[] = {
  "1. OSCILOSCOPIO",
  "2. INDUCTOMETRO"
};

unsigned long lastRefresh = 0;
byte muestras[128]; // Único arreglo global en RAM para la onda

// --- VARIABLES PARA ANTIREBOTE (DEBOUNCE) DE BOTONES ---
unsigned long tiempoUltimoBoton = 0;
const unsigned long DELAY_DEBOUNCE = 250; // Tiempo de inmunidad en ms

// --- VARIABLES DE CONTROL PARA TIME/DIV ---
byte escalaTimeIdx = 2; // Empezamos en la escala intermedia (1.12ms/div)
const unsigned int tiemposDelay[] = {0, 15, 60, 250, 1200}; 

// Variables globales para el Inductómetro
unsigned int ciclosEnVacio = 0;
bool calibrado = false;
const float FACTOR_CALIBRACION = 1.0; 
const float INDUCTANCIA_PARASITA = 0.0; 

void ejecutarNavegacionMenu();
void ejecucionOsciloscopio();
void mostrarInductometroOLED();

void setup() {
  pinMode(pinInductOut, OUTPUT);
  pinMode(pinInductIn, INPUT);
  
  pinMode(pinReferencia, OUTPUT);
  tone(pinReferencia, 1000); // Iniciar señal de prueba a 1kHz

  pinMode(btnMenu, INPUT_PULLUP);
  pinMode(btnDown, INPUT_PULLUP);
  pinMode(btnUp, INPUT_PULLUP);
  pinMode(btnSelect, INPUT_PULLUP);

  // --- CONFIGURACIÓN REGISTROS ADC (Corrección de Bits y Modo) ---
  // Configurar Voltaje de Referencia a VCC (5V por defecto en Arduino Nano)
  ADMUX = (1 << REFS0); 
  
  // Modificar Prescaler del ADC a 32 para muestreo a alta velocidad (ADPS2=1, ADPS1=0, ADPS0 = 1)
  ADCSRA &= ~(1 << ADPS1); 
  ADCSRA |=  (1 << ADPS2) | (1 << ADPS0); 
  // Habilitar el ADC de forma explícita
  ADCSRA |=  (1 << ADEN);

  display.begin();
  display.setBusClock(400000); 

  // --- PANTALLA DE INICIO ---
  display.clearBuffer();
  display.setFont(u8g2_font_6x10_tf);
  display.setCursor(25, 12);
  display.print(F("Osciloscopio"));
  display.setCursor(32, 24);
  display.print(F("Portatil"));
  display.drawHLine(10, 36, 108);
  display.setCursor(2, 52);
  display.print(F("Gabriel.U    Alonso.T"));
  display.sendBuffer();
  delay(3000);
  display.clearBuffer();
}

void loop() {
  unsigned long tiempoActual = millis();

  if (digitalRead(btnMenu) == LOW) {
    if (tiempoActual - tiempoUltimoBoton > DELAY_DEBOUNCE) {
      enMenu = true; 
      display.clearBuffer();
      tiempoUltimoBoton = tiempoActual;
    }
  }

  if (enMenu) {
    ejecutarNavegacionMenu();
  } else {
    switch (modoActual) {
      case 0: ejecucionOsciloscopio(); break; 
      case 1: mostrarInductometroOLED(); break;
    }
  }
}

void ejecutarNavegacionMenu() {
  unsigned long tiempoActual = millis();
  
  display.clearBuffer();
  display.setFont(u8g2_font_6x10_tf);
  display.setCursor(0, 10);
  display.print(F(" SELECCIONE FUNCION"));
  display.drawHLine(0, 14, 128);

  for (int i = 0; i < 2; i++) {
    display.setCursor(10, 28 + (i * 11));
    if (i == funcionSeleccionada) {
      display.print(F("> ")); 
    } else {
      display.print(F("  "));
    }
    display.print(nombresFunciones[i]);
  }
  display.sendBuffer();

  if (digitalRead(btnDown) == LOW && (tiempoActual - tiempoUltimoBoton > DELAY_DEBOUNCE)) {
    funcionSeleccionada = (funcionSeleccionada + 1) % 2;
    tiempoUltimoBoton = tiempoActual;
  }

  if (digitalRead(btnUp) == LOW && (tiempoActual - tiempoUltimoBoton > DELAY_DEBOUNCE)) {
    funcionSeleccionada--;
    if (funcionSeleccionada < 0) funcionSeleccionada = 1;
    tiempoUltimoBoton = tiempoActual;
  }

  if (digitalRead(btnSelect) == LOW && (tiempoActual - tiempoUltimoBoton > DELAY_DEBOUNCE)) {
    modoActual = funcionSeleccionada; 
    enMenu = false;                                                                                                                                                                      
    display.clearBuffer();
    tiempoUltimoBoton = tiempoActual;
  }
}

void ejecucionOsciloscopio() {
  unsigned long tiempoActual = millis();
  int valorTriggerADC = analogRead(pinPotTrigger); // Nivel de trigger deseado por hardware (0-1023)
  bool cambioEscala = false;

  // 1. Control de escalas Time/Div no bloqueante
  if (digitalRead(btnUp) == LOW && (tiempoActual - tiempoUltimoBoton > DELAY_DEBOUNCE)) {
    escalaTimeIdx = (escalaTimeIdx + 1) % 5; 
    cambioEscala = true;
    tiempoUltimoBoton = tiempoActual;
  }
  if (digitalRead(btnDown) == LOW && (tiempoActual - tiempoUltimoBoton > DELAY_DEBOUNCE)) {
    if (escalaTimeIdx == 0) {
      escalaTimeIdx = 4;
    } else {
      escalaTimeIdx--;
    }
    cambioEscala = true;
    tiempoUltimoBoton = tiempoActual;
  }

  if (cambioEscala) {
    switch(escalaTimeIdx) {
      case 0: tone(pinReferencia, 8000); break; 
      case 1: tone(pinReferencia, 3500); break; 
      case 2: tone(pinReferencia, 1000); break; 
      case 3: tone(pinReferencia, 300);  break; 
      case 4: tone(pinReferencia, 60);   break; 
    }
  }

  unsigned long frecCalculada = 0;
  float voltMaxReal = 0.0;
  long sumaRaw = 0;
  int maxRaw = 0;
  unsigned int delayOnda = tiemposDelay[escalaTimeIdx]; 

  // --- SCONTRARRESTAR RUIDO / ALGORITMO DE TRIGGER POR SOFTWARE ---
  // Buscamos el flanco ascendente: Esperamos a que la señal esté por debajo del nivel del trigger,
  // y luego esperamos a que cruce hacia arriba para sincronizar el dibujo de la pantalla.
  unsigned int timeoutTrigger = 2000; 
  while (analogRead(pinOsc) > valorTriggerADC && timeoutTrigger > 0) { timeoutTrigger--; }
  timeoutTrigger = 2000;
  while (analogRead(pinOsc) < valorTriggerADC && timeoutTrigger > 0) { timeoutTrigger--; }

  // 2. Captura de datos sincronizada
  for (int i = 0; i < 128; i++) {
    int valorRaw = analogRead(pinOsc); 
    
    // Mapeo directo respetando los 10 bits reales (0-1023) para el procesamiento
    muestras[i] = map(valorRaw, 0, 1023, 0, 255); 
    sumaRaw += valorRaw;
    
    if (valorRaw > maxRaw) {
      maxRaw = valorRaw; 
    }
    
    if (delayOnda > 0) {
      delayMicroseconds(delayOnda); 
    }
  }

  // Voltaje de la señal real usando el divisor resistivo físico
  voltMaxReal = (maxRaw * 5.0 / 1023.0) * 4.04;

  // Promedio de CD calculado a partir del muestreo completo
  int promedioDC = map((sumaRaw / 128), 0, 1023, 0, 255);

  int crucesPorCero = 0;
  bool signoAnterior = (muestras[0] > promedioDC);

  // 3. Centrado vertical y Cruces por cero
  for (int i = 0; i < 128; i++) {
    bool signoActual = (muestras[i] > promedioDC);
    if (signoActual != signoAnterior) {
      crucesPorCero++;
      signoAnterior = signoActual;
    }

    int componenteAC = (int)muestras[i] - promedioDC;
    int yCentrado = 39 - (componenteAC / 6); 
    muestras[i] = constrain(yCentrado, 16, 63); 
  }

  // 4. Cálculo de Frecuencia
  unsigned long tiempoMuestraUs = 28 + delayOnda;
  unsigned long tiempoTotalBarridoUs = tiempoMuestraUs * 128;
  if (crucesPorCero > 1) {
    frecCalculada = ((crucesPorCero / 2) * 1000000ULL) / tiempoTotalBarridoUs;
  }

  // 5. RENDEREADO DE LA INTERFAZ
  display.clearBuffer();
  display.setFont(u8g2_font_6x10_tf);
  
  // Mostrar Nivel de Voltaje Máximo Detectado
  display.setCursor(0, 10);
  display.print(voltMaxReal, 1);
  display.print(F("V"));
  
  // Mostrar Escala Time/Div
  display.setCursor(36, 10);
  switch(escalaTimeIdx) {
    case 0: display.print(F("T/D:0.35ms")); break; 
    case 1: display.print(F("T/D:0.55ms")); break; 
    case 2: display.print(F("T/D:1.12ms")); break; 
    case 3: display.print(F("T/D:3.55ms")); break; 
    case 4: display.print(F("T/D:15.7ms")); break; 
  }
  
  // Frecuencímetro Integrado
  display.setCursor(102, 10);
  if (frecCalculada == 0) {
    display.print(F("0Hz"));
  } else if (frecCalculada >= 1000) {
    display.print((float)frecCalculada / 1000.0, 1);
    display.print(F("k"));
  } else {
    display.print(frecCalculada);
    display.print(F("H"));
  }
  
  display.drawHLine(0, 13, 128); // Línea divisoria superior

  // Dibujar ejes cartesianos de referencia (punteados)
  for (int x = 0; x < 128; x += 4) { display.drawPixel(x, 39); }
  for (int y = 16; y < 64; y += 4) { display.drawPixel(64, y); }
  display.drawVLine(0, 36, 7);   
  display.drawVLine(127, 36, 7); 

  // Dibujo continuo de la onda capturada
  for (int i = 0; i < 127; i++) {
    display.drawLine(i, muestras[i], i + 1, muestras[i + 1]);
  }
  
  display.sendBuffer();
}

void mostrarInductometroOLED() {
  if (millis() - lastRefresh > 250) {
    lastRefresh = millis();
    
    digitalWrite(pinInductOut, HIGH); delay(5);
    digitalWrite(pinInductOut, LOW);  delayMicroseconds(2); 
    
    double pulse = pulseIn(pinInductIn, HIGH, 50000);
    
    display.clearBuffer();
    display.setFont(u8g2_font_6x10_tf);
    display.setCursor(0, 10);
    display.print(F("MODO: INDUCTOR"));
    display.drawHLine(0, 14, 128);
    
    if (pulse > 1.0) { 
      double capacitance = 1.48E-6; 
      double frequency = 1.E6 / (2.0 * pulse);
      double inductance = 1.0 / (capacitance * frequency * frequency * 39.478);
      
      double L_final_uH = (inductance * 1.E6 * FACTOR_CALIBRACION) - INDUCTANCIA_PARASITA;
      if (L_final_uH < 0) L_final_uH = 0.0;
      
      display.setFont(u8g2_font_logisoso16_tr);
      display.setCursor(0, 44);
      display.print(L_final_uH, 1); 
      display.print(F(" uH"));
    } else {
      display.setCursor(0, 36);
      display.print(F("Inserte L..."));
    }
    display.sendBuffer();
  }
}