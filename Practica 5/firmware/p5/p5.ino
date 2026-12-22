#include <WiFi.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <M5Unified.h>
#include <DHT.h>
#include <PubSubClient.h>
#include <time.h>
#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEServer.h>
#include <WebServer.h>
#include <Update.h>
#if ESP_ARDUINO_VERSION_MAJOR < 3
#include <BLE2902.h>  // al core 3.x el CCCD es crea sol
#endif

// ---------- Configuració ----------
#define LED_PIN 5
#define DHT_PIN 6  // DHT22 al G6
#define DHT_TIPUS DHT22
#define RASPBERRY_IP "10.11.3.44"  // <-- IP del Raspberry (canvia cada cop)
#define NODE_ID "p5-node"
#define MQTT_PORT 1883


#define PREFIX_TEMA "pkm"  // bloc B: pkm/<node>/telemetria/<magnitud>
#define NODE_TEMA "node01"
#define TEMA_ESTAT PREFIX_TEMA "/" NODE_TEMA "/estat"                  // retingut: online / offline (LWT)
#define TEMA_CFG PREFIX_TEMA "/" NODE_TEMA "/config/set"               // retingut: dashboard -> node
#define TEMA_ACK PREFIX_TEMA "/" NODE_TEMA "/config/ack"               // retingut: node -> dashboard
#define TEMA_CMD PREFIX_TEMA "/" NODE_TEMA "/cmd/transmissio"          // retingut: pause | resume
#define TEMA_TX PREFIX_TEMA "/" NODE_TEMA "/transmissio/estat"         // retingut: running | paused
#define TEMA_LL PREFIX_TEMA "/" NODE_TEMA "/config/llindars/set"       // retingut: dashboard -> node
#define TEMA_LL_ACK PREFIX_TEMA "/" NODE_TEMA "/config/llindars/ack"   // retingut: node -> dashboard
#define TEMA_ALM_T PREFIX_TEMA "/" NODE_TEMA "/alarma/temperatura"     // retingut: esdeveniment on/off
#define TEMA_ALM_H PREFIX_TEMA "/" NODE_TEMA "/alarma/humitat"         // retingut: esdeveniment on/off
#define NVS_NAMESPACE "wifi"
#define NOM_BLE "P5-Node"
#define MQTT_USER "node01"
#define MQTT_PASS "night"
#define UUID_SERVEI "eaaffcbe-8038-4ff9-9a46-5f6817a91637"
#define UUID_CRED "2b461a99-8415-41d9-bf48-d017397a587d"
#define UUID_ESTAT "0593c17a-bf21-4bed-be6c-1ab4024c6c7e"
#define UUID_DADES "c66e07dc-b605-430f-ada0-2e4d4e0759d4"
#define PROP_LLEGIR_NOTIF (BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY)
#define FIRMWARE_VERSION "0.0.4"

#define OTA_USER "admin"
#define OTA_PASS "night"

WebServer otaServer(80);

bool otaIniciada = false;
const uint32_t T_INTENT_MS = 10000;     // límit de temps per intent de connexió
const int N_INTENTS = 3;
const uint32_t T_AVIS_MS = 3000;        // el compte enrere surt a partir d'aquí
const uint32_t T_RESET_MS = 5000;       // restabliment si es manté més d'aquest temps
const uint32_t T_XARXA_CAU = 10000;     // temps sense Wi-Fi abans de reconnectar
const uint32_t T_SENSOR_MS = 2000;      // el DHT22 no admet lectures més ràpides
const uint32_t T_MQTT_REINTENT = 5000;  // espera entre intents de connexió al broker
const int PERIODE_MIN_S = 1;
const int PERIODE_MAX_S = 60;

// Rangs admesos per als llindars (rang de treball del DHT22)
const float LL_T_MIN = -40.0f, LL_T_MAX = 80.0f;
const float LL_H_MIN = 0.0f, LL_H_MAX = 100.0f;

// ---------- Estat global ----------
enum Estat { SENSE_CREDENCIALS, CONNECTANT, OPERATIU };
const char* const NOM_ESTAT[] = { "SENSE CREDENCIALS", "CONNECTANT", "OPERATIU" };

Estat estat = SENSE_CREDENCIALS;
String textEstat, pendJson;  // pendJson acumula l'escriptura BLE (pot arribar trossejada)
bool avis = false;           // compte enrere del restabliment visible
int ultRestant = -1;
uint32_t tPrem = 0, tRebut = 0, tUltim = 0;
float ultT = NAN, ultH = NAN;  // darrera lectura vàlida del DHT22
uint32_t tMqttMs = 10000;      // període de publicació efectiu (per defecte 10 s; configurable)
uint32_t tMqtt = 0;            // instant de l'última publicació
bool pausat = false;           // transmissió de telemetria aturada (ex. 5)

// Ex. 6 · llindars vigents (valors per defecte fins que arribi el retingut) i estat d'alarma
struct Llindars { float tMin, tMax, hMin, hMax; };
Llindars ll = { 10.0f, 30.0f, 20.0f, 70.0f };

struct Alarma {
  bool activa;     // fora de rang ara mateix
  bool publicada;  // l'esdeveniment d'aquest estat ja és al broker
  char tipus;      // 'M' = per sobre del màxim, 'm' = per sota del mínim
  float valor;     // darrera lectura vàlida
};
Alarma alm[2] = { { false, false, 'M', NAN }, { false, false, 'M', NAN } };  // 0 = temperatura, 1 = humitat
const char* const NOM_MAG[2] = { "temperatura", "humitat" };
const char* const NOM_PANT[2] = { "TEMPERATURA", "HUMITAT" };
const char* const UNITAT_MQTT[2] = { "°C", "%" };
const char* const UNITAT_PANT[2] = { "C", "%" };  // el tipus de lletra de la pantalla no té el símbol °

DHT dht(DHT_PIN, DHT_TIPUS);
WiFiClient wifiCli;
PubSubClient mqtt(wifiCli);


char clientId[24];  // estable entre reinicis: deriva de la MAC (eFuse)
BLEServer* pServer = nullptr;
BLECharacteristic *pEstat = nullptr, *pDades = nullptr;

// ---------- Pantalla ----------
bool hiHaAlarma() { return alm[0].activa || alm[1].activa; }

float limitAlarma(int i) {  // límit que s'ha superat
  if (i == 0) return alm[0].tipus == 'M' ? ll.tMax : ll.tMin;
  return alm[1].tipus == 'M' ? ll.hMax : ll.hMin;
}

// Pantalla d'alerta: fons vermell, nom de la magnitud i valor actual.
// Amb neteja=false només es reescriuen els textos (no parpelleja) quan arriba una lectura nova.
void dibuixaAlerta(bool neteja) {
  auto& d = M5.Display;
  if (neteja) d.fillScreen(TFT_RED);
  d.setTextColor(TFT_WHITE, TFT_RED);
  d.setTextWrap(false);
  int n = (alm[0].activa ? 1 : 0) + (alm[1].activa ? 1 : 0);
  int y = (n == 1) ? 24 : 4;
  for (int i = 0; i < 2; i++) {
    if (!alm[i].activa) continue;
    d.setTextSize(1.5f);
    d.setCursor(4, y);
    d.printf("%-11s", NOM_PANT[i]);
    d.setTextSize(2);
    d.setCursor(4, y + 16);
    d.printf("%.1f %s   ", alm[i].valor, UNITAT_PANT[i]);
    d.setTextSize(1);
    d.setCursor(4, y + 38);
    d.printf("%s %.1f   ", alm[i].tipus == 'M' ? "max" : "min", limitAlarma(i));
    y += 62;
  }
}

void pinta() {
  ultRestant = -1;
  if (avis) return;
  auto& d = M5.Display;
  if (estat == OPERATIU && hiHaAlarma()) {  // l'alerta té prioritat sobre la pantalla d'estat
    dibuixaAlerta(true);
    return;
  }
  d.fillScreen(TFT_BLACK);
  d.setTextColor(TFT_WHITE, TFT_BLACK);
  d.setTextWrap(true);
  d.setTextSize(2);
  d.setCursor(4, 8);
  d.println(textEstat);
  if (estat == OPERATIU) {
    d.setTextSize(1);
    d.setCursor(4, 64);
    d.printf("TX: %s", pausat ? "PAUSAT" : "running");
    d.setCursor(4, 80);
    d.printf("Periode: %lu s", (unsigned long)(tMqttMs / 1000));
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

void avaluaAlarmes(uint32_t tLect) {
  if (isnan(ultT) || isnan(ultH)) return;
  const float v[2] = { ultT, ultH };
  const float lo[2] = { ll.tMin, ll.hMin };
  const float hi[2] = { ll.tMax, ll.hMax };
  bool canvi[2] = { false, false };
  for (int i = 0; i < 2; i++) {
    Alarma& a = alm[i];
    a.valor = v[i];
    bool fora = v[i] < lo[i] || v[i] > hi[i];
    char tip = (v[i] > hi[i]) ? 'M' : 'm';
    if (fora != a.activa || (fora && tip != a.tipus)) {
      a.activa = fora;
      if (fora) a.tipus = tip;
      a.publicada = false;  // mqttFeina() publicarà l'esdeveniment (també si ara no hi ha MQTT)
      canvi[i] = true;
    }
  }
  if (canvi[0] || canvi[1]) {
    pinta();
    uint32_t dt = millis() - tLect;
    for (int i = 0; i < 2; i++) {
      if (!canvi[i]) continue;
      if (alm[i].activa)
        Serial.printf("[ALARMA] %s %s: %.1f (limit %.1f) -> lectura a pantalla: %lu ms\n", NOM_MAG[i],
                      alm[i].tipus == 'M' ? "MAX" : "MIN", alm[i].valor, limitAlarma(i), (unsigned long)dt);
      else
        Serial.printf("[ALARMA] %s dins de rang: %.1f -> alerta retirada: %lu ms\n", NOM_MAG[i], alm[i].valor,
                      (unsigned long)dt);
    }
  } else if (estat == OPERATIU && !avis && hiHaAlarma()) {
    dibuixaAlerta(false);  // refresca el valor sense parpellejar
  }
}

// ---------- Sensor DHT22 ----------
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
  uint32_t tLect = millis();  // lectura completada
  avaluaAlarmes(tLect);       // primer la pantalla; el BLE després
  String json = "{\"t\":" + String(ultT, 1) + ",\"h\":" + String(ultH, 1) + "}";
  Serial.println("[DHT] " + json);
  publica(pDades, json);
}

// ---------- Client MQTT (P3) ----------
void publicaAck(const String& id, bool ok) {
  JsonDocument d;
  d["id"] = id;
  d["param"] = "periode";
  d["valor"] = tMqttMs / 1000;  // sempre el valor efectivament aplicat
  d["ok"] = ok;
  char cos[128];
  serializeJson(d, cos, sizeof cos);
  mqtt.publish(TEMA_ACK, cos, true);  // retingut: el dashboard el veu en obrir-se
}

void publicaAckLlindars(const String& id, bool ok) {
  JsonDocument d;
  d["id"] = id;
  d["param"] = "llindars";
  JsonObject v = d["valor"].to<JsonObject>();  // sempre els valors efectivament aplicats
  v["t_min"] = ll.tMin;
  v["t_max"] = ll.tMax;
  v["h_min"] = ll.hMin;
  v["h_max"] = ll.hMax;
  d["ok"] = ok;
  char cos[200];
  serializeJson(d, cos, sizeof cos);
  mqtt.publish(TEMA_LL_ACK, cos, true);
}

void publicaTx() {
  mqtt.publish(TEMA_TX, pausat ? "paused" : "running", true);
}

void alRebreCmd(const uint8_t* payload, unsigned int n) {
  char c[12];
  if (n > sizeof c - 1) n = sizeof c - 1;
  memcpy(c, payload, n);
  c[n] = 0;
  if (!strcmp(c, "pause")) pausat = true;
  else if (!strcmp(c, "resume")) {
    pausat = false;
    tMqtt = 0;  // reprèn publicant de seguida
  } else {
    Serial.printf("[CMD] ordre desconeguda: %s\n", c);
    return;
  }
  Serial.printf("[CMD] transmissio %s\n", pausat ? "paused" : "running");
  publicaTx();
  pinta();
}

void alRebreLlindars(const uint8_t* payload, unsigned int n) {
  JsonDocument doc;
  if (deserializeJson(doc, payload, n)) {
    Serial.println("[LL] JSON invalid");
    return;
  }
  if (strcmp(doc["param"] | "", "llindars") != 0) return;
  String id = doc["id"] | "";
  JsonObject o = doc["valor"].as<JsonObject>();
  bool ok = false;
  if (!o.isNull() && o["t_min"].is<float>() && o["t_max"].is<float>() && o["h_min"].is<float>() &&
      o["h_max"].is<float>()) {
    float tm = o["t_min"].as<float>(), tM = o["t_max"].as<float>();
    float hm = o["h_min"].as<float>(), hM = o["h_max"].as<float>();
    ok = tm >= LL_T_MIN && tM <= LL_T_MAX && tm < tM && hm >= LL_H_MIN && hM <= LL_H_MAX && hm < hM;
    if (ok) ll = { tm, tM, hm, hM };
  }
  Serial.printf("[LL] T %.1f..%.1f  H %.1f..%.1f (%s)\n", ll.tMin, ll.tMax, ll.hMin, ll.hMax,
                ok ? "aplicat" : "rebutjat");
  if (ok) avaluaAlarmes(millis());  // re-avalua amb la darrera lectura: no cal esperar la següent
  publicaAckLlindars(id, ok);
}

void alRebre(char* tema, uint8_t* payload, unsigned int n) {
  if (!strcmp(tema, TEMA_CMD)) {
    alRebreCmd(payload, n);
    return;
  }
  if (!strcmp(tema, TEMA_LL)) {
    alRebreLlindars(payload, n);
    return;
  }
  JsonDocument doc;  // es parseja abans de publicar: publish() reutilitza el buffer de rebuda
  if (deserializeJson(doc, payload, n)) {
    Serial.println("[CFG] JSON invalid");
    return;
  }
  if (strcmp(doc["param"] | "", "periode") != 0) return;  // paràmetre desconegut
  String id = doc["id"] | "";
  JsonVariant v = doc["valor"];
  bool ok = v.is<int>() && v.as<int>() >= PERIODE_MIN_S && v.as<int>() <= PERIODE_MAX_S;
  if (ok) {
    tMqttMs = v.as<int>() * 1000UL;
    pinta();
  }
  Serial.printf("[CFG] periode=%lu s (%s)\n", (unsigned long)(tMqttMs / 1000), ok ? "aplicat" : "rebutjat");
  publicaAck(id, ok);
}

void iniciaMqtt() {
  snprintf(clientId, sizeof clientId, "p3-%012llx", (unsigned long long)ESP.getEfuseMac());
  mqtt.setServer(RASPBERRY_IP, MQTT_PORT);
  mqtt.setCallback(alRebre);
  mqtt.setBufferSize(384);
  mqtt.setSocketTimeout(2);  // s: no bloqueja el loop() si el broker no respon
  Serial.printf("[MQTT] client id: %s\n", clientId);

}

bool horaUtc(char* out, size_t n) {  // ISO 8601 en UTC; fals si NTP encara no ha sincronitzat
  time_t now = time(nullptr);
  if (now < 1700000000) return false;
  struct tm tm;
  gmtime_r(&now, &tm);
  strftime(out, n, "%Y-%m-%dT%H:%M:%SZ", &tm);
  return true;
}

void publicaMagnitud(const char* magnitud, float valor, const char* unitat, const char* ts) {
  char tema[64], cos[96];
  snprintf(tema, sizeof tema, PREFIX_TEMA "/" NODE_TEMA "/telemetria/%s", magnitud);
  snprintf(cos, sizeof cos, "{\"valor\":%.1f,\"unitat\":\"%s\",\"ts\":\"%s\"}", valor, unitat, ts);
  bool ok = mqtt.publish(tema, cos, false);  // QoS 0, sense retenció (bloc B)
  Serial.printf("[MQTT] %s %s -> %s\n", tema, cos, ok ? "ok" : "ERROR");
}

void publicaAlarmes() {
  for (int i = 0; i < 2; i++) {
    Alarma& a = alm[i];
    if (a.publicada || isnan(a.valor)) continue;
    JsonDocument d;
    d["estat"] = a.activa ? "on" : "off";
    if (a.activa) {
      d["tipus"] = (a.tipus == 'M') ? "max" : "min";
      d["limit"] = limitAlarma(i);
    }
    d["valor"] = a.valor;
    d["unitat"] = UNITAT_MQTT[i];
    char ts[24];
    if (horaUtc(ts, sizeof ts)) d["ts"] = ts;
    char cos[192];
    serializeJson(d, cos, sizeof cos);
    bool ok = mqtt.publish(i == 0 ? TEMA_ALM_T : TEMA_ALM_H, cos, true);
    Serial.printf("[ALARMA] publica %s %s -> %s\n", NOM_MAG[i], cos, ok ? "ok" : "ERROR");
    if (ok) a.publicada = true;
  }
}

void mqttFeina() {
  if (estat != OPERATIU || WiFi.status() != WL_CONNECTED) return;
  if (!mqtt.connected()) {
    static uint32_t tInt = 0;
    if (tInt && millis() - tInt < T_MQTT_REINTENT) return;
    tInt = millis();
    Serial.printf("[MQTT] connectant a %s:%d\n", RASPBERRY_IP, MQTT_PORT);
    // LWT: si el node desapareix sense DISCONNECT, el broker publica "offline" retingut en nom seu
    if (mqtt.connect(clientId, MQTT_USER, MQTT_PASS, TEMA_ESTAT, 1, true, "offline")) {
      mqtt.publish(TEMA_ESTAT, "online", true);  // retingut: qui es connecti més tard el veu al moment
      mqtt.subscribe(TEMA_CFG, 1);               // el retingut arriba sol: recupera el període en reiniciar
      mqtt.subscribe(TEMA_CMD, 1);               // idem per a l'estat de transmissió
      mqtt.subscribe(TEMA_LL, 1);                // idem per als llindars
      publicaTx();
      for (auto& a : alm) a.publicada = false;   // resincronitza: esborra alarmes retingudes obsoletes
      Serial.println("[MQTT] connectat, estat online");
    } else Serial.printf("[MQTT] connexió fallida (state=%d)\n", mqtt.state());
    return;
  }
  mqtt.loop();  // manté connexió, keepalive i subscripcions encara que estigui pausat
  publicaAlarmes();  // les alarmes es publiquen també amb la transmissió aturada
  if (pausat) return;

  if (millis() - tMqtt < tMqttMs) return;
  tMqtt = millis();
  if (isnan(ultT) || isnan(ultH)) {
    Serial.println("[MQTT] sense lectura del DHT22, no es publica");
    return;
  }
  char ts[24];
  if (!horaUtc(ts, sizeof ts)) {
    Serial.println("[MQTT] hora NTP encara no sincronitzada, no es publica");
    return;
  }
  publicaMagnitud("temperatura", ultT, "°C", ts);
  publicaMagnitud("humitat", ultH, "%", ts);
}


// ---------- Màquina d'estats ----------
void passaAOperatiu() {
  estat = OPERATIU;
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  iniciaOTA();
  publicaEstat(WiFi.localIP().toString());
  espera(400);
  if (!pServer) iniciaBle();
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
// =====================================
// SERVIDOR OTA
// =====================================

bool autenticaOTA() {
  if (otaServer.authenticate(OTA_USER, OTA_PASS)) {
    return true;
  }

  otaServer.requestAuthentication();
  return false;
}

// -------------------------------------

void iniciaOTA() {

  if (otaIniciada) return;

  // Permetre CORS per consultar la versió
  otaServer.on("/version", HTTP_OPTIONS, []() {
    otaServer.sendHeader("Access-Control-Allow-Origin", "*");
    otaServer.sendHeader("Access-Control-Allow-Methods", "GET, OPTIONS");
    otaServer.sendHeader("Access-Control-Allow-Headers", "Authorization, Content-Type");
    otaServer.send(204);
  });

  // Consultar versió actual
  otaServer.on("/version", HTTP_GET, []() {

    if (!autenticaOTA()) return;

    otaServer.sendHeader("Access-Control-Allow-Origin", "*");

    otaServer.send(
      200,
      "application/json",
      String("{\"version\":\"") + FIRMWARE_VERSION + "\"}"
    );
  });

  // Permetre CORS per actualitzar el firmware
  otaServer.on("/update", HTTP_OPTIONS, []() {

    otaServer.sendHeader("Access-Control-Allow-Origin", "*");
    otaServer.sendHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
    otaServer.sendHeader("Access-Control-Allow-Headers", "Content-Type, Authorization");

    otaServer.send(204);
  });

  // Rebre el firmware
  otaServer.on(
    "/update",
    HTTP_POST,

    // Quan acaba la pujada
    []() {

      if (!autenticaOTA()) return;

      otaServer.sendHeader("Access-Control-Allow-Origin", "*");

      if (Update.hasError()) {

        otaServer.send(
          500,
          "text/plain",
          "ERROR: No s'ha pogut instal·lar el firmware"
        );

        return;
      }

      otaServer.send(
        200,
        "text/plain",
        "Firmware instal·lat correctament. Reiniciant..."
      );

      delay(1000);
      ESP.restart();
    },

    // Rebre les dades del fitxer
    []() {

      if (!autenticaOTA()) return;

      HTTPUpload& upload = otaServer.upload();

      if (upload.status == UPLOAD_FILE_START) {

        Serial.printf("[OTA] Inici: %s\n", upload.filename.c_str());

        if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
          Update.printError(Serial);
        }

      } 
      else if (upload.status == UPLOAD_FILE_WRITE) {

        size_t escrit = Update.write(
          upload.buf,
          upload.currentSize
        );

        if (escrit != upload.currentSize) {
          Update.printError(Serial);
        }

      } 
      else if (upload.status == UPLOAD_FILE_END) {

        if (Update.end(true)) {

          Serial.printf(
            "[OTA] Firmware rebut: %u bytes\n",
            upload.totalSize
          );

        } 
        else {

          Update.printError(Serial);

        }

      } 
      else if (upload.status == UPLOAD_FILE_ABORTED) {

        Update.abort();

        Serial.println("[OTA] Actualització cancel·lada");
      }
    }
  );

  otaServer.begin();

  otaIniciada = true;

  Serial.println("[OTA] Servidor HTTP iniciat");
  Serial.print("[OTA] IP: ");
  Serial.println(WiFi.localIP());
}
void setup() {
  M5.begin(M5.config());
  Serial.begin(115200);
  pinMode(LED_PIN, OUTPUT);
  Serial.println("\n== P3 · node ==");
  dht.begin();
  iniciaMqtt();
  arrencaAmbDesades();
}

void loop() {
  tickUI();
  llegeixSensor();
  mqttFeina();
  if (otaIniciada && WiFi.status() == WL_CONNECTED) {
    otaServer.handleClient();
  }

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
