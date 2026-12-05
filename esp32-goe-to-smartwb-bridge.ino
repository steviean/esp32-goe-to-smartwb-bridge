/*
 * ESP32 Bridge: go-e Charger (HTTP API v2) -> smartWB / EVSE-WiFi Emulator für openWB (1.9 & 2.x)
 * Ermöglicht die Steuerung eines go-e Chargers über das smartWB-Ladepunktmodul von openWB.
 */


#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>

Preferences preferences;
WebServer server(80);
portMUX_TYPE dataMux = portMUX_INITIALIZER_UNLOCKED;

String cfg_ssid1  = "";
String cfg_pass1  = "";
String cfg_ssid2  = "";
String cfg_pass2  = "";
String cfg_goe_ip = "";

bool apMode = false;
String connectedSsid = "";

int vehicleState    = 1;
bool evseState      = false;
int maxCurrent      = 16;
int actualCurrent   = 0;
float actualPower   = 0.0;
float meterReading  = 0.0;

float currentP1     = 0.0;
float currentP2     = 0.0;
float currentP3     = 0.0;
float voltageP1     = 230.0;
float voltageP2     = 230.0;
float voltageP3     = 230.0;

unsigned long openWbPolls  = 0;
String lastPollStatus      = "Noch kein Abruf";
String lastCmdStatus       = "Noch kein Befehl";
String pendingGoeCmd       = "";

void fetchGoeStatus() {
  if (apMode || WiFi.status() != WL_CONNECTED || cfg_goe_ip.length() < 7) return;

  HTTPClient http;
  String url = "http://" + cfg_goe_ip + "/api/status?filter=car,amp,nrg,wh,eto,frc,alw";
  http.begin(url);
  http.setTimeout(1000);
  int httpCode = http.GET();

  if (httpCode == 200) {
    String payload = http.getString();
    JsonDocument doc;
    if (!deserializeJson(doc, payload)) {
      int car = doc["car"] | 1;
      int vState = (car == 1) ? 1 : ((car == 2) ? 3 : 2);
      bool alw = doc["alw"] | false;
      int amp = alw ? (doc["amp"] | 6) : 0;

      portENTER_CRITICAL(&dataMux);
      vehicleState  = vState;
      evseState     = alw;
      actualCurrent = amp;
      voltageP1     = doc["nrg"][0] | 230.0;
      voltageP2     = doc["nrg"][1] | 230.0;
      voltageP3     = doc["nrg"][2] | 230.0;
      currentP1     = doc["nrg"][4] | 0.0;
      currentP2     = doc["nrg"][5] | 0.0;
      currentP3     = doc["nrg"][6] | 0.0;
      actualPower   = (doc["nrg"][11] | 0.0) / 1000.0;
      meterReading  = (doc["eto"] | (doc["wh"] | 0.0)) / 1000.0;
      lastPollStatus = "OK (200) -> car:" + String(car) + " alw:" + String(alw) + " amp:" + String(amp);
      portEXIT_CRITICAL(&dataMux);
    }
  } else {
    portENTER_CRITICAL(&dataMux);
    lastPollStatus = "HTTP-Fehler: " + String(httpCode);
    portEXIT_CRITICAL(&dataMux);
  }
  http.end();
}

void goeWorkerTask(void *pvParameters) {
  unsigned long lastPoll = 0;
  for (;;) {
    String cmd = "";
    portENTER_CRITICAL(&dataMux);
    if (pendingGoeCmd.length() > 0) {
      cmd = pendingGoeCmd;
      pendingGoeCmd = "";
    }
    portEXIT_CRITICAL(&dataMux);

    if (cmd.length() > 0 && !apMode && WiFi.status() == WL_CONNECTED && cfg_goe_ip.length() >= 7) {
      HTTPClient http;
      http.begin("http://" + cfg_goe_ip + "/api/set?" + cmd);
      http.setTimeout(1200);
      int code = http.GET();
      String resp = http.getString();
      http.end();

      portENTER_CRITICAL(&dataMux);
      lastCmdStatus = cmd + " -> HTTP " + String(code) + " (" + resp + ")";
      portEXIT_CRITICAL(&dataMux);
      lastPoll = millis();
    }

    if (!apMode && millis() - lastPoll > 10000) {
      lastPoll = millis();
      fetchGoeStatus();
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

void handleRoot() {
  String wifiOptions = "";
  int n = WiFi.scanNetworks();
  for (int i = 0; i < n; ++i) {
    String net = WiFi.SSID(i);
    if (net.length() > 0) {
      wifiOptions += "<option value='" + net + "'>" + net + " (" + String(WiFi.RSSI(i)) + " dBm)</option>";
    }
  }

  portENTER_CRITICAL(&dataMux);
  String pStat = lastPollStatus;
  String cStat = lastCmdStatus;
  int vState = vehicleState;
  bool eState = evseState;
  int aCurr = actualCurrent;
  float aPow = actualPower;
  float mRead = meterReading;
  portEXIT_CRITICAL(&dataMux);

  String html = "<!DOCTYPE html><html lang='de'><head><meta charset='UTF-8'><meta name='viewport' content='width=device-width, initial-scale=1.0'><title>go-e Bridge</title>";
  html += "<style>body{font-family:Arial,sans-serif;background:#f4f6f8;margin:0;padding:16px}.card{max-width:500px;margin:0 auto 16px;background:#fff;padding:18px;border-radius:10px;box-shadow:0 2px 6px rgba(0,0,0,.08)}h2{margin-top:0;color:#0b5ed7;font-size:1.2em}h3{margin:14px 0 4px;font-size:.95em;background:#eef4ff;padding:5px 8px;border-radius:4px}label{display:block;margin-top:8px;font-weight:bold;font-size:.88em}input,select{width:100%;padding:8px;margin-top:4px;border:1px solid #ccc;border-radius:5px;box-sizing:border-box}button{margin-top:16px;width:100%;padding:11px;background:#0b5ed7;color:#fff;border:none;border-radius:5px;font-weight:bold;cursor:pointer}table{width:100%;border-collapse:collapse;font-size:.88em}td{padding:6px 4px;border-bottom:1px solid #eee}td:first-child{font-weight:bold;color:#555}</style></head><body>";
  html += "<div class='card'><h2>1. WLANs &amp; go-e IP</h2><form action='/save' method='POST'>";
  html += "<h3>WLAN 1 (Haupt-WLAN)</h3><select onchange=\"if(this.value)document.getElementById('s1').value=this.value;\"><option value=''>-- Gefundenes WLAN --</option>" + wifiOptions + "</select>";
  html += "<label>SSID 1:</label><input type='text' id='s1' name='ssid1' value='" + cfg_ssid1 + "' required>";
  html += "<label>Passwort 1:</label><input type='password' name='pass1' value='" + cfg_pass1 + "'>";
  html += "<h3>WLAN 2 (Ersatz/Repeater, optional)</h3><select onchange=\"if(this.value)document.getElementById('s2').value=this.value;\"><option value=''>-- Gefundenes WLAN --</option>" + wifiOptions + "</select>";
  html += "<label>SSID 2:</label><input type='text' id='s2' name='ssid2' value='" + cfg_ssid2 + "'>";
  html += "<label>Passwort 2:</label><input type='password' name='pass2' value='" + cfg_pass2 + "'>";
  html += "<h3>go-e Charger</h3><label>IP-Adresse go-e:</label><input type='text' name='goe_ip' value='" + cfg_goe_ip + "' required>";
  html += "<button type='submit'>Speichern &amp; Neustarten</button></form></div>";
  html += "<div class='card'><h2>2. Live-Diagnose (Dual-Core)</h2><table>";
  html += "<tr><td>Status:</td><td>" + String(apMode ? "Setup-Hotspot" : "Verbunden (" + connectedSsid + ")") + "</td></tr>";
  html += "<tr><td>ESP32 IP:</td><td>" + (apMode ? WiFi.softAPIP().toString() : WiFi.localIP().toString()) + "</td></tr>";
  html += "<tr><td>go-e IP:</td><td>" + cfg_goe_ip + "</td></tr>";
  html += "<tr><td>WLAN-Signal:</td><td>" + String(WiFi.RSSI()) + " dBm</td></tr>";
  html += "<tr><td>openWB Abfragen:</td><td>" + String(openWbPolls) + "</td></tr>";
  html += "<tr><td>Letzter Poll:</td><td>" + pStat + "</td></tr>";
  html += "<tr><td>Letzter Befehl:</td><td>" + cStat + "</td></tr>";
  html += "<tr><td>vehicleState:</td><td>" + String(vState) + " (1=frei, 2=verbunden, 3=l&auml;dt)</td></tr>";
  html += "<tr><td>evseState:</td><td>" + String(eState ? "true" : "false") + "</td></tr>";
  html += "<tr><td>Soll-Strom:</td><td>" + String(aCurr) + " A</td></tr>";
  html += "<tr><td>Leistung:</td><td>" + String(aPow, 3) + " kW</td></tr>";
  html += "<tr><td>Z&auml;hlerstand:</td><td>" + String(mRead, 3) + " kWh</td></tr>";
  html += "</table></div></body></html>";

  server.send(200, "text/html", html);
}
void handleSave() {
  if (server.hasArg("ssid1") && server.hasArg("goe_ip")) {
    String s1 = server.arg("ssid1");
    String p1 = server.arg("pass1");
    String s2 = server.arg("ssid2");
    String p2 = server.arg("pass2");
    String ip = server.arg("goe_ip");
    s1.trim(); s2.trim(); ip.trim();

    preferences.begin("goe-bridge", false);
    preferences.putString("ssid", s1);
    preferences.putString("pass", p1);
    preferences.putString("ssid2", s2);
    preferences.putString("pass2", p2);
    preferences.putString("goe_ip", ip);
    preferences.end();

    server.send(200, "text/html", "<html><body style='font-family:Arial;text-align:center;padding:40px'><h2>Gespeichert!</h2><p>ESP32 startet neu...</p></body></html>");
    delay(1500);
    ESP.restart();
  } else {
    server.send(400, "text/plain", "Fehlende Parameter");
  }
}

void handleEvseHost() {
  JsonDocument doc;
  doc["type"] = "evseHost";
  JsonArray list = doc["list"].to<JsonArray>();
  JsonObject item = list.add<JsonObject>();

  item["mac"]      = WiFi.macAddress();
  item["uptime"]   = millis() / 1000;
  item["version"]  = "2.4.0";
  item["esp_info"] = "ESP32-DualCore-Bridge";
  item["ip"]       = WiFi.localIP().toString();
  item["subnet"]   = WiFi.subnetMask().toString();
  item["gateway"]  = WiFi.gatewayIP().toString();
  item["dns"]      = WiFi.dnsIP().toString();
  item["rssi"]     = WiFi.RSSI();

  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

void handleGetParameters() {
  openWbPolls++;

  portENTER_CRITICAL(&dataMux);
  int vState = vehicleState;
  bool eState = evseState;
  int aCurr = actualCurrent;
  float aPow = actualPower;
  float mRead = meterReading;
  float c1 = currentP1, c2 = currentP2, c3 = currentP3;
  float v1 = voltageP1, v2 = voltageP2, v3 = voltageP3;
  portEXIT_CRITICAL(&dataMux);

  JsonDocument doc;
  doc["type"] = "parameters";
  JsonArray list = doc["list"].to<JsonArray>();
  JsonObject item = list.add<JsonObject>();

  item["vehicleState"]    = vState;
  item["evseState"]       = eState;
  item["maxCurrent"]      = maxCurrent;
  item["actualCurrent"]   = aCurr;
  item["actualCurrentMA"] = aCurr * 100;
  item["actualPower"]     = aPow;
  item["duration"]        = 0;
  item["alwaysActive"]    = true;
  item["lastActionUser"]  = "openWB";
  item["lastActionUID"]   = "openWB";
  item["energy"]          = 0.0;
  item["mileage"]         = 0.0;
  item["meterReading"]    = mRead;

  item["currentP1"]       = c1;
  item["currentP2"]       = c2;
  item["currentP3"]       = c3;
  item["voltageP1"]       = v1;
  item["voltageP2"]       = v2;
  item["voltageP3"]       = v3;

  int phases = 0;
  if (c1 > 0.5) phases++;
  if (c2 > 0.5) phases++;
  if (c3 > 0.5) phases++;
  item["phasesInUse"]     = (phases > 0) ? phases : 3;

  item["useMeter"]        = true;
  item["RFIDUID"]         = "";
  item["RFIDState"]       = false;
  item["plugState"]       = (vState >= 2);
  item["chargeState"]     = (vState == 3);

  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

void handleSetCurrent() {
  if (server.hasArg("current")) {
    int rawVal = server.arg("current").toInt();
    int newAmp = (rawVal >= 100) ? (rawVal / 100) : rawVal;

    portENTER_CRITICAL(&dataMux);
    if (newAmp >= 6 && newAmp <= 32) {
      actualCurrent = newAmp;
      evseState = true;
      pendingGoeCmd = "amp=" + String(newAmp) + "&frc=2";
    } else if (newAmp == 0) {
      actualCurrent = 0;
      evseState = false;
      pendingGoeCmd = "frc=1";
    }
    lastCmdStatus = "Empfangen: setCurrent=" + String(rawVal);
    portEXIT_CRITICAL(&dataMux);

    server.send(200, "text/plain", "S0_setCurrent to given value");
  } else {
    server.send(400, "text/plain", "E0_err");
  }
}

void handleSetStatus() {
  if (server.hasArg("active")) {
    String active = server.arg("active");

    portENTER_CRITICAL(&dataMux);
    if (active == "true" || active == "1") {
      evseState = true;
      int startAmp = (actualCurrent >= 6) ? actualCurrent : 6;
      pendingGoeCmd = "amp=" + String(startAmp) + "&frc=2";
    } else {
      evseState = false;
      pendingGoeCmd = "frc=1";
    }
    lastCmdStatus = "Empfangen: setStatus=" + active;
    portEXIT_CRITICAL(&dataMux);

    server.send(200, "text/plain", "S0_setStatus to given value");
  } else {
    server.send(400, "text/plain", "E0_err");
  }
}

bool tryConnectWifi(String ssid, String pass, unsigned long timeoutMs) {
  if (ssid.length() == 0) return false;
  WiFi.disconnect(true);
  delay(200);
  WiFi.begin(ssid.c_str(), pass.c_str());
  WiFi.setSleep(false);

  unsigned long startAttempt = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startAttempt < timeoutMs) {
    delay(500);
  }
  if (WiFi.status() == WL_CONNECTED) {
    connectedSsid = ssid;
    return true;
  }
  return false;
}

void setup() {
  Serial.begin(115200);

  preferences.begin("goe-bridge", true);
  cfg_ssid1  = preferences.getString("ssid", "");
  cfg_pass1  = preferences.getString("pass", "");
  cfg_ssid2  = preferences.getString("ssid2", "");
  cfg_pass2  = preferences.getString("pass2", "");
  cfg_goe_ip = preferences.getString("goe_ip", "");
  preferences.end();

  WiFi.mode(WIFI_STA);
  bool connected = tryConnectWifi(cfg_ssid1, cfg_pass1, 12000);
  if (!connected) {
    connected = tryConnectWifi(cfg_ssid2, cfg_pass2, 12000);
  }

  if (!connected) {
    apMode = true;
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP("go-e-Bridge-Setup", "12345678");
  }

  server.on("/", HTTP_GET, handleRoot);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/evseHost", HTTP_GET, handleEvseHost);
  server.on("/getParameters", HTTP_GET, handleGetParameters);
  server.on("/setCurrent", HTTP_GET, handleSetCurrent);
  server.on("/setStatus", HTTP_GET, handleSetStatus);

  server.onNotFound([]() {
    String args = "";
    for (int i = 0; i < server.args(); i++) {
      args += server.argName(i) + "=" + server.arg(i) + "&";
    }
    portENTER_CRITICAL(&dataMux);
    lastCmdStatus = "UNBEKANNT: " + server.uri() + "?" + args;
    portEXIT_CRITICAL(&dataMux);
    server.send(200, "text/plain", "S0_ok");
  });

  server.begin();

  // Hintergrund-Task für go-e Kommunikation auf Core 0 starten
  if (!apMode) {
    xTaskCreatePinnedToCore(goeWorkerTask, "GoeTask", 8192, NULL, 1, NULL, 0);
  }
}

void loop() {
  // Core 1 bedient ausschließlich und verzögerungsfrei openWB
  server.handleClient();
  delay(2);
}

