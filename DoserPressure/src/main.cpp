#include "Arduino.h"
#include <WiFi.h>
#include <WebServer.h>
#include <WiFiManager.h> 
#include <ArduinoJson.h>
#include <Preferences.h> 

// Web server running on port 80
WebServer server(80);

// Preferences object for flash memory
Preferences preferences;

// --- PIN CONFIGURATIONS ---
const int SENSOR_1_PIN = 34;
const int SENSOR_2_PIN = 35; 

// --- CALIBRATION CONFIGURATION ---
const float VOLTAGE_MIN = 0.333;
const float VOLTAGE_MAX = 3.000;
const float PRESSURE_MAX = 100.0;

// Dynamic Threshold Parameter
float pressureThreshold = 20.0; 

// --- TIMER & SAMPLING CONFIGURATION ---
unsigned long lastSensorCheck = 0;
const unsigned long SENSOR_INTERVAL = 1000; 
const int NUM_READINGS = 3;                  

bool systemClogDetected = false;

struct PressureSensor {
  int pin;
  const char* name;
  int readings[NUM_READINGS];
  int readIndex;
  long total;
  int averageADC;
  float currentPressure;
  bool isClogged;

  PressureSensor(int p, const char* n) {
    pin = p;
    name = n;
    readIndex = 0;
    total = 0;
    averageADC = 0;
    currentPressure = 0.0;
    isClogged = false;
    for (int i = 0; i < NUM_READINGS; i++) {
      readings[i] = 0;
    }
  }

  void update() {
    total = total - readings[readIndex];
    readings[readIndex] = analogRead(pin);
    total = total + readings[readIndex];
    
    readIndex = readIndex + 1;
    if (readIndex >= NUM_READINGS) {
      readIndex = 0;
    }

    averageADC = total / NUM_READINGS;
    float voltage = (averageADC / 4095.0) * 3.3;
   
    if (voltage >= VOLTAGE_MIN) {
      currentPressure = ((voltage - VOLTAGE_MIN) / (VOLTAGE_MAX - VOLTAGE_MIN)) * PRESSURE_MAX;
    } else {
      currentPressure = 0.0;
    }

    if (currentPressure >= pressureThreshold) {
      isClogged = true;
    } else {
      isClogged = false; 
    }
  }
};

PressureSensor sensor1(SENSOR_1_PIN, "Sensor 1");
PressureSensor sensor2(SENSOR_2_PIN, "Sensor 2");

// --- WEB PAGES AND ENDPOINTS ---
void handleRootPage();
void handleGetJSON();
void handleSetThreshold();

// Embedded Frontend Interface (HTML/CSS/JS)
const char index_html[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
    <meta name="viewport" content="width=device-width, initial-scale=1">
    <title>Pressure Monitor Setup</title>
    <style>
        body { font-family: Arial, sans-serif; text-align: center; background: #f4f6f9; color: #333; margin: 0; padding: 20px; }
        .container { max-width: 500px; margin: 0 auto; background: white; padding: 25px; border-radius: 12px; box-shadow: 0 4px 10px rgba(0,0,0,0.1); }
        h2 { color: #007bff; margin-top: 0; }
        .sensor-card { background: #f8f9fa; border: 1px solid #e3e6f0; border-left: 5px solid #2e59d9; padding: 15px; margin: 15px 0; border-radius: 6px; text-align: left; }
        .sensor-card.blocked { border-left: 5px solid #e74a3b; background: #fdf2f2; }
        .status-val { float: right; font-weight: bold; font-size: 1.1em; }
        .badge { display: inline-block; padding: 3px 8px; border-radius: 4px; font-size: 0.8em; color: white; float: right; margin-left: 10px; }
        .badge.ok { background: #1cc88a; }
        .badge.warn { background: #e74a3b; animation: blink 1s infinite; }
        .config-section { margin-top: 25px; padding-top: 20px; border-top: 1px solid #e3e6f0; text-align: left; }
        label { font-weight: bold; display: block; margin-bottom: 8px; }
        input[type="number"] { width: 70%; padding: 10px; border: 1px solid #d1d3e2; border-radius: 6px; font-size: 1em; box-sizing: border-box; }
        button { width: 25%; padding: 10px; border: none; background: #007bff; color: white; font-size: 1em; border-radius: 6px; cursor: pointer; float: right; }
        button:hover { background: #0056b3; }
        @keyframes blink { 50% { opacity: 0.5; } }
    </style>
</head>
<body>
    <div class="container">
        <h2>Pressure Monitoring Node</h2>
        
        <div id="card1" class="sensor-card">
            <span style="font-weight:bold;">Line 1 Pressure:</span>
            <span id="badge1" class="badge ok">OK</span>
            <span id="p1" class="status-val">0.0 PSI</span>
        </div>

        <div id="card2" class="sensor-card">
            <span style="font-weight:bold;">Line 2 Pressure:</span>
            <span id="badge2" class="badge ok">OK</span>
            <span id="p2" class="status-val">0.0 PSI</span>
        </div>

        <div class="config-section">
            <label for="thresholdInput">Alert Limit Threshold (PSI):</label>
            <input type="number" id="thresholdInput" step="0.1" min="1" max="100">
            <button onclick="updateThreshold()">Save</button>
        </div>
    </div>

    <script>
        // Fetch variables right away on layout render
        function updateData() {
            fetch('/data')
                .then(res => res.json())
                .then(data => {
                    document.getElementById('p1').innerText = data.sensor1.pressure_psi + " PSI";
                    document.getElementById('p2').innerText = data.sensor2.pressure_psi + " PSI";
                    
                    // Handle dynamic styling updates for Line 1
                    if(data.sensor1.blocked) {
                        document.getElementById('card1').className = "sensor-card blocked";
                        document.getElementById('badge1').className = "badge warn";
                        document.getElementById('badge1').innerText = "CLOGGED";
                    } else {
                        document.getElementById('card1').className = "sensor-card";
                        document.getElementById('badge1').className = "badge ok";
                        document.getElementById('badge1').innerText = "OK";
                    }

                    // Handle dynamic styling updates for Line 2
                    if(data.sensor2.blocked) {
                        document.getElementById('card2').className = "sensor-card blocked";
                        document.getElementById('badge2').className = "badge warn";
                        document.getElementById('badge2').innerText = "CLOGGED";
                    } else {
                        document.getElementById('card2').className = "sensor-card";
                        document.getElementById('badge2').className = "badge ok";
                        document.getElementById('badge2').innerText = "OK";
                    }

                    // Synchronize threshold box if not currently focused by user input
                    if(document.activeElement !== document.getElementById('thresholdInput')) {
                        document.getElementById('thresholdInput').value = data.configured_threshold_psi;
                    }
                });
        }

        function updateThreshold() {
            let val = document.getElementById('thresholdInput').value;
            fetch('/set_threshold?val=' + val)
                .then(res => res.json())
                .then(data => {
                    if(data.status === "success") alert("Threshold saved: " + data.updated_threshold_psi + " PSI");
                });
        }

        // Run data update cycle every 1000ms
        setInterval(updateData, 1000);
        updateData();
    </script>
</body>
</html>
)rawliteral";

void configModeCallback(WiFiManager *myWiFiManager) {
  Serial.println("\n-------------------------------------------");
  Serial.println("👉 ENTERED CONFIGURATION MODE");
  Serial.print("Setup IP Address: ");
  Serial.println(WiFi.softAPIP()); 
  Serial.println("-------------------------------------------\n");
}

void setup() {
  Serial.begin(115200);
  
  pinMode(sensor1.pin, INPUT);
  pinMode(sensor2.pin, INPUT);

  preferences.begin("doser", false);
  pressureThreshold = preferences.getFloat("threshold", 20.0);

  WiFiManager wm;
  wm.setAPCallback(configModeCallback);

  if (!wm.autoConnect("AIDoser-Setup")) {
    Serial.println("Failed to connect to WiFi and hit timeout. Restarting...");
    delay(3000);
    ESP.restart();
  }

  Serial.println("\n===========================================");
  Serial.println("✅ WiFi Connected Successfully!");
  Serial.print("Local Network IP Address: ");
  Serial.println(WiFi.localIP()); 
  Serial.println("===========================================\n");

  // Endpoint Router Mappings
  server.on("/", HTTP_GET, handleRootPage);
  server.on("/data", HTTP_GET, handleGetJSON);
  server.on("/set_threshold", HTTP_GET, handleSetThreshold);
  server.begin();
}

void loop() {
  server.handleClient();

  if (millis() - lastSensorCheck >= SENSOR_INTERVAL) {
    lastSensorCheck = millis(); 

    sensor1.update();
    sensor2.update();

    systemClogDetected = (sensor1.isClogged || sensor2.isClogged);

    Serial.print("[Monitor] Limit: "); Serial.print(pressureThreshold, 1); Serial.print(" PSI | ");
    Serial.print(sensor1.name); Serial.print(": "); Serial.print(sensor1.currentPressure, 1); Serial.print(" PSI");
    if(sensor1.isClogged) Serial.print(" ⚠️");
    Serial.print(" | ");
    Serial.print(sensor2.name); Serial.print(": "); Serial.print(sensor2.currentPressure, 1); Serial.print(" PSI");
    if(sensor2.isClogged) Serial.print(" ⚠️");
    Serial.println();
  }
}

// Server out the HTML/JS frontend interface layout
void handleRootPage() {
  server.send(200, "text/html", index_html);
}

void handleGetJSON() {
  JsonDocument doc;
  
  JsonObject s1 = doc["sensor1"].to<JsonObject>();
  s1["name"] = sensor1.name;
  s1["adc"] = sensor1.averageADC;
  s1["pressure_psi"] = serialized(String(sensor1.currentPressure, 2));
  s1["blocked"] = sensor1.isClogged;

  JsonObject s2 = doc["sensor2"].to<JsonObject>();
  s2["name"] = sensor2.name;
  s2["adc"] = sensor2.averageADC;
  s2["pressure_psi"] = serialized(String(sensor2.currentPressure, 2));
  s2["blocked"] = sensor2.isClogged;
  
  doc["configured_threshold_psi"] = serialized(String(pressureThreshold, 1));
  doc["any_clog_detected"] = systemClogDetected;

  String jsonResponse;
  serializeJson(doc, jsonResponse);
  server.send(200, "application/json", jsonResponse);
}

void handleSetThreshold() {
  if (server.hasArg("val")) {
    String valueStr = server.arg("val");
    float newThreshold = valueStr.toFloat();

    if (newThreshold > 0.0 && newThreshold <= PRESSURE_MAX) {
      pressureThreshold = newThreshold;
      preferences.putFloat("threshold", pressureThreshold);

      String output = "{\"status\":\"success\",\"updated_threshold_psi\":" + String(pressureThreshold, 1) + "}";
      server.send(200, "application/json", output);
      return;
    }
  }
  server.send(400, "application/json", "{\"status\":\"error\",\"message\":\"Invalid range\"}");
}