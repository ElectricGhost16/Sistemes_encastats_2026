# Pràctica 5 · Regles, alarmes i núvol

Evolució de la P4: el sistema avisa una persona quan cal. Node-RED afegeix un bot de Telegram per consultar els dispositius i rebre els avisos d'alarma, el node es pot actualitzar per OTA, i ThingsBoard Cloud rep totes les dades a través del mateix broker Mosquitto per mostrar-les en un tauler i gestionar-ne les alarmes.

## Funcionament

1. El node ESP32 (`node01`) llegeix el DHT22 i publica a `pkm/node01/...` com a la P3 i la P4. Node-RED continua desant les dades a InfluxDB i simulant els nodes de l'inventari.
2. **Telegram.** El bot respon `nodeN?` amb la ubicació (PostgreSQL) i l'última lectura (InfluxDB) del dispositiu. Qualsevol altre text rep la llista d'ordres. Quan una temperatura supera el llindar (2 lectures seguides, histèresi d'1,5 °C), el bot n'avisa amb el dispositiu, la ubicació i el valor, i torna a avisar quan l'alarma s'acaba.
3. **OTA.** Quan té WiFi, el node obre un servidor web al port 80 amb autenticació bàsica: `GET /version` retorna la versió del firmware i `POST /update` rep el `.bin`, l'escriu a la partició OTA lliure i reinicia. Si el fitxer no arriba sencer, el node continua amb el firmware anterior. Node-RED serveix la pàgina `/ota` des d'on es tria el fitxer i s'envia al node.
4. **ThingsBoard.** Node-RED tradueix els temes `pkm/...` a l'API de gateway i els publica a `tb/gw/...` del Mosquitto local. Un bridge del mateix Mosquitto els reenvia a ThingsBoard Cloud (`v1/gateway/...`) i en porta de tornada els atributs i les RPC a `tb/gw/in/...`. Node-RED i ThingsBoard no es connecten mai directament.
5. **Alarmes a ThingsBoard.** La vora (el firmware del `node01` i Node-RED per als simulats) decideix si hi ha alarma i ho envia com a telemetria (`alarma_temperatura`, `alarma_humitat`, 1/0). Les regles del perfil `DHT22` creen i esborren les alarmes, i el centre de notificacions n'avisa.

## Maquinari

- Atom S3R amb sensor DHT22 (dades a `G6`) i LED d'estat a `G5`, com a les pràctiques anteriors.
- Raspberry Pi amb Mosquitto, Node-RED, InfluxDB 1.8 i PostgreSQL.
- Compte de ThingsBoard Cloud (servidor `eu.thingsboard.cloud`) i un bot de Telegram.

## Programari

- Firmware: [`firmware/p5/p5.ino`](firmware/p5/p5.ino) (versió `0.0.4`). Biblioteques: M5Unified, DHT sensor library, ArduinoJson (v7) i PubSubClient. `WebServer` i `Update` formen part de l'entorn ESP32.
- Esquema de particions amb dues zones d'aplicació, per exemple «8M with spiffs (3MB APP/1.5MB SPIFFS)».
- Node-RED: els paquets de la P4 i `node-red-contrib-telegrambot`.

## Configuració i posada en marxa

### 1. Broker Mosquitto

1. Copieu [`gateway/mosquitto/conf.d/`](gateway/mosquitto/conf.d/) a `/etc/mosquitto/conf.d/` i [`gateway/mosquitto/acl`](gateway/mosquitto/acl) a `/etc/mosquitto/acl`.
2. A `thingsboard.conf`, posa a `remote_username` el token d'accés del dispositiu gateway de ThingsBoard (`pkm-gateway`).
3. Reinicieu el broker: `sudo systemctl restart mosquitto`. Al registre (`/var/log/mosquitto/mosquitto.log`) ha d'aparèixer la connexió del bridge `thingsboard`.

### 2. ThingsBoard Cloud

1. Creeu el dispositiu `pkm-gateway` i marqueu-lo com a **gateway**.
2. Importeu el perfil [`gateway/thingsboard/dht22.json`](gateway/thingsboard/dht22.json) i afegiu-hi les regles d'alarma (vegeu la taula d'alarmes).
3. Importeu els taulers [`gateway/thingsboard/p5.json`](gateway/thingsboard/p5.json) i [`gateway/thingsboard/comparativa_entre_nodes.json`](gateway/thingsboard/comparativa_entre_nodes.json).

El pla gratuït admet 5 dispositius, gateway inclòs: el `node4` queda fora de ThingsBoard (`FORA_TB`), però continua a la resta del sistema.

### 3. Node-RED

1. Importeu [`flows/P5.json`](flows/P5.json) (pestanya **Sistema complet (P3–P5)**) i desplegueu-lo.
2. Introduïu les credencials del broker, d'InfluxDB, de PostgreSQL i el token del bot de Telegram. Afegiu el vostre xat a la llista de xats autoritzats del bot.
3. La pàgina d'OTA queda a `http://<IP_RASPBERRY>:1880/ota`.

### 4. Firmware

1. A `firmware/p5/p5.ino`, canvieu `RASPBERRY_IP` i comproveu `MQTT_USER` i `MQTT_PASS` (usuari `node01`) i les credencials de l'OTA (`OTA_USER`, `OTA_PASS`).
2. Carregueu-lo per USB la primera vegada. Les següents versions es poden pujar per OTA: canvieu `FIRMWARE_VERSION`, feu **Sketch → Exportar binari compilat** i pugeu el `.bin` des de la pàgina `/ota`.
3. Les credencials WiFi es passen per BLE (`P5-Node`) com a les pràctiques anteriors.

## Telegram

| Missatge | Resposta |
| --- | --- |
| `nodeN?` | Ubicació, temperatura, humitat i hora de l'última lectura del dispositiu |
| Qualsevol altre text | Llista d'ordres disponibles |
| (sense missatge) | Avís d'alarma activada amb el valor, i avís d'alarma acabada |

Els avisos van a l'últim xat que ha escrit al bot, amb un xat per defecte si Node-RED es reinicia.

## Pont amb ThingsBoard

| Tema local | Tema a ThingsBoard | Sentit |
| --- | --- | --- |
| `tb/gw/connect`, `tb/gw/disconnect` | `v1/gateway/connect`, `v1/gateway/disconnect` | Node-RED → ThingsBoard |
| `tb/gw/telemetry` | `v1/gateway/telemetry` | Node-RED → ThingsBoard |
| `tb/gw/attributes` | `v1/gateway/attributes` | Node-RED → ThingsBoard |
| `tb/gw/rpc` | `v1/gateway/rpc` | Respostes de les RPC |
| `tb/gw/in/attributes`, `tb/gw/in/rpc` | `v1/gateway/attributes`, `v1/gateway/rpc` | ThingsBoard → Node-RED |

Els dispositius de ThingsBoard segueixen l'inventari: cada 60 s, un node nou rep `connect` i un d'esborrat rep `disconnect`. Les RPC de ThingsBoard es tradueixen a les ordres MQTT del `node01` (període, transmissió i llindars).

## Alarmes a ThingsBoard

| Alarma | Gravetat | Es crea si | S'esborra si |
| --- | --- | --- | --- |
| Temperatura alta | Critical | `alarma_temperatura = 1` | `alarma_temperatura = 0` |
| Humitat fora de rang | Major | `alarma_humitat = 1` | `alarma_humitat = 0` |
| Node inactiu | Warning | 60 s sense dades (`inactivityTimeout`) | El node torna a enviar |

## Estructura

- `firmware/p5/`: firmware de l'ESP32 amb el servidor OTA.
- `flows/P5.json`: flux importable de Node-RED (P3, P4, Telegram, OTA i pont amb ThingsBoard).
- `gateway/mosquitto/`: configuració del broker, l'ACL i el bridge amb ThingsBoard.
- `gateway/sql/`: script de l'inventari de PostgreSQL.
- `gateway/thingsboard/`: perfil de dispositiu i taulers de ThingsBoard.
- `docs/`: informe de la pràctica.
