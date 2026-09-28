
#include <M5Unified.h>

// ---------- Pins ----------
const int ledPin = 5;//es el pin G6  // LED extern de 5 mm + resistència de 220 ohm

// ---------- Temporitzacions (ms) ----------
const unsigned long slowIntervalMs = 1000;   // cadència lenta
const unsigned long fastIntervalMs = 250;    // cadència ràpida
const unsigned long reportIntervalMs = 1000; // cada quant s'envia l'estat pel sèrie
const unsigned long debounceMs = 50;         // temps antirebot del polsador

// ---------- Estat i dades globals ----------
unsigned long lastToggleMillis = 0;  // últim canvi d'estat del LED (ms)
unsigned long lastReportMillis = 0;  // últim informe enviat pel sèrie (ms)
bool ledState = false;               // estat actual del LED
bool fastMode = false;               // false = lenta (1 s), true = ràpida (0,25 s)

// ---------- Declaració de funcions ----------
void updateDisplay();  // mostra la cadència actual a la pantalla
void reportSerial();   // envia estat i temps d'activitat pel port sèrie

void setup() {
  // inicialització sèrie i hardware
  Serial.begin(115200);
  M5.begin();

  // El polsador de l'Atom (BtnA) es llegeix amb pull-up intern.
  // L'antirebot es fa per programari amb un temps mínim de 50 ms.
  M5.BtnA.setDebounceThresh(debounceMs);

  pinMode(ledPin, OUTPUT);
  digitalWrite(ledPin, LOW);

  // Preparar pantalla: mida de text i missatge inicial
  M5.Display.setTextSize(2);
  updateDisplay();

  Serial.println("Node AtomS3R iniciat");
}

void loop() {

  // Actualitzem l'estat dels botons i la interfície M5
  M5.update();

  /////////////////// Polsador //////////////////////
  if (M5.BtnA.wasPressed()) {
    fastMode = !fastMode;  // alterna entre cadència lenta i ràpida
    updateDisplay();
    Serial.print("Polsador premut -> cadencia ");
    Serial.println(fastMode ? "rapida" : "lenta");
  }

  /////////////////// Blink del LED //////////////////////
  unsigned long currentMillis = millis();
  unsigned long intervalMs = fastMode ? fastIntervalMs : slowIntervalMs;

  if (currentMillis - lastToggleMillis >= intervalMs) {
    lastToggleMillis = currentMillis;
    ledState = !ledState;
    digitalWrite(ledPin, ledState);
  }

  /////////////////// Sèrie //////////////////////
  if (currentMillis - lastReportMillis >= reportIntervalMs) {
    lastReportMillis = currentMillis;
    reportSerial();
  }
}

// Mostra la cadència actual a la pantalla (només es crida quan canvia)
void updateDisplay() {
  M5.Display.fillScreen(TFT_BLACK);
  M5.Display.setCursor(0, 10);
  M5.Display.print("Blink:\n");
  M5.Display.print(fastMode ? "Rapida" : "Lenta");
}

// Envia l'estat del node i el temps d'activitat pel port sèrie
void reportSerial() {
  Serial.print("Uptime: ");
  Serial.print(millis() / 1000);
  Serial.print(" s | LED: ");
  Serial.print(ledState ? "ON" : "OFF");
  Serial.print(" | Cadencia: ");
  Serial.println(fastMode ? "rapida" : "lenta");
}
