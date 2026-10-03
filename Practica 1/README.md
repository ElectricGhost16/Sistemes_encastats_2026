Sistemes Encastats · UVic-UCC · Grau en Enginyeria Mecatrònica i GMAV · curs 2026-27

**Pràctica P1 · Muntatge de l'entorn de treball**

## Autor/a
- Martí Sayago Torres

## Descripció
Banc de treball format per un Raspberry Pi com a gateway amb Node-RED i un node
ESP32 (M5 AtomS3R) amb LED extern, polsador, sensor DHT22 i pantalla. El node es
programa per USB amb Arduino IDE i, de moment, no té xarxa. El gateway genera
dades amb un flux de Node-RED i les desa en un fitxer.

## Maquinari
| Element | Detall |
|---|---|
| Gateway | Raspberry Pi 4, microSD 64 GB |
| Node | M5 AtomS3R (ESP32-S3) |
| Sensor | DHT22 (AM2302) amb pull-up de 10 kΩ entre dades i 3V3 |
| LED | 5 mm amb resistència de 220 Ω |
| Altres | Protoboard, cables dupont, cable USB de dades |

### Connexions del node
| Component | Pin |
|---|---|
| LED extern (+ 220 Ω) | GPIO 5 |
| DHT22 (dades, + pull-up 10 kΩ a 3V3) | GPIO 6 |
| Polsador | BtnA integrat a la placa (M5Unified) |
| Pantalla | LCD integrada de l'AtomS3R |

## Gateway
| Dada | Valor |
|---|---|
| Nom d'amfitrió | night |
| Adreça IP | Varia depenent del WIFI |
| Usuari | night |
| Sistema operatiu | Raspberry Pi OS Lite, versió 13.6 (trixie) 
| Editor Node-RED | http://10.11.2.189:1880 |

## Estructura del repositori
```
firmware/
  practica_1_atom_ex3/   Exercici 3: LED, polsador i sèrie
  practica_1_atom_ex4/   Exercici 4: afegeix el DHT22
  practica_1_atom_ex5/   Exercici 5: afegeix la pantalla (versió final)
gateway/                 Configuració i scripts del Raspberry Pi
docs/                    Informe, fotos i documentació
flows/
  flows.json             Flux de Node-RED exportat
```

## Com engegar-ho tot des de zero

### 1. Gateway (Raspberry Pi)
1. Escriure Raspberry Pi OS Lite a la microSD amb Raspberry Pi Imager.
2. A la configuració avançada: activar SSH amb clau pública, nom d'amfitrió
   `night` i crear l'usuari.
3. Arrencar el Raspberry Pi a la xarxa i connectar-s'hi:
   ```bash
   ssh night@night.local     # o ssh night@[10.11.2.189]
   ```
4. Instal·lar Node-RED amb l'script oficial (acceptar el servei de systemd):
   ```bash
   bash <(curl -sL https://raw.githubusercontent.com/node-red/linux-installers/master/deb/update-nodejs-and-nodered)
   sudo systemctl enable nodered.service
   sudo systemctl start nodered.service
   ```
5. Comprovar que funciona i que sobreviu a un reinici:
   ```bash
   systemctl status nodered.service
   sudo reboot
   ```
6. Obrir `http://10.11.2.189:1880` des del navegador.
   Cal recordar que la IP varia depenent del dispositiu i wifi.

### 2. Flux de Node-RED
El flux (`flows/flows.json`) fa això:

| Node | Funció |
|---|---|
| `inject` | Dispara el flux a l'arrencada i després cada 5 s |
| `function 1` | Genera un enter aleatori entre 0 i 99 |
| `debug 1` | Mostra el valor a la barra lateral de debug |
| `function 2` | Crea l'objecte `{valor, timestamp}` amb marca de temps ISO 8601 |
| `json` | Converteix l'objecte a text JSON |
| `file` (`export_to_node_red`) | Afegeix cada línia al fitxer `/home/night/test1.txt` |
| `debug 2` | Mostra el JSON que s'escriu al fitxer |

Per importar-lo:
1. A l'editor: menú → *Import* → seleccionar `flows/flows.json`.
2. Prémer *Deploy*.
3. Comprovar que a la pestanya de debug apareix un valor cada 5 s i que el fitxer creix:
   ```bash
   tail -f /home/night/test1.txt
   ```


> El fitxer es desa a la carpeta personal de l'usuari `night`; si es canvia d'usuari, cal editar el camí al node `file`.

### 3. Firmware de l'ESP32
1. Instal·lar Arduino IDE.
2. Afegir a *Preferències → URLs addicionals del gestor de plaques*:
   `https://static-cdn.m5stack.com/resource/arduino/package_m5stack_index.json`
3. Al gestor de plaques, instal·lar el paquet *M5Stack* i seleccionar la placa [M5AtomS3R].
4. Al gestor de biblioteques, instal·lar *M5Unified* i *DHT sensor library* d'Adafruit (amb *Adafruit Unified Sensor*). Versions: [x.y.z].
5. Obrir la carpeta `firmware/practica_1_atom_ex5/`, compilar i carregar.
6. Obrir el monitor sèrie a **115200 bauds**.

## Firmware: què fa cada exercici
| Sketch | Contingut |
|---|---|
| `ex3` | El LED parpelleja (lent 1 s, ràpid 250 ms) i el polsador en canvia la cadència. Antirebot de 50 ms. Estat i uptime pel sèrie cada segon. La pantalla mostra la cadència |
| `ex4` | Afegeix el DHT22: lectura cada 2 s, gestió de `NaN` i recompte de lectures fallides cada 100 lectures |
| `ex5` | Afegeix la pantalla: mostra cadència, temperatura, humitat i estat del LED. Només es repinta quan canvia alguna cosa (`displayDirty`) i el text s'escriu sobre fons negre fix, sense `fillScreen`, per evitar parpelleig |

**Sortida sèrie esperada:**
```
Uptime: 12 s | LED: ON | Cadencia: lenta
DHT22: 23.4 C | 51.2 %
DHT22: lectura fallida (NaN)
Fallades: [x] de 100 ([x.x] %)
```

**Prova de lectura més ràpida que 2 s:** a `ex5`, activar la línia comentada
`dhtIntervalMs = 500` i posar `forceRead = true` per forçar la lectura física del sensor.

## Resultats (P1)
- Mida del binari (`ex5`): Sketch usa 514683 bytes (39%) del espai del programa.
- Lectures fallides del DHT22: 0 de 100
- Informe: `docs/[informe_p1].pdf`

## Problemes coneguts
- Placa no detectada a l'Arduino IDE: faltava el paquet de M5Stack al gestor de plaques (vegeu pas 2 del firmware).
- SSH inaccessible: calia reinstal·lar el SO amb Raspberry Pi Imager revisant la configuració avançada.

