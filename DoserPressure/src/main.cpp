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
const int RELAY_PIN = 12;     

// --- THRESHOLD & CALIBRATION CONFIGURATION ---
const float PRESSURE_THRESHOLD = 40.0; 
const float VOLTAGE_MIN = 0.333;
const float VOLTAGE_MAX = 3.000;
const float PRESSURE_MAX = 100.0;

// --- TIMER & SAMPLING CONFIGURATION ---
unsigned long lastSensorCheck = 0;
const unsigned long SENSOR_INTERVAL = 1000; // Check every 1000ms (1 second)
const int NUM_READINGS = 3;                  // Small buffer so it fully stabilizes in 3 seconds

struct PressureSensor {
  int pin;
  const char* name;
  int readings[NUM_READINGS];
  int readIndex;
  long total;
  int averageADC;
  float currentPressure;

  // Constructor handles clean zero-initialization on startup
  PressureSensor(int p, const char* n) {
    pin = p;
    name = n;
    readIndex = 0;
    total = 0;
    averageADC = 0;
    currentPressure = 0.0;
    for (int i = 0; i < NUM_READINGS; i++) {
      readings[i] = 0;
    }
  }

  void update() {
    // Subtract the oldest reading
    total = total - readings[readIndex];
    
    // Read fresh raw value
    readings[readIndex] = analogRead(pin);
    
    // Add the new reading to total
    total = total + readings[readIndex];
    
    // Advance index and wrap around if at limit
    readIndex = readIndex + 1;
    if (readIndex >= NUM_READINGS) {
      readIndex = 0;
    }

    // Calculate moving average
    averageADC = total / NUM_READINGS;
    
    // Convert ADC to voltage (Assuming ESP32 12-bit ADC / 3.3V logic)
    float voltage = (averageADC / 4095.0) * 3.3;
   
    // Map voltage to PSI scale
    if (voltage >= VOLTAGE_MIN) {
      currentPressure = ((voltage - VOLTAGE_MIN) / (VOLTAGE_MAX - VOLTAGE_MIN)) * PRESSURE_MAX;
    } else {
      currentPressure = 0.0;
    }
  }
};

// Instantiate the two individual pressure lines
PressureSensor sensor1(SENSOR_1_PIN, "Sensor 1");
PressureSensor sensor2(SENSOR_2_PIN, "Sensor 2");

void triggerClogAlert(PressureSensor triggeredSensor);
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
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, HIGH); // Engage pump relay at startup

  WiFiManager wm;
  
  // Register the captive portal logging callback
  wm.setAPCallback(configModeCallback);

  Serial.println("Starting WiFiManager provisioning step...");
  
  // Blocks here if provisioning is needed; reboots ESP32 automatically on failure
  if (!wm.autoConnect("AIDoser-Setup")) {
    Serial.println("Failed to connect to WiFi and hit timeout. Restarting...");
    delay(3000);
    ESP.restart();
  }

  // Once connected to the local network, print the final destination IP
  Serial.println("\n===========================================");
  Serial.println("✅ WiFi Connected Successfully!");
  Serial.print("Local Network IP Address: ");
  Serial.println(WiFi.localIP()); 
  Serial.println("===========================================\n");

  // Define API routing URL
  server.on("/data", HTTP_GET, handleGetJSON);
  server.begin();
}

void loop() {
  // Constantly process background Wi-Fi traffic at full processor speed
  server.handleClient();

  // Non-blocking clock check: Is it time to read the sensors?
  if (millis() - lastSensorCheck >= SENSOR_INTERVAL) {
    lastSensorCheck = millis(); // Reset clock marker

    // Perform the once-per-second updates
    sensor1.update();
    sensor2.update();

    // Debug tracking out to the serial monitor
    Serial.print("[Timer] ");
    Serial.print(sensor1.name); Serial.print(": "); Serial.print(sensor1.currentPressure, 1); Serial.print(" PSI | ");
    Serial.print(sensor2.name); Serial.print(": "); Serial.print(sensor2.currentPressure, 1); Serial.println(" PSI");

    // Safety logic threshold evaluations
    if (sensor1.currentPressure >= PRESSURE_THRESHOLD) {
      triggerClogAlert(sensor1);
    }
    if (sensor2.currentPressure >= PRESSURE_THRESHOLD) {
      triggerClogAlert(sensor2);
    }
  }
}

void handleGetJSON() {
  JsonDocument doc;
  
  JsonObject s1 = doc["sensor1"].to<JsonObject>();
  s1["name"] = sensor1.name;
  s1["adc"] = sensor1.averageADC;
  s1["pressure_psi"] = serialized(String(sensor1.currentPressure, 2));

  JsonObject s2 = doc["sensor2"].to<JsonObject>();
  s2["name"] = sensor2.name;
  s2["adc"] = sensor2.averageADC;
  s2["pressure_psi"] = serialized(String(sensor2.currentPressure, 2));
  
  doc["pump_status"] = (digitalRead(RELAY_PIN) == HIGH) ? "RUNNING" : "SHUTDOWN";

  String jsonResponse;
  serializeJson(doc, jsonResponse);
  
  server.send(200, "application/json", jsonResponse);
}

void triggerClogAlert(PressureSensor triggeredSensor) {
  Serial.println("\n🛑 !!! EMERGENCY SHUTDOWN !!!");
  Serial.print("⚠️ CLOG DETECTED BY ");
  Serial.print(triggeredSensor.name);
  Serial.print(" at "); Serial.print(triggeredSensor.currentPressure, 1); Serial.println(" PSI!");
 
  digitalWrite(RELAY_PIN, LOW); // Kill power to the dosing hardware
 
  // Safety infinite loop: Keeps web interface alive so dashboards know it dropped offline
  while(true) {
    server.handleClient(); 
    delay(10);
  }
}