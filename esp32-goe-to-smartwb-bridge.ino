/*
 * ESP32 Bridge: go-e Charger (HTTP API v2) -> smartWB / EVSE-WiFi Emulator für openWB (1.9 & 2.x)
 * Ermöglicht die Steuerung eines go-e Chargers über das smartWB-Ladepunktmodul von openWB.
 */


#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

// ==========================================
// HIER DEINE DATEN EINTRAGEN:
// ==========================================
const char* ssid     = "DEIN_WLAN_NAME";
const char* password = "DEIN_WLAN_PASSWORT";
const char* goe_ip   = "192.168.178.XX"; // IP-Adresse des go-e Chargers
// ==========================================

WebServer server(80);

// Zwischenspeicher für die übersetzten smartWB-Werte
int vehicleState = 1;       // 1 = bereit/frei, 2 = Auto verbunden, 3 = lädt
bool evseState = false;     // true = Laden erlaubt, false = gesperrt
int maxCurrent = 16;        // Soll-Stromstärke in Ampere
float actualCurrent = 0.0;  // Ist-Stromstärke in Ampere
float actualPower = 0.0;    // Aktuelle Ladeleistung in kW
float meterReading = 0.0;   // Zählerstand in kWh

unsigned long lastGoePoll = 0;

// Funktion 1: Daten vom go-e Charger (API v2) abholen
void fetchGoeStatus() {
  if (WiFi.status() != WL_CONNECTED) return;

  HTTPClient http;
  String url = "http://" + String(goe_ip) + "/api/status?filter=car,amp,nrg,wh,frc";
  http.begin(url);
  http.setTimeout(2000);
  int httpCode = http.GET();

  if (httpCode == 200) {
    String payload = http.getString();
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, payload);

    if (!error) {
      // 1. Fahrzeugstatus übersetzen (go-e -> smartWB)
      int car = doc["car"] | 1;
      if (car == 1) vehicleState = 1;                  // Kein Auto
      else if (car == 2) vehicleState = 3;             // Lädt
      else if (car == 3 || car == 4) vehicleState = 2; // Verbunden / Fertig

      // 2. Freigabe-Status (frc: 0=Neutral/Start, 1=Stopp, 2=Start)
      int frc = doc["frc"] | 0;
      evseState = (frc != 1);

      // 3. Soll-Strom in Ampere
      maxCurrent = doc["amp"] | 6;

      // 4. Ist-Ströme & Leistung aus dem nrg-Array
      // nrg[4..6] = Ströme L1,L2,L3 | nrg[11] = Gesamtleistung in Watt
      float i1 = doc["nrg"][4] | 0.0;
      float i2 = doc["nrg"][5] | 0.0;
      float i3 = doc["nrg"][6] | 0.0;
      actualCurrent = max(i1, max(i2, i3));

      float powerWatt = doc["nrg"][11] | 0.0;
      actualPower = powerWatt / 1000.0; // smartWB braucht kW

      // 5. Zählerstand (wh -> kWh)
      float totalWh = doc["wh"] | 0.0;
      meterReading = totalWh / 1000.0;
    }
  }
  http.end();
}

// Funktion 2: Befehl an go-e Charger senden
void sendGoeCommand(String param) {
  if (WiFi.status() != WL_CONNECTED) return;
  HTTPClient http;
  String url = "http://" + String(goe_ip) + "/api/set?" + param;
  http.begin(url);
  http.setTimeout(2000);
  http.GET();
  http.end();
}

// Endpunkt für openWB: Status abfragen (/getParameters)
void handleGetParameters() {
  JsonDocument doc;
  doc["type"] = "parameters";
  JsonArray list = doc["list"].to<JsonArray>();
  JsonObject item = list.add<JsonObject>();

  item["vehicleState"] = vehicleState;
  item["evseState"] = evseState;
  item["maxCurrent"] = maxCurrent;
  item["actualCurrent"] = actualCurrent;
  item["actualPower"] = actualPower;
  item["duration"] = 0;
  item["alwaysActive"] = false;
  item["lastActionUser"] = "openWB";
  item["lastActionUID"] = "openWB";
  item["energy"] = 0.0;
  item["mileage"] = 0.0;
  item["meterReading"] = meterReading;
  item["currentP1"] = actualCurrent;
  item["currentP2"] = 0.0;
  item["currentP3"] = 0.0;
  item["useMeter"] = true;

  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

// Endpunkt für openWB: Ladestrom setzen (/setCurrent?current=X)
void handleSetCurrent() {
  if (server.hasArg("current")) {
    int newAmp = server.arg("current").toInt();
    if (newAmp >= 6 && newAmp <= 32) {
      maxCurrent = newAmp;
      evseState = true;
      sendGoeCommand("amp=" + String(newAmp) + "&frc=2"); // Strom setzen UND sicher starten!
    } else if (newAmp == 0) {
      evseState = false;
      sendGoeCommand("frc=1"); // Bei 0 Ampere sauber stoppen
    }
    server.send(200, "text/plain", "S0_setCurrent to given value");
  } else {
    server.send(400, "text/plain", "E0_err");
  }
}

// Endpunkt für openWB: Laden starten/stoppen (/setStatus?active=true/false)
void handleSetStatus() {
  if (server.hasArg("active")) {
    String active = server.arg("active");
    if (active == "true" || active == "1") {
      evseState = true;
      sendGoeCommand("frc=2"); // go-e freigeben
    } else {
      evseState = false;
      sendGoeCommand("frc=1"); // go-e stoppen
    }
    server.send(200, "text/plain", "S0_setStatus to given value");
  } else {
    server.send(400, "text/plain", "E0_err");
  }
}

void setup() {
  Serial.begin(115200);
  WiFi.begin(ssid, password);

  Serial.print("Verbinde mit WLAN");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }

  Serial.println("\nVerbunden!");
  Serial.print("IP-Adresse des ESP32 (fuer openWB): ");
  Serial.println(WiFi.localIP());

  // Webserver-Routen für openWB starten
  server.on("/getParameters", HTTP_GET, handleGetParameters);
  server.on("/setCurrent", HTTP_GET, handleSetCurrent);
  server.on("/setStatus", HTTP_GET, handleSetStatus);
  server.begin();

  fetchGoeStatus(); // Erste Abfrage sofort beim Start
}

void loop() {
  server.handleClient();

  // Alle 5 Sekunden frische Werte vom go-e holen
  if (millis() - lastGoePoll > 5000) {
    lastGoePoll = millis();
    fetchGoeStatus();
  }
}
