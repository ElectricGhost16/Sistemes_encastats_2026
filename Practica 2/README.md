# Pràctica 2 · Node IoT amb ESP32

Firmware per a un node basat en ESP32 que llegeix temperatura i humitat amb un DHT22, es configura per Bluetooth Low Energy (BLE) i envia telemetria a un flow de Node-RED en un Raspberry Pi.

## Funcionament

1. En iniciar-se, el node recupera de la memòria persistent les credencials Wi-Fi desades.
2. Si no n'hi ha, o no es pot connectar després de tres intents, anuncia el servei BLE `P2-Node` perquè es puguin introduir unes credencials noves.
3. Quan es connecta a la Wi-Fi, atura l'anunci BLE i llegeix el DHT22 cada 2 segons.
4. Si hi ha una lectura vàlida, envia una petició HTTP POST a Node-RED cada 10 segons.
5. Si la connexió Wi-Fi es perd durant més de 10 segons, prova de reconnectar-se amb les credencials desades.

La pantalla mostra l'estat i, quan el node està operatiu, l'adreça IP. El LED indica l'estat de connexió. Mantenir premut el botó A durant més de 5 segons esborra les credencials i reinicia el node; l'avís de restabliment apareix al cap de 3 segons i deixar anar el botó el cancel·la.

## Maquinari

- Aton S3R.
- Sensor DHT22: pin de dades connectat a `G6`, alimentació i terra segons el mòdul emprat.
- LED d'estat connectat a `G5`.
- Raspberry Pi amb Node-RED, a la mateixa xarxa Wi-Fi que el node.

Si s'utilitza un DHT22 sense mòdul, cal afegir la resistència de pull-up recomanada entre DATA i VCC. Comproveu sempre el pinout de la placa concreta abans de connectar el sensor o el LED.

## Programari

El firmware es troba a [`firmware/p2_node/p2_node.ino`](firmware/p2_node/p2_node.ino). Cal tenir instal·lat l'ESP32 Arduino Core i aquestes biblioteques:

- M5Unified
- DHT sensor library
- ArduinoJson (API de la versió 7)

Wi-Fi, HTTP, BLE i Preferences formen part de l'entorn ESP32. Obriu el sketch amb Arduino IDE o PlatformIO, seleccioneu la placa ESP32 adequada i compileu-lo/carregueu-lo.

## Configuració i posada en marxa

1. Obriu `firmware/p2_node/p2_node.ino` i canvieu `RASPBERRY_IP` per l'adreça IP actual del Raspberry Pi. El servei Node-RED ha d'estar accessible al port `1880`.
2. Al Raspberry Pi, importeu [`flows/flows.json`](flows/flows.json) a Node-RED i desplegueu el flow **P2 · Telemetria**.
3. El flow exposa `POST /api/telemetria`, valida les dades i desa les telemetries acceptades a `/home/pi/dades/telemetria.jsonl` (una línia JSON per registre). El node de fitxer crea el directori si cal; assegureu-vos que Node-RED hi té permisos d'escriptura.
4. Carregueu el firmware a la placa i obriu el monitor sèrie a `115200` bauds per consultar l'estat i els errors.
5. Si encara no hi ha credencials desades, connecteu-vos des d'un client BLE al dispositiu `P2-Node` i escriviu a la característica de credencials un objecte JSON com aquest:

   ```json
   {"ssid":"Nom de la xarxa","clau":"contrasenya"}
   ```

   Per a una xarxa oberta, feu servir `"clau":""`. Les credencials es desen a la NVS de l'ESP32 només quan la connexió Wi-Fi té èxit.

## Interfície BLE

UUID del servei i de les característiques del node:

| Element | UUID | Ús |
| --- | --- | --- |
| Servei | `eaaffcbe-8038-4ff9-9a46-5f6817a91637` | Servei BLE de la pràctica |
| Credencials | `2b461a99-8415-41d9-bf48-d017397a587d` | Escriptura del JSON amb `ssid` i `clau` |
| Estat | `0593c17a-bf21-4bed-be6c-1ab4024c6c7e` | Lectura i notificacions de l'estat/IP |
| Temperatura | `c66e07dc-b605-430f-ada0-2e4d4e0759d4` | Lectura i notificacions de la temperatura en °C |

La temperatura s'actualitza com a valor llegible i només es notifica quan canvia, mentre hi ha un client BLE connectat. El dispositiu comunica estats com ara `SENSE CREDENCIALS`, `CONNECTANT` i `OPERATIU`.

## API i dades

El node envia a `http://<IP_RASPBERRY>:1880/api/telemetria` un cos JSON amb aquesta estructura:

```json
{
  "id": "p2-node",
  "temp": 23.4,
  "hum": 51.2,
  "rssi": -58,
  "uptime": 120
}
```

`temp` i `hum` són temperatura en °C i humitat relativa en percentatge; `rssi` és la intensitat del senyal Wi-Fi en dBm, i `uptime` és el temps d'execució en segons. El flow comprova que hi siguin els camps obligatoris i que la temperatura estigui entre -30 i 60 °C. Retorna `201` quan accepta la telemetria, `400` si el JSON no és vàlid i `422` si falten camps o la temperatura és fora de rang. Els registres acceptats inclouen una marca de temps ISO 8601 (`ts`).

## Estructura

- `firmware/p2_node/`: firmware de l'ESP32.
- `flows/flows.json`: flow importable de Node-RED.
- `docs/`: informe i estudi previ de la pràctica.
