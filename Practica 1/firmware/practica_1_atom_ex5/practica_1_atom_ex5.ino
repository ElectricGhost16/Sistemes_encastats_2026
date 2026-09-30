#include <M5Unified.h>
#include <DHT.h>

// ---------- Pins ----------
const int ledPin = 5;  // LED extern de 5 mm + resistència de 220 ohm
const int dhtPin = 6;  // línia de dades del DHT22 (+ pull-up 10 kohm a 3V3)

#define DHTTYPE DHT22
DHT dht(dhtPin, DHTTYPE);

// ---------- Temporitzacions (ms) ----------
const unsigned long slowIntervalMs = 1000;    // cadència lenta del LED
const unsigned long fastIntervalMs = 250;     // cadència ràpida del LED
const unsigned long reportIntervalMs = 1000;  // informe d'estat pel sèrie
const unsigned long debounceMs = 50;          // temps antirebot del polsador
const unsigned long dhtIntervalMs = 2000;     // lectura del DHT22 (mínim 2000 ms o 500 ms)
//const unsigned long dhtIntervalMs = 500; 
// ---------- Proves del DHT22 ----------
const int samplesPerBatch = 100;  // lectures per calcular la taxa de fallades
const bool forceRead = false;     // true = obliga a llegir el sensor físicament
                                  // (per a la prova de llegir més sovint de 2 s)

// ---------- Estat i dades globals ----------
unsigned long lastToggleMillis = 0;  // últim canvi d'estat del LED (ms)
unsigned long lastReportMillis = 0;  // últim informe enviat pel sèrie (ms)
unsigned long lastDhtMillis = 0;     // última lectura del DHT22 (ms)
bool ledState = false;               // estat actual del LED
bool fastMode = false;               // false = lenta (1 s), true = ràpida (0,25 s)
bool displayDirty = true;  // true = cal repintar la pantalla

float temperature = NAN;  // última temperatura vàlida (°C)
float humidity = NAN;     // última humitat vàlida (%)
int readingsInBatch = 0;  // lectures fetes en la tanda actual
int failsInBatch = 0;     // lectures fallides en la tanda actual
int totalFails = 0;       // fallades acumulades des de l'inici
int totalReadings = 0;    // lectures acumulades des de l'inici

// ---------- Declaració de funcions ----------
void updateDisplay();  // mostra la cadència actual a la pantalla
void reportSerial();   // envia estat i temps d'activitat pel port sèrie
void readDht();        // llegeix el DHT22 i gestiona els errors

void setup() {
  // inicialització sèrie i hardware
  Serial.begin(115200);
  M5.begin();
  M5.BtnA.setDebounceThresh(debounceMs);

  pinMode(ledPin, OUTPUT);
  digitalWrite(ledPin, LOW);

  dht.begin();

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
    fastMode = !fastMode;
    displayDirty = true;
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
    displayDirty = true;               // l'estat del LED ha canviat
  }

  /////////////////// DHT22 //////////////////////
  if (currentMillis - lastDhtMillis >= dhtIntervalMs) {
    lastDhtMillis = currentMillis;
    readDht();
    displayDirty = true;               // hi ha valors nous
  }

  /////////////////// Pantalla //////////////////////
  if (displayDirty) {
    displayDirty = false;
    updateDisplay();
  }
  /////////////////// Sèrie //////////////////////
  if (currentMillis - lastReportMillis >= reportIntervalMs) {
    lastReportMillis = currentMillis;
    reportSerial();
  }
}

// Mostra la cadència actual a la pantalla (només es crida quan canvia)
// Dibuixa temperatura, humitat i estat del LED sense pampallugues:
// el text s'escriu sobre el fons negre (sense esborrar tota la pantalla)
void updateDisplay() {
  M5.Display.setTextSize(2);
  M5.Display.setTextColor(TFT_WHITE, TFT_BLACK);  // text blanc amb fons negre

  M5.Display.setCursor(0, 5);
  M5.Display.print("Blink:");
  M5.Display.print(fastMode ? "Rap " : "Len ");

  M5.Display.setCursor(0, 35);
  M5.Display.print("T:");
  if (isnan(temperature)) M5.Display.print("--.-  ");
  else M5.Display.printf("%.1fC ", temperature);

  M5.Display.setCursor(0, 65);
  M5.Display.print("H:");
  if (isnan(humidity)) M5.Display.print("--.-  ");
  else M5.Display.printf("%.1f%% ", humidity);

  M5.Display.setCursor(0, 95);
  M5.Display.setTextColor(ledState ? TFT_GREEN : TFT_RED, TFT_BLACK);
  M5.Display.print(ledState ? "LED ON  " : "LED OFF ");
}

// Llegeix temperatura i humitat; si falla (NaN) ho compta i ho indica
void readDht() {
  float h = dht.readHumidity(forceRead);
  float t = dht.readTemperature(false, forceRead);

  readingsInBatch++;
  totalReadings++;

  if (isnan(h) || isnan(t)) {
    failsInBatch++;
    totalFails++;
    Serial.println("DHT22: lectura fallida (NaN)");
  } else {
    humidity = h;
    temperature = t;
    Serial.print("DHT22: ");
    Serial.print(temperature, 1);
    Serial.print(" C | ");
    Serial.print(humidity, 1);
    Serial.println(" %");
  }

  // Cada 100 lectures, informe de la taxa de fallades
  if (readingsInBatch >= samplesPerBatch) {
    Serial.println("=====================================");
    Serial.print("Fallades: ");
    Serial.print(failsInBatch);
    Serial.print(" de ");
    Serial.print(samplesPerBatch);
    Serial.print(" (");
    Serial.print(100.0 * failsInBatch / samplesPerBatch, 1);
    Serial.println(" %)");
    Serial.println("=====================================");
    readingsInBatch = 0;
    failsInBatch = 0;
  }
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