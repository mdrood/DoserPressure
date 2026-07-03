#include "Arduino.h"
#include <WiFi.h>
#include <WebServer.h>
#include <WiFiManager.h> 
#include <ArduinoJson.h>

// Web server running on port 80
WebServer server(80);

// --- PIN CONFIGURATIONS ---
const int SENSOR_1_PIN = 34;
const int SENSOR_2_PIN = 35; 

// --- THRESHOLD & CALIBRATION CONFIGURATION ---
const float PRESSURE_THRESHOLD = 40.0; // "Clogged" PSI limit
const float VOLTAGE_MIN = 0.333;
const float VOLTAGE_MAX = 3.000;
const float PRESSURE_MAX = 100.0;

// --- TIMER & SAMPLING CONFIGURATION ---
unsigned long lastSensorCheck = 0;
const unsigned long SENSOR_INTERVAL = 1000; // Check every 1000ms (1 second)
const int NUM_READINGS = 3;                  // Rolling history buffer size

// Global status flags to expose via JSON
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

    // Evaluate if this specific line is blocked
    if (currentPressure >= PRESSURE_THRESHOLD) {
      isClogged = true;
    } else {
      isClogged = false; 
    }
  }
};

// Instantiate our pressure sensors
PressureSensor sensor1(SENSOR_1_PIN, "Sensor 1");
PressureSensor sensor2(SENSOR_2_PIN, "Sensor 2");

void handleGetJSON();

// --- WIFIMANAGER CONFIG PORTAL CALLBACK ---
void configModeCallback(WiFiManager *myWiFiManager) {
  Serial.println("\n-------------------------------------------");
  Serial.println("👉 ENTERED CONFIGURATION MODE");
  Serial.print("SSID Broadcast: ");
  Serial.println(myWiFiManager->getConfigPortalSSID());
  Serial.print("Setup IP Address: ");
  Serial.println(WiFi.softAPIP()); 
  Serial.println("-------------------------------------------\n");
}

void setup() {
  Serial.begin(115200);
  
  pinMode(sensor1.pin, INPUT);
  pinMode(sensor2.pin, INPUT);

  WiFiManager wm;
  wm.setAPCallback(configModeCallback);

  Serial.println("Starting WiFiManager provisioning step...");
  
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

  server.on("/data", HTTP_GET, handleGetJSON);
  server.begin();
}

void loop() {
  // Always handle incoming Wi-Fi traffic instantly
  server.handleClient();

  // Run sampling and log evaluations strictly once per second
  if (millis() - lastSensorCheck >= SENSOR_INTERVAL) {
    lastSensorCheck = millis(); 

    sensor1.update();
    sensor2.update();

    // Global flag is true if either line sees a blockage
    systemClogDetected = (sensor1.isClogged || sensor2.isClogged);

    // Continuous logging out to the Serial monitor for debugging
    Serial.print("[Monitor] ");
    Serial.print(sensor1.name); Serial.print(": "); Serial.print(sensor1.currentPressure, 1); Serial.print(" PSI");
    if(sensor1.isClogged) Serial.print(" ⚠️");
    
    Serial.print(" | ");
    
    Serial.print(sensor2.name); Serial.print(": "); Serial.print(sensor2.currentPressure, 1); Serial.print(" PSI");
    if(sensor2.isClogged) Serial.print(" ⚠️");
    
    Serial.println();
  }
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
  
  // The master system can read this top-level key to see if any alerts are active
  doc["any_clog_detected"] = systemClogDetected;

  String jsonResponse;
  serializeJson(doc, jsonResponse);
  
  server.send(200, "application/json", jsonResponse);
}