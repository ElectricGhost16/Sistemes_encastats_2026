# Pràctica 4 · Emmagatzematge de dades

Evolució de la P3: la telemetria que arriba al broker Mosquitto es desa a InfluxDB amb dues polítiques de retenció, l'inventari de dispositius passa a PostgreSQL i Grafana mostra un tauler amb l'estat, l'evolució i la ubicació de cada node. A més del node real, Node-RED simula quatre nodes més a partir de l'inventari.

## Funcionament

1. El node ESP32 (`node01`) funciona com a la P3: llegeix el DHT22 i publica la temperatura i la humitat a `pkm/node01/telemetria/<magnitud>`.
2. Node-RED escolta `pkm/+/telemetria/#`, valida cada missatge (node conegut, JSON vàlid, valor numèric dins de rang i `ts` ISO 8601) i escriu el punt a InfluxDB amb l'hora del node, no la d'arribada. Els missatges rebutjats i els errors d'InfluxDB s'anoten a `ingesta_rebutjats.log`.
3. Les lectures es guarden a la política `calenta` (7 dies, resolució plena). Cada hora, la consulta contínua `cq_1h` en calcula la mitjana, el mínim, el màxim i el nombre de mostres per node i magnitud, i ho escriu a la política `freda` (365 dies).
4. Cada 5 s, Node-RED llegeix els dispositius de l'inventari de PostgreSQL (tret del `node01`) i en publica lectures simulades amb el mateix format que el node real. Si es dona d'alta un dispositiu, comença a publicar; si s'elimina, para. El `node5` supera el llindar de temperatura un minut de cada dos.
5. La funció **Gestió d'alarmes** compara cada lectura de temperatura amb el llindar (el `t_max` que confirma el node, 30 °C per defecte). L'alarma s'activa amb 2 lectures seguides per sobre i es retira per sota de llindar − 1,5 °C. Només els canvis d'estat s'escriuen a la mesura `alarmes`.
6. Grafana llegeix InfluxDB i PostgreSQL amb usuaris de només lectura.

## Maquinari

- Atom S3R amb sensor DHT22 (dades a `G6`) i LED d'estat a `G5`, com a la P3.
- Raspberry Pi amb Mosquitto, Node-RED, InfluxDB 1.8, PostgreSQL i Grafana.

## Programari

- Firmware: [`firmware/p4/p4.ino`](firmware/p4/p4.ino), el de la P3 amb el nom BLE `P4-Node`. Biblioteques: M5Unified, DHT sensor library, ArduinoJson (v7) i PubSubClient.
- Raspberry Pi: InfluxDB 1.8 (repositori d'InfluxData), Grafana (repositori `apt.grafana.com`) i PostgreSQL (repositori de Raspberry Pi OS).
- Node-RED: `@flowfuse/node-red-dashboard`, `node-red-contrib-influxdb` i `node-red-contrib-postgresql`.

## Configuració i posada en marxa

### 1. InfluxDB

1. Instal·leu InfluxDB 1.8 i habiliteu-lo: `sudo systemctl enable --now influxdb`. La configuració del servei és a [`gateway/influxdb/influxdb.conf`](gateway/influxdb/influxdb.conf).
2. Creeu la base `pkm` amb la política `calenta` (7 dies, per defecte) i `freda` (365 dies), i la consulta contínua:

   ```sql
   CREATE CONTINUOUS QUERY cq_1h ON pkm BEGIN
     SELECT mean(valor) AS mitjana, min(valor) AS minim, max(valor) AS maxim, count(valor) AS mostres
     INTO pkm.freda.telemetria_1h FROM pkm.calenta.telemetria
     GROUP BY time(1h), node, magnitud
   END
   ```

3. Creeu els usuaris `escriptor` (WRITE sobre `pkm`, per a Node-RED) i `lector` (READ sobre `pkm`, per a Grafana).

### 2. PostgreSQL

1. Executeu [`gateway/postgresql/inventari.sql`](gateway/postgresql/inventari.sql) com a usuari `postgres`: crea la base `inventari` i la taula `dispositius`.
2. Creeu els rols `nodered` (lectura i escriptura) i `grafana_lector` (només `SELECT` sobre `dispositius`).

### 3. Node-RED

1. Importeu [`flows/nodered.json`](flows/nodered.json) i desplegueu-lo.
2. Introduïu les credencials a les configuracions d'InfluxDB (usuari `escriptor`), PostgreSQL (rol `nodered`) i del broker (usuari `nodered`). L'usuari `sim` del broker només pot publicar a `pkm/+/telemetria/#`.
3. El dashboard queda a `http://<IP_RASPBERRY>:1880/dashboard/node01`, amb la pàgina d'inventari (alta, modificació i baixa de dispositius).

### 4. Grafana

1. Habiliteu el servei: `sudo systemctl enable --now grafana-server`. La configuració és a [`gateway/grafana/grafana.ini`](gateway/grafana/grafana.ini).
2. Afegiu les fonts de dades InfluxDB (InfluxQL, usuari `lector`) i PostgreSQL (rol `grafana_lector`).
3. Importeu el tauler [`gateway/grafana/grafana.json`](gateway/grafana/grafana.json). El tauler és a `http://<IP_RASPBERRY>:3000`.

### 5. Firmware

Igual que a la P3: canvieu `RASPBERRY_IP` a `firmware/p4/p4.ino`, carregueu-lo i, si cal, passeu-li les credencials WiFi per BLE (`P4-Node`).

## Dades

### InfluxDB (base `pkm`)

| Mesura | Política | Tags | Camps |
| --- | --- | --- | --- |
| `telemetria` | `calenta` | `node`, `magnitud` | `valor` |
| `telemetria_1h` | `freda` | `node`, `magnitud` | `mitjana`, `minim`, `maxim`, `mostres` |
| `alarmes` | `calenta` | `device_id` | `estat` (1 entrada, 0 sortida), `valor` |

La cardinalitat és nodes × magnituds: creix en afegir nodes, mai amb el temps.

### PostgreSQL (base `inventari`)

| Columna | Tipus | Ús |
| --- | --- | --- |
| `device_id` | `text` (PK) | El mateix identificador que el tag `node` d'InfluxDB |
| `ubicacio` | `text` | Obligatòria |
| `latitud`, `longitud` | `double precision` | Marcador al mapa de Grafana |

Les consultes de Node-RED són parametritzades (`$1`, `$2`…). Un `device_id` duplicat es rebutja i el dashboard ho avisa.

## Tauler de Grafana

- **Estat actual:** temperatura, humitat, estat d'alarma i disponibilitat de 24 h del dispositiu triat.
- **Evolució:** temperatura i humitat amb les alarmes com a anotacions, i taula de l'estat d'alarma per ubicació.
- **Disponibilitat i resum del dia:** minuts amb lectures i mínim, mitjana i màxim des de mitjanit.
- **Ubicació:** mapa amb un marcador per dispositiu.

La variable `node` llegeix l'inventari de PostgreSQL: mostra la ubicació i filtra els panells per identificador.

## Estructura

- `firmware/p4/`: firmware de l'ESP32.
- `flows/nodered.json`: flux importable de Node-RED (ingesta, inventari, simulats i alarmes).
- `gateway/`: configuració d'InfluxDB, Grafana (configuració i tauler) i l'script SQL de l'inventari.
- `docs/`: estudi previ i informe de la pràctica.
