# Pràctica 3 · MQTT, telemetria i comandament

Evolució del node de la P2: el node ESP32 deixa d'enviar dades per HTTP i passa a parlar amb un broker Mosquitto instal·lat al Raspberry Pi. Un quadre de comandament a Node-RED mostra la telemetria en temps real i permet configurar i controlar el node des del navegador.

## Funcionament

1. En iniciar-se, el node recupera de la memòria persistent les credencials Wi-Fi desades.
2. Si no n'hi ha, o no es pot connectar després de tres intents, anuncia el servei BLE `P3-Node` perquè es puguin introduir unes credencials noves.
3. Quan es connecta a la Wi-Fi, sincronitza l'hora per NTP, es connecta al broker MQTT i llegeix el DHT22 cada 2 segons.
4. Si hi ha una lectura vàlida i l'hora ja està sincronitzada, publica la temperatura i la humitat cada 10 segons (període per defecte, configurable des del dashboard entre 1 i 60 s).
5. Si la connexió Wi-Fi es perd durant més de 10 segons, prova de reconnectar-se amb les credencials desades. Si es perd la connexió amb el broker, la reintenta cada 5 segons sense bloquejar la resta del programa.

El node també:

- **Aplica la configuració rebuda**: el període d'enviament i els llindars d'alarma arriben per MQTT, es validen i es confirmen amb un acusament. Com que els missatges són retinguts, el node els recupera sol en reiniciar-se.
- **Atura i reprèn la transmissió** amb una ordre del dashboard, sense desconnectar-se del broker ni deixar d'escoltar ordres.
- **Avalua les alarmes** a cada lectura: si la temperatura o la humitat surt del rang configurat, pinta una alerta a la pantalla i publica un esdeveniment; quan torna dins de rang, retira l'alerta i en publica la fi.

La pantalla mostra l'estat del node, i quan és operatiu també l'estat de la transmissió, el període i l'adreça IP. El LED indica l'estat de connexió (fix si està operatiu). Mantenir premut el botó A durant més de 5 segons esborra les credencials i reinicia el node; l'avís de restabliment apareix al cap de 3 segons i deixar anar el botó el cancel·la.

## Maquinari

- Atom S3R.
- Sensor DHT22: pin de dades connectat a `G6`, alimentació i terra segons el mòdul emprat.
- LED d'estat connectat a `G5`.
- Raspberry Pi amb Mosquitto i Node-RED, a la mateixa xarxa Wi-Fi que el node.

Si s'utilitza un DHT22 sense mòdul, cal afegir la resistència de pull-up recomanada entre DATA i VCC. Comproveu sempre el pinout de la placa concreta abans de connectar el sensor o el LED.

## Programari

El firmware es troba a [`firmware/p3/p3.ino`](firmware/p3/p3.ino). Cal tenir instal·lat l'ESP32 Arduino Core i aquestes biblioteques:

- M5Unified
- DHT sensor library
- ArduinoJson (API de la versió 7)
- PubSubClient

Wi-Fi, BLE i Preferences formen part de l'entorn ESP32. Obriu el sketch amb Arduino IDE o PlatformIO, seleccioneu la placa ESP32 adequada i compileu-lo/carregueu-lo.

Al Raspberry Pi cal tenir instal·lats Mosquitto (`mosquitto` i `mosquitto-clients`) i Node-RED amb el paquet `@flowfuse/node-red-dashboard` (Dashboard 2.0).

## Configuració i posada en marxa

### 1. Broker Mosquitto

1. Instal·leu el broker: `sudo apt install mosquitto mosquitto-clients`.
2. Copieu els fitxers de [`gateway/`](gateway/) al Raspberry: `p3.conf` a `/etc/mosquitto/conf.d/`, i `passwd` i `acl` a les rutes que indica `p3.conf`.
3. La configuració tanca l'accés anònim i limita, per usuari, els temes a què es pot publicar o subscriure. Hi ha dos usuaris: `node01` (el node ESP32) i `nodered` (el flux de Node-RED). Per crear o canviar una contrasenya: `sudo mosquitto_passwd /etc/mosquitto/passwd <usuari>`.
4. Habiliteu el servei perquè arrenqui amb el sistema: `sudo systemctl enable --now mosquitto`, i comproveu-ho amb `systemctl status mosquitto`.
5. Per veure la telemetria des del Raspberry: `mosquitto_sub -h localhost -u nodered -P <contrasenya> -t 'pkm/#' -v`.

### 2. Node-RED

1. Importeu [`flows/p3.json`](flows/p3.json) a Node-RED i desplegueu el flux **P3 · MQTT i dashboard**.
2. El fitxer exportat no inclou credencials. Obriu la configuració del broker **Mosquitto local** (`localhost:1883`, client `nodered-p3`) i introduïu l'usuari `nodered` i la seva contrasenya a la pestanya de seguretat.
3. El dashboard queda disponible a `http://<IP_RASPBERRY>:1880/dashboard/node01`.

### 3. Firmware

1. Obriu `firmware/p3/p3.ino` i canvieu `RASPBERRY_IP` per l'adreça IP actual del Raspberry Pi (canvia si es canvia de xarxa Wi-Fi).
2. Comproveu que `MQTT_USER` i `MQTT_PASS` coincideixen amb l'usuari `node01` del fitxer `passwd` del broker.
3. Carregueu el firmware a la placa i obriu el monitor sèrie a `115200` bauds per consultar l'estat i els errors.
4. Si encara no hi ha credencials desades, connecteu-vos des d'un client BLE al dispositiu `P3-Node` i escriviu a la característica de credencials un objecte JSON com aquest:

   ```json
   {"ssid":"Nom de la xarxa","clau":"contrasenya"}
   ```

   Per a una xarxa oberta, feu servir `"clau":""`. Les credencials es desen a la NVS de l'ESP32 només quan la connexió Wi-Fi té èxit.

## Interfície BLE

UUID del servei i de les característiques del node (el mateix esquema que a la P2):

| Element | UUID | Ús |
| --- | --- | --- |
| Servei | `eaaffcbe-8038-4ff9-9a46-5f6817a91637` | Servei BLE de la pràctica |
| Credencials | `2b461a99-8415-41d9-bf48-d017397a587d` | Escriptura del JSON amb `ssid` i `clau` |
| Estat | `0593c17a-bf21-4bed-be6c-1ab4024c6c7e` | Lectura i notificacions de l'estat/IP |
| Dades | `c66e07dc-b605-430f-ada0-2e4d4e0759d4` | Lectura i notificacions de la darrera lectura, en JSON `{"t":..,"h":..}` |

El dispositiu comunica estats com ara `SENSE CREDENCIALS`, `CONNECTANT` i `OPERATIU`.

## Interfície MQTT

Tots els temes pengen de l'arrel `pkm/node01/`.

| Tema | Direcció | Retingut | Contingut |
| --- | --- | --- | --- |
| `telemetria/temperatura` | Node → dashboard | No (QoS 0) | `valor`, `unitat`, `ts` |
| `telemetria/humitat` | Node → dashboard | No (QoS 0) | `valor`, `unitat`, `ts` |
| `estat` | Node → dashboard | Sí (LWT) | `online` / `offline` |
| `config/set` | Dashboard → node | Sí | `id`, `param: periode`, `valor` |
| `config/ack` | Node → dashboard | Sí | `id`, `param`, `valor` aplicat, `ok` |
| `cmd/transmissio` | Dashboard → node | Sí | `pause` / `resume` |
| `transmissio/estat` | Node → dashboard | Sí | `running` / `paused` |
| `config/llindars/set` | Dashboard → node | Sí | `id`, `param: llindars`, `valor` `{t_min,t_max,h_min,h_max}` |
| `config/llindars/ack` | Node → dashboard | Sí | `id`, `param`, `valor` aplicat, `ok` |
| `alarma/temperatura` | Node → dashboard | Sí | `estat`, `tipus`, `limit`, `valor`, `unitat`, `ts` |
| `alarma/humitat` | Node → dashboard | Sí | `estat`, `tipus`, `limit`, `valor`, `unitat`, `ts` |

### Telemetria

```json
{"valor":22.1,"unitat":"°C","ts":"2026-10-25T16:15:28Z"}
```

`ts` és l'hora en UTC (ISO 8601). Si l'hora encara no s'ha sincronitzat per NTP, el node no publica.

### Configuració i acusaments

El dashboard publica les ordres de configuració amb un identificador únic, el nom del paràmetre i el valor:

```json
{"id":"lx3k9a2b","param":"periode","valor":5}
```

El node valida el valor, l'aplica si és correcte i respon sempre amb el valor que ha quedat vigent:

```json
{"id":"lx3k9a2b","param":"periode","valor":5,"ok":true}
```

- **Període**: enter entre 1 i 60 segons.
- **Llindars**: temperatura entre -40 i 80 °C, humitat entre 0 i 100 %, i el mínim ha de ser inferior al màxim. Valors per defecte fins que arribi el missatge retingut: T 10 a 30 °C, H 20 a 70 %.

### Alarmes

Quan una magnitud surt de rang, el node publica un esdeveniment (també amb la transmissió aturada):

```json
{"estat":"on","tipus":"max","limit":77,"valor":93.2,"unitat":"%","ts":"2026-10-27T23:08:51Z"}
```

En tornar dins de rang, publica `{"estat":"off", ...}` i retira l'alerta de la pantalla. El dashboard mostra un indicador per magnitud i una notificació emergent.

## Estructura

- `firmware/p3/`: firmware de l'ESP32.
- `flows/p3.json`: flux importable de Node-RED.
- `gateway/`: configuració del broker Mosquitto (`p3.conf`, `passwd` i `acl`).
- `docs/`: informe de la pràctica.
