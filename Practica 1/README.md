P1 · Muntatge de l'entorn

Material utilitzat: Raspberry Pi (gateway) + M5Stack AtomS3R (node), LED al G5, DHT22 (mòdul 3 pins) al G6, polsador integrat (BtnA).

Fet:

Raspberry Pi accessible per SSH.
Node-RED instal·lat com a servei (nodered.service), flux exportat a flows/.
Firmware de l'ESP32: LED intermitent amb cadència lenta/ràpida commutada pel polsador, lectura de temperatura i humitat amb el DHT22, i estat mostrat a la pantalla.

