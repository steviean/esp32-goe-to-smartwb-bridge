# ESP32 Bridge: go-e Charger -> smartWB (für openWB 1.9 & 2.x)

Dieses Projekt verwandelt einen einfachen **ESP32** in einen WLAN-Übersetzer (Proxy/Bridge). Der ESP32 emuliert die lokale HTTP-API einer **smartWB / EVSE-WiFi** und übersetzt alle Statusabfragen und Steuerbefehle
von **openWB (1.9 & 2.x)** live für einen **go-e Charger (HTTP API v2)**.

## Funktionsweise
`openWB` ↔ *(smartWB API)* ↔ `ESP32` ↔ *(go-e HTTP API v2)* ↔ `go-e Charger`

* **Status-Übersetzung:** Liest Fahrzeugstatus (`car`), Phasenströme (`nrg`), Gesamtleistung in kW und den Zählerstand (`wh` -> `kWh`) vom go-e Charger aus.
* **Lade-Steuerung:** Setzt Ladeströme (6–32 A) und startet (`frc=2`) bzw. stoppt (`frc=1`) den Ladevorgang zuverlässig.

## Voraussetzungen
1. **Hardware:** Ein beliebiger ESP32 (z. B. ESP32 DevKitC / WROOM-32) mit 5V USB-Netzteil.
2. **go-e Charger:** In der go-e App muss unter *Internet -> Erweiterte Einstellungen* die **Lokale HTTP API v2** aktiviert sein.
3. **Software:** Arduino IDE mit installiertem *ESP32 Boardpaket* und der Bibliothek *ArduinoJson* (von Benoit Blanchon).

## Installation & Einrichtung
1. Code (`esp32-goe-to-smartwb-bridge.ino`) in der Arduino IDE öffnen.
2. Oben im Code WLAN-SSID, WLAN-Passwort und die IP-Adresse des go-e Chargers eintragen.
3. Board **ESP32 Dev Module** auswählen und auf den ESP32 hochladen.
4. IP-Adresse des ESP32 im Seriellen Monitor (115200 Baud) oder im Router ablesen und fest zuweisen.
5. In **openWB** (1.9 oder 2.x) einen neuen Ladepunkt vom Typ **smartWB / EVSE-Wifi** anlegen und die IP-Adresse des ESP32 eintragen.
