// P2 · Node BLE + Wi-Fi (ex. 1-5): GATT propi, provisioning amb NVS, restabliment de fàbrica,
// DHT22 per BLE i telemetria POST a Node-RED. Placa: M5AtomS3.
// Llibreries: M5Unified, ArduinoJson 7, DHT sensor library (Adafruit) + Adafruit Unified Sensor

#include <WiFi.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <M5Unified.h>
#include <DHT.h>
#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEServer.h>
#if ESP_ARDUINO_VERSION_MAJOR < 3
#include <BLE2902.h>  // al core 3.x el CCCD es crea sol
#endif

// ---------- Configuració ----------
#define LED_PIN 5
#define DHT_PIN 6  // DHT22 al G6
#define DHT_TIPUS DHT22
#define RASPBERRY_IP "10.11.2.57"  // <-- IP del Raspberry (canvia cada cop)
#define NODE_ID "p2-node"
#define URL_TELEMETRIA "http://" RASPBERRY_IP ":1880/api/telemetria"
#define NVS_NAMESPACE "wifi"
#define NOM_BLE "P2-Node"

#define UUID_SERVEI "eaaffcbe-8038-4ff9-9a46-5f6817a91637" //identificador del GATT
#define UUID_CRED "2b461a99-8415-41d9-bf48-d017397a587d"
#define UUID_ESTAT "0593c17a-bf21-4bed-be6c-1ab4024c6c7e"
#define UUID_DADES "c66e07dc-b605-430f-ada0-2e4d4e0759d4"
#define PROP_LLEGIR_NOTIF (BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY)

const uint32_t T_INTENT_MS = 10000;     // límit de temps per intent de connexió
const int N_INTENTS = 3;
const uint32_t T_AVIS_MS = 3000;        // el compte enrere surt a partir d'aquí
const uint32_t T_RESET_MS = 5000;       // restabliment si es manté més d'aquest temps
const uint32_t T_XARXA_CAU = 10000;     // temps sense Wi-Fi abans de reconnectar
const uint32_t T_SENSOR_MS = 2000;      // el DHT22 no admet lectures més ràpides
const uint32_t T_ENVIAMENT_MS = 10000;  // període del POST a Node-RED
const uint16_t T_HTTP_MS = 2000;        // temps d'espera de connexió i resposta

// ---------- Estat global ----------
enum Estat { SENSE_CREDENCIALS, CONNECTANT, OPERATIU };
const char* const NOM_ESTAT[] = { "SENSE CREDENCIALS", "CONNECTANT", "OPERATIU" };

Estat estat = SENSE_CREDENCIALS;
String textEstat, pendJson;  // pendJson acumula l'escriptura BLE (pot arribar trossejada)
bool avis = false;           // compte enrere del restabliment visible
int ultRestant = -1;
uint32_t tPrem = 0, tRebut = 0, tUltim = 0, enviaments = 0, fallits = 0;
float ultT = NAN, ultH = NAN;  // darrera lectura vàlida del DHT22

DHT dht(DHT_PIN, DHT_TIPUS);
BLEServer* pServer = nullptr;
BLECharacteristic *pEstat = nullptr, *pDades = nullptr;

// ---------- Pantalla ----------
void pinta() {
  ultRestant = -1;
  if (avis) return;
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

void compteEnrere(int restant) {
  if (restant == ultRestant) return;
  ultRestant = restant;
  auto& d = M5.Display;
  d.fillScreen(TFT_ORANGE);
  d.setTextColor(TFT_BLACK, TFT_ORANGE);
  d.setTextSize(2);
  d.setCursor(4, 20);
  d.printf("RESET EN\n%d s\n", restant);
  d.setTextSize(1);
  d.println("\nDeixa anar per cancel-lar");
}

// ---------- BLE: valor + notificació ----------
void publica(BLECharacteristic* c, const String& t) {
  if (!c) return;  // el BLE encara no està iniciat
  c->setValue((uint8_t*)t.c_str(), t.length());
  if (pServer->getConnectedCount()) c->notify();
}

void publicaEstat(const String& extra = "") {
  textEstat = String(NOM_ESTAT[estat]) + (extra.length() ? " " : "") + extra;
  publica(pEstat, textEstat);
  Serial.printf("[ESTAT] %s\n", textEstat.c_str());
  pinta();
}

// ---------- Restabliment de fàbrica ----------
void restabliment() {
  Preferences p;
  p.begin(NVS_NAMESPACE, false);
  p.clear();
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
  if (M5.BtnA.isPressed()) {
    if (!tPrem) tPrem = millis();
    uint32_t h = millis() - tPrem;
    if (h > T_RESET_MS) restabliment();
    avis = h >= T_AVIS_MS;
    if (avis) compteEnrere((T_RESET_MS - h + 999) / 1000);
  } else if (tPrem) {  // deixat anar abans de temps: no passa res
    tPrem = 0;
    if (avis) {
      avis = false;
      pinta();
    }
  }
  uint32_t mig = avis ? 50 : (estat == CONNECTANT ? 100 : 250);  // ~10 Hz / 5 Hz / 2 Hz
  digitalWrite(LED_PIN, (estat == OPERATIU && !avis) || (millis() / mig) % 2);  // fix si OPERATIU
}

void espera(uint32_t ms) {
  for (uint32_t t0 = millis(); millis() - t0 < ms;) {
    tickUI();
    delay(5);
  }
}

// ---------- Wi-Fi ----------
bool provaConnexio(const String& ssid, const String& clau) {
  for (int i = 1; i <= N_INTENTS; i++) {
    // la clau no s'imprimeix mai: només la longitud
    Serial.printf("[WIFI] intent %d/%d  SSID=%s  clau=%u car.\n", i, N_INTENTS, ssid.c_str(), (unsigned)clau.length());
    WiFi.disconnect(true);
    espera(200);
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid.c_str(), clau.c_str());
    for (uint32_t t0 = millis(); WiFi.status() != WL_CONNECTED && millis() - t0 < T_INTENT_MS;) espera(10);
    if (WiFi.status() == WL_CONNECTED) return true;
    Serial.println("[WIFI] intent fallit");
  }
  WiFi.disconnect(true);
  return false;
}

// ---------- BLE ----------
class SrvCb : public BLEServerCallbacks {
  void onDisconnect(BLEServer*) override { BLEDevice::startAdvertising(); }
};

class CredCb : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* c) override {
    if (estat != SENSE_CREDENCIALS) return;  // ignora escriptures mentre connecta
    if (!pendJson.length()) tRebut = millis();
    pendJson += String(c->getValue().c_str());  // es processa al loop(), no aquí
    tUltim = millis();
  }
};

BLECharacteristic* creaCaracteristica(BLEService* s, const char* uuid, uint32_t props) {
  BLECharacteristic* c = s->createCharacteristic(uuid, props);
#if ESP_ARDUINO_VERSION_MAJOR < 3
  if (props & BLECharacteristic::PROPERTY_NOTIFY) c->addDescriptor(new BLE2902());
#endif
  return c;
}

void iniciaBle() {
  if (!pServer) {
    BLEDevice::init(NOM_BLE);
    BLEDevice::setMTU(247);  // cal per notificar la IP (>20 bytes) i rebre el JSON sencer
    pServer = BLEDevice::createServer();
    pServer->setCallbacks(new SrvCb());
    BLEService* s = pServer->createService(UUID_SERVEI);
    creaCaracteristica(s, UUID_CRED, BLECharacteristic::PROPERTY_WRITE)->setCallbacks(new CredCb());
    pEstat = creaCaracteristica(s, UUID_ESTAT, PROP_LLEGIR_NOTIF);
    pDades = creaCaracteristica(s, UUID_DADES, PROP_LLEGIR_NOTIF);
    s->start();
    BLEDevice::getAdvertising()->addServiceUUID(UUID_SERVEI);
    BLEDevice::getAdvertising()->setScanResponse(true);
    publica(pEstat, textEstat);
    Serial.printf("[BLE] adreça: %s\n", BLEDevice::getAddress().toString().c_str());
  }
  BLEDevice::startAdvertising();
  Serial.println("[BLE] anunci actiu");
}

// ---------- Sensor DHT22 (ex. 4) ----------
void llegeixSensor() {
  static uint32_t t = 0;
  if (millis() - t < T_SENSOR_MS) return;
  t = millis();
  ultH = dht.readHumidity();
  ultT = dht.readTemperature();
  if (isnan(ultH) || isnan(ultT)) {
    ultT = ultH = NAN;
    Serial.println("[DHT] lectura fallida");
    return;
  }
  String json = "{\"t\":" + String(ultT, 1) + ",\"h\":" + String(ultH, 1) + "}";
  Serial.println("[DHT] " + json);
  publica(pDades, json);
}

// ---------- Telemetria a Node-RED (ex. 5) ----------
void enviaTelemetria() {
  static uint32_t t = 0;
  if (estat != OPERATIU || WiFi.status() != WL_CONNECTED || millis() - t < T_ENVIAMENT_MS) return;
  t = millis();
  if (isnan(ultT)) {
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
  String res = codi > 0 ? String(codi) : "error " + String(codi) + " (" + HTTPClient::errorToString(codi) + ")";
  Serial.printf("[HTTP] POST -> %s  (enviats=%lu, fallits=%lu)\n", res.c_str(), (unsigned long)enviaments, (unsigned long)fallits);
}

// ---------- Màquina d'estats ----------
void passaAOperatiu() {
  estat = OPERATIU;
  publicaEstat(WiFi.localIP().toString());
  espera(400);  // deixa temps perquè la notificació arribi
  if (!pServer) iniciaBle();  // arrencada amb credencials desades: el BLE també ha d'estar actiu
}

void arrencaAmbDesades() {
  Preferences p;
  p.begin(NVS_NAMESPACE, true);
  String ssid = p.getString("ssid", ""), clau = p.getString("clau", "");
  p.end();
  if (ssid.length()) {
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

void processaCredencials(JsonDocument& doc, DeserializationError err) {
  pendJson = "";
  if (err) { publicaEstat("(JSON INVALID)"); return; }
  if (!doc["ssid"].is<const char*>() || !doc["clau"].is<const char*>()) { publicaEstat("(FALTEN CAMPS)"); return; }
  String ssid = doc["ssid"].as<String>(), clau = doc["clau"].as<String>();
  if (ssid.length() < 1 || ssid.length() > 32 || (clau.length() != 0 && (clau.length() < 8 || clau.length() > 63))) {
    publicaEstat("(VALORS INVALIDS)");
    return;
  }

  estat = CONNECTANT;
  publicaEstat();  // notificació immediata
  if (!provaConnexio(ssid, clau)) {
    estat = SENSE_CREDENCIALS;
    publicaEstat("(WIFI KO)");
    return;
  }
  Preferences p;
  p.begin(NVS_NAMESPACE, false);
  p.putString("ssid", ssid);
  p.putString("clau", clau);
  p.end();
  Serial.printf("[TEMPS] escriptura -> IP: %lu ms\n", (unsigned long)(millis() - tRebut));
  passaAOperatiu();
}

void setup() {
  M5.begin(M5.config());
  Serial.begin(115200);
  pinMode(LED_PIN, OUTPUT);
  Serial.println("\n== P2 · node ==");
  dht.begin();
  arrencaAmbDesades();
}

void loop() {
  tickUI();
  llegeixSensor();
  enviaTelemetria();

  if (estat == SENSE_CREDENCIALS && pendJson.length()) {  // espera el JSON sencer (o 500 ms sense rebre res)
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, pendJson);
    if (err != DeserializationError::IncompleteInput || millis() - tUltim > 500) processaCredencials(doc, err);
  }

  if (estat == OPERATIU) {
    static uint32_t tCaigut = 0;
    if (WiFi.status() == WL_CONNECTED) tCaigut = 0;
    else if (!tCaigut) tCaigut = millis();
    else if (millis() - tCaigut > T_XARXA_CAU) {  // xarxa cau -> CONNECTANT
      tCaigut = 0;
      Serial.println("[WIFI] xarxa caiguda, reconnectant");
      arrencaAmbDesades();
    }
  }
  delay(5);
}
