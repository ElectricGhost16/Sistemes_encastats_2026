
#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <M5Unified.h>
#include <DHT.h>
#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEServer.h>
#if ESP_ARDUINO_VERSION_MAJOR < 3 //A vegades no m'anava bé i aixo m'ho ha solucionat
#include <BLE2902.h>  
#endif

// ---------- Configuració ----------
#define LED_PIN 5
#define DHT_PIN 6  // DHT22 al G6
#define DHT_TIPUS DHT22
#define RASPBERRY_IP "10.16.129.8"  // <-- IP del Raspberry (canvia cada cop)
#define NODE_ID "p2-node"
#define URL_TELEMETRIA "http://" RASPBERRY_IP ":1880/api/telemetria"
#define NVS_NAMESPACE "wifi"
#define NOM_BLE "P2-Node"

// UUID de 128 bits generats a l'atzar
#define UUID_SERVEI "eaaffcbe-8038-4ff9-9a46-5f6817a91637"
#define UUID_CRED "2b461a99-8415-41d9-bf48-d017397a587d"
#define UUID_ESTAT "0593c17a-bf21-4bed-be6c-1ab4024c6c7e"
#define UUID_TEMP "c66e07dc-b605-430f-ada0-2e4d4e0759d4"

const uint32_t T_INTENT_MS = 10000;  // límit de temps per intent de connexió
const int N_INTENTS = 3;
const uint32_t T_AVIS_MS = 3000;        // realimentació visible a partir d'aquí
const uint32_t T_RESET_MS = 5000;       // restabliment si es manté més d'aquest temps
const uint32_t T_XARXA_CAU = 10000;     // temps sense Wi-Fi abans de reconnectar
const uint32_t T_SENSOR_MS = 2000;      // el DHT22 no admet lectures més ràpides
const uint32_t T_ENVIAMENT_MS = 10000;  // període del POST a Node-RED
const uint16_t T_HTTP_MS = 2000;        // temps d'espera de connexió i resposta

// ---------- Estat ----------
enum Estat : uint8_t { SENSE_CREDENCIALS,
                       CONNECTANT,
                       OPERATIU };
const char* const NOM_ESTAT[] = { "SENSE CREDENCIALS", "CONNECTANT", "OPERATIU" };

Estat estat = SENSE_CREDENCIALS;
String textEstat = "";
bool avisReset = false;

BLEServer* pServer = nullptr;
BLECharacteristic* pEstat = nullptr;
BLECharacteristic* pTemp = nullptr;
DHT dht(DHT_PIN, DHT_TIPUS);
float ultT = NAN, ultH = NAN;  // darrera lectura vàlida del DHT22
uint32_t enviaments = 0, fallits = 0;
bool bleInit = false;
volatile bool clientConnectat = false;

volatile bool credsPendents = false;
String pendJson;
uint32_t tRebut = 0;
volatile uint32_t tUltim = 0;  // instant de l'últim tros rebut

// ---------- Pantalla ----------
void pinta() {
  if (avisReset) return;
  auto& d = M5.Display;
  d.fillScreen(TFT_BLACK);
  d.setTextColor(TFT_WHITE, TFT_BLACK);
  d.setTextWrap(true);
  d.setTextSize(2);
  d.setCursor(4, 8);
  d.println(textEstat);
  if (estat == OPERATIU) {
    d.setTextSize(1);
    d.setCursor(4, 100);
    d.print("IP: ");
    d.println(WiFi.localIP());
  }
}

// ---------- Estat + notificació ----------
void publicaEstat(const String& extra = "") {
  String t = NOM_ESTAT[estat];
  if (extra.length()) {
    t += " ";
    t += extra;
  }
  textEstat = t;
  if (pEstat) {
    pEstat->setValue((uint8_t*)t.c_str(), t.length());
    if (clientConnectat) pEstat->notify();
  }
  Serial.printf("[ESTAT] %s\n", t.c_str());
  pinta();
}

// ---------- Restabliment de fàbrica ----------
void restabliment() {
  Preferences p;
  p.begin(NVS_NAMESPACE, false);
  p.clear();  // esborra l'espai de noms
  p.end();
  Serial.println("[RESET] NVS esborrada, reiniciant");
  M5.Display.fillScreen(TFT_RED);
  M5.Display.setTextColor(TFT_WHITE, TFT_RED);
  M5.Display.setTextSize(2);
  M5.Display.setCursor(4, 40);
  M5.Display.println("RESTABLERT");
  delay(1000);
  ESP.restart();
}

// ---------- LED + polsador ----------
void tickUI() {
  M5.update();
  static bool premut = false;
  static uint32_t tPrem = 0;
  static int ultRestant = -1;

  if (M5.BtnA.isPressed()) {
    if (!premut) {
      premut = true;
      tPrem = millis();
      ultRestant = -1;
    }
    uint32_t h = millis() - tPrem;
    if (h > T_RESET_MS) restabliment();
    if (h >= T_AVIS_MS) {
      avisReset = true;
      int restant = (int)((T_RESET_MS - h + 999) / 1000);
      if (restant != ultRestant) {
        ultRestant = restant;
        auto& d = M5.Display;
        d.fillScreen(TFT_ORANGE);
        d.setTextColor(TFT_BLACK, TFT_ORANGE);
        d.setTextSize(2);
        d.setCursor(4, 20);
        d.println("RESET EN");
        d.printf("%d s\n", restant);
        d.setTextSize(1);
        d.println("\nDeixa anar per cancel-lar");
      }
    }
  } else if (premut) {
    premut = false;
    if (avisReset) {
      avisReset = false;
      pinta();
    }  // deixat anar abans de temps: res no passa
  }

  if (LED_PIN >= 0) {
    bool on;
    if (avisReset) on = (millis() / 50) % 2;  // 10 Hz
    else if (estat == OPERATIU) on = true;    // fix
    else {
      uint32_t mig = (estat == CONNECTANT) ? 100 : 250;  // 5 Hz / 2 Hz
      on = (millis() / mig) % 2;
    }
    digitalWrite(LED_PIN, on);
  }
}

void esperaUI(uint32_t ms) {
  uint32_t t0 = millis();
  while (millis() - t0 < ms) {
    tickUI();
    delay(5);
  }
}

// ---------- NVS ----------
bool carregaCredencials(String& ssid, String& clau) {
  Preferences p;
  p.begin(NVS_NAMESPACE, true);
  ssid = p.getString("ssid", "");
  clau = p.getString("clau", "");
  p.end();
  return ssid.length() > 0;
}

void desaCredencials(const String& ssid, const String& clau) {
  Preferences p;
  p.begin(NVS_NAMESPACE, false);
  p.putString("ssid", ssid);
  p.putString("clau", clau);
  p.end();
}

// ---------- Wi-Fi ----------
bool provaConnexio(const String& ssid, const String& clau) {
  for (int i = 1; i <= N_INTENTS; i++) {
    // la clau no s'imprimeix mai: només la longitud
    Serial.printf("[WIFI] intent %d/%d  SSID=%s  clau=%u car.\n",
                  i, N_INTENTS, ssid.c_str(), (unsigned)clau.length());
    WiFi.disconnect(true);
    esperaUI(200);
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid.c_str(), clau.c_str());
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < T_INTENT_MS) {
      tickUI();
      delay(10);
    }
    if (WiFi.status() == WL_CONNECTED) return true;
    Serial.println("[WIFI] intent fallit");
  }
  WiFi.disconnect(true);
  return false;
}

// ---------- BLE ----------
class SrvCb : public BLEServerCallbacks {
  void onConnect(BLEServer*) override {
    clientConnectat = true;
  }
  void onDisconnect(BLEServer*) override {
    clientConnectat = false;
    if (estat == SENSE_CREDENCIALS) BLEDevice::startAdvertising();
  }
};

class CredCb : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* c) override {
    if (estat != SENSE_CREDENCIALS) return;  // ignora escriptures mentre connecta
    if (pendJson.length() == 0) tRebut = millis();
    pendJson += String(c->getValue().c_str());  // acumula: l'escriptura pot arribar trossejada
    tUltim = millis();
    credsPendents = true;  // es processa al loop(), no aquí
  }
};

void iniciaBle() {
  if (!bleInit) {
    BLEDevice::init(NOM_BLE);
    BLEDevice::setMTU(247);  // cal per notificar la IP (>20 bytes) i rebre el JSON sencer
    pServer = BLEDevice::createServer();
    pServer->setCallbacks(new SrvCb());

    BLEService* s = pServer->createService(UUID_SERVEI);

    BLECharacteristic* pCred = s->createCharacteristic(UUID_CRED, BLECharacteristic::PROPERTY_WRITE);
    pCred->setCallbacks(new CredCb());

    pEstat = s->createCharacteristic(UUID_ESTAT,
                                     BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
#if ESP_ARDUINO_VERSION_MAJOR < 3
    pEstat->addDescriptor(new BLE2902());
#endif

    pTemp = s->createCharacteristic(UUID_TEMP,
                                    BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
#if ESP_ARDUINO_VERSION_MAJOR < 3
    pTemp->addDescriptor(new BLE2902());
#endif
    s->start();

    BLEAdvertising* adv = BLEDevice::getAdvertising();
    adv->addServiceUUID(UUID_SERVEI);
    adv->setScanResponse(true);
    bleInit = true;
    Serial.print("[BLE] adreça: ");
    Serial.println(BLEDevice::getAddress().toString().c_str());
  }
  BLEDevice::startAdvertising();
  Serial.println("[BLE] anunci actiu");
}

// OPERATIU: la ràdio és d'una sola i la comparteixen Wi-Fi i Bluetooth, així que s'atura l'anunci
void aturaBle() {
  if (!bleInit) return;
  BLEDevice::stopAdvertising();
  if (clientConnectat && pServer) pServer->disconnect(pServer->getConnId());
  Serial.println("[BLE] anunci aturat");
}

// ---------- Sensor DHT22 (ex. 4) ----------
void llegeixSensor() {
  static uint32_t t = 0;
  static int ultEnviat = -9999;  // dècimes de °C de l'última notificació
  if (millis() - t < T_SENSOR_MS) return;
  t = millis();
  float h = dht.readHumidity();
  float c = dht.readTemperature();
  if (isnan(h) || isnan(c)) {
    ultT = ultH = NAN;
    Serial.println("[DHT] lectura fallida");
    return;
  }
  ultT = c;
  ultH = h;
  String text = String(c, 1);  // text pla amb un decimal, p. ex. 23.4
  Serial.printf("[DHT] %s C  %.1f %%\n", text.c_str(), h);
  if (!pTemp) return;
  pTemp->setValue((uint8_t*)text.c_str(), text.length());  // el valor llegible sempre és l'últim
  int decimes = lround(c * 10);                            // es compara en dècimes enteres (evita errors de float)
  if (clientConnectat && decimes != ultEnviat) {           // només amb central connectat i valor canviat
    pTemp->notify();
    ultEnviat = decimes;
    Serial.printf("[BLE] temperatura notificada: %s\n", text.c_str());
  }
}

// ---------- Telemetria a Node-RED (ex. 5) ----------
void enviaTelemetria() {
  static uint32_t t = 0;
  if (estat != OPERATIU || WiFi.status() != WL_CONNECTED) return;
  if (millis() - t < T_ENVIAMENT_MS) return;
  t = millis();
  if (isnan(ultT) || isnan(ultH)) {
    Serial.println("[HTTP] sense lectura del DHT22, no s'envia");
    return;
  }

  JsonDocument doc;
  doc["id"] = NODE_ID;
  doc["temp"] = serialized(String(ultT, 1));
  doc["hum"] = serialized(String(ultH, 1));
  doc["rssi"] = WiFi.RSSI();
  doc["uptime"] = millis() / 1000;
  String cos;
  serializeJson(doc, cos);

  HTTPClient http;
  http.setConnectTimeout(T_HTTP_MS);
  http.setTimeout(T_HTTP_MS);
  http.begin(URL_TELEMETRIA);
  http.addHeader("Content-Type", "application/json");
  int codi = http.POST(cos);
  http.end();

  enviaments++;
  if (codi != 201) fallits++;
  if (codi > 0) Serial.printf("[HTTP] POST -> %d  (enviats=%lu, fallits=%lu)\n", codi, (unsigned long)enviaments, (unsigned long)fallits);
  else Serial.printf("[HTTP] POST -> error %d (%s)  (enviats=%lu, fallits=%lu)\n", codi, HTTPClient::errorToString(codi).c_str(), (unsigned long)enviaments, (unsigned long)fallits);
}

// JSON complet = claus obertes i tancades en igual nombre
bool jsonComplet(const String& s) {
  int o = 0, t = 0;
  for (size_t i = 0; i < s.length(); i++) {
    if (s[i] == '{') o++;
    else if (s[i] == '}') t++;
  }
  return o > 0 && o == t;
}

// ---------- Màquina d'estats ----------
void passaAOperatiu() {
  estat = OPERATIU;
  publicaEstat(WiFi.localIP().toString());
  esperaUI(400);  // deixa temps perquè la notificació arribi
  aturaBle();
}

void arrencaAmbDesades() {
  String ssid, clau;
  if (carregaCredencials(ssid, clau)) {
    estat = CONNECTANT;
    publicaEstat();
    if (provaConnexio(ssid, clau)) {
      passaAOperatiu();
      return;
    }
    Serial.println("[ESTAT] 3 intents fallits, torna a SENSE CREDENCIALS");
  }
  estat = SENSE_CREDENCIALS;
  iniciaBle();
  publicaEstat();
}

void processaCredencials() {
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, pendJson);
  pendJson = "";
  if (err) {
    publicaEstat("(JSON INVALID)");
    return;
  }

  if (!doc["ssid"].is<const char*>() || !doc["clau"].is<const char*>()) {
    publicaEstat("(FALTEN CAMPS)");
    return;
  }
  String ssid = doc["ssid"].as<const char*>();
  String clau = doc["clau"].as<const char*>();
  if (ssid.length() < 1 || ssid.length() > 32 || (clau.length() != 0 && (clau.length() < 8 || clau.length() > 63))) {
    publicaEstat("(VALORS INVALIDS)");
    return;
  }

  estat = CONNECTANT;
  publicaEstat();  // notificació immediata
  if (provaConnexio(ssid, clau)) {
    desaCredencials(ssid, clau);
    Serial.printf("[TEMPS] escriptura -> IP: %lu ms\n", (unsigned long)(millis() - tRebut));
    passaAOperatiu();
  } else {
    estat = SENSE_CREDENCIALS;
    publicaEstat("(WIFI KO)");
  }
}

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  Serial.begin(115200);
  if (LED_PIN >= 0) pinMode(LED_PIN, OUTPUT);
  Serial.println("\n== P2 · node ==");
  dht.begin();
  arrencaAmbDesades();
}

void loop() {
  tickUI();
  llegeixSensor();
  enviaTelemetria();
  if (estat == SENSE_CREDENCIALS && credsPendents && (jsonComplet(pendJson) || millis() - tUltim > 500)) {
    credsPendents = false;
    processaCredencials();
  }
  if (estat == OPERATIU) {
    static uint32_t tCaigut = 0;
    if (WiFi.status() == WL_CONNECTED) tCaigut = 0;
    else if (tCaigut == 0) tCaigut = millis();
    else if (millis() - tCaigut > T_XARXA_CAU) {  // xarxa cau -> CONNECTANT
      tCaigut = 0;
      Serial.println("[WIFI] xarxa caiguda, reconnectant");
      arrencaAmbDesades();
    }
  }
  delay(5);
}
