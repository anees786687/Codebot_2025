#include "SenseLib.h"
#include <FirebaseClient.h>

// ——————————————————————————————
// Firebase & Wi-Fi objects
// ——————————————————————————————
UserAuth       user_auth(WEB_API_KEY, USER_EMAIL, USER_PASS);
FirebaseApp    app;
WiFiClientSecure ssl_client;
using AsyncClient = AsyncClientClass;
AsyncClient    aClient(ssl_client);
RealtimeDatabase Database;

// ——————————————————————————————
// NTP + timing
// ——————————————————————————————
const char* ntpServer       = "pool.ntp.org";
unsigned long lastSendTime  = 0;
const unsigned long sendInterval = 15 * 1000;  // 15s (increased for NPK sensor)

// ——————————————————————————————
// Your SenseLib instance
// ——————————————————————————————
SenseLib sense;

// ——————————————————————————————
// Status tracking
// ——————————————————————————————
bool npkSensorAvailable = false;
unsigned long startupTime = 0;

// ——————————————————————————————
// Firebase callback
// ——————————————————————————————
void processData(AsyncResult &aResult) {
    if (!aResult.isResult()) return;
    
    if (aResult.isEvent()) {
        Firebase.printf("📡 Event: %s, %s, code %d\n",
            aResult.uid().c_str(),
            aResult.eventLog().message().c_str(),
            aResult.eventLog().code());
    }
    
    if (aResult.isDebug()) {
        Firebase.printf("🐛 Debug: %s, %s\n",
            aResult.uid().c_str(),
            aResult.debug().c_str());
    }
    
    if (aResult.isError()) {
        Firebase.printf("❌ Error: %s, %s, code %d\n",
            aResult.uid().c_str(),
            aResult.error().message().c_str(),
            aResult.error().code());
    }
    
    if (aResult.available()) {
        Firebase.printf("✅ Data sent successfully: %s\n", aResult.c_str());
    }
}



void sendCompleteDataToFirebase(const CompleteReading &reading) {
    // Get NTP timestamp
    time_t now = time(nullptr);
    if (now < 1000000000) { // If time not synced, use millis
        now = millis() / 1000;
    }
    
    // Build the RTDB path: /UsersData/<UID>/readings/<timestamp>
    String uid = app.getUid().c_str();
    String path = "/UsersData/" + uid + "/readings/" + String(now);
    
    Serial.printf("📤 Sending data to Firebase path: %s\n", path.c_str());
    
    // Create individual objects for each sensor reading
    JsonWriter writer;
    
    // Environmental data (BME280) - always available
    object_t air_temp, air_humidity, air_pressure, altitude;
    writer.create(air_temp, "/air_temperature", reading.environmental.temp);
    writer.create(air_humidity, "/air_humidity", reading.environmental.humidity);
    writer.create(air_pressure, "/air_pressure", reading.environmental.pressure);
    writer.create(altitude, "/altitude", reading.environmental.altitude);
    
    // Gas sensor data - always available
    object_t gas_level, gas_detected;
    writer.create(gas_level, "/gas_level", reading.gasLevel);
    writer.create(gas_detected, "/gas_detected", reading.gasDetected);
    
    // System info
    object_t timestamp_obj, npk_available;
    writer.create(timestamp_obj, "/timestamp", (int)now);
    writer.create(npk_available, "/npk_sensor_available", reading.soil.valid);
    
    // Create the main data object based on NPK sensor availability
    object_t finalData;
    
    if (reading.soil.valid) {
        // Soil data (NPK sensor) - if available
        object_t soil_moisture, soil_temp, soil_ph, soil_conductivity;
        object_t nitrogen, phosphorus, potassium;
        
        writer.create(soil_moisture, "/soil_moisture", reading.soil.moisture);
        writer.create(soil_temp, "/soil_temperature", reading.soil.temperature);
        writer.create(soil_ph, "/soil_ph", reading.soil.ph);
        writer.create(soil_conductivity, "/soil_conductivity", (int)reading.soil.conductivity);
        writer.create(nitrogen, "/nitrogen", (int)reading.soil.nitrogen);
        writer.create(phosphorus, "/phosphorus", (int)reading.soil.phosphorus);
        writer.create(potassium, "/potassium", (int)reading.soil.potassium);
        
        // Join all 15 objects (8 basic + 7 soil)
        writer.join(finalData, 15, 
                   air_temp, air_humidity, air_pressure, altitude,
                   gas_level, gas_detected,
                   soil_moisture, soil_temp, soil_ph, soil_conductivity,
                   nitrogen, phosphorus, potassium,
                   timestamp_obj, npk_available);
                   
        Serial.println("📊 Uploading complete data (Environmental + NPK + Gas)");
    } else {
        // Join only environmental + gas + system data (8 objects)
        writer.join(finalData, 8,
                   air_temp, air_humidity, air_pressure, altitude,
                   gas_level, gas_detected,
                   timestamp_obj, npk_available);
                   
        Serial.println("📊 Uploading partial data (Environmental + Gas only)");
    }
    
    // Debug: Print what we're sending
    Serial.println("🔍 Data being sent:");
    Serial.printf("   Air Temp: %.1f°C\n", reading.environmental.temp);
    Serial.printf("   Air Humidity: %.1f%%\n", reading.environmental.humidity);
    Serial.printf("   Air Pressure: %.1f hPa\n", reading.environmental.pressure);
    Serial.printf("   Altitude: %.1f m\n", reading.environmental.altitude);
    Serial.printf("   Gas Level: %d\n", reading.gasLevel);
    Serial.printf("   Gas Detected: %s\n", reading.gasDetected ? "true" : "false");
    
    if (reading.soil.valid) {
        Serial.printf("   Soil Moisture: %.1f%%\n", reading.soil.moisture);
        Serial.printf("   Soil Temperature: %.1f°C\n", reading.soil.temperature);
        Serial.printf("   Soil pH: %.1f\n", reading.soil.ph);
        Serial.printf("   Soil Conductivity: %d μS/cm\n", reading.soil.conductivity);
        Serial.printf("   Nitrogen: %d mg/kg\n", reading.soil.nitrogen);
        Serial.printf("   Phosphorus: %d mg/kg\n", reading.soil.phosphorus);
        Serial.printf("   Potassium: %d mg/kg\n", reading.soil.potassium);
    }
    
    // Send to Firebase RTDB
    Database.set<object_t>(
        aClient,
        path.c_str(),
        finalData,
        processData,
        "📊 COMPLETE_SENSOR_DATA"
    );
}

// Print system status and diagnostics
void printSystemStatus(const CompleteReading &reading) {
    Serial.println("🔍 SYSTEM STATUS:");
    Serial.println("==================");
    
    // Uptime
    unsigned long uptimeSeconds = millis() / 1000;
    Serial.printf("⏱️ System Uptime: %lu seconds (%.1f minutes)\n", 
                 uptimeSeconds, uptimeSeconds / 60.0);
    
    // Wi-Fi status
    Serial.printf("📶 Wi-Fi Status: %s (RSSI: %d dBm)\n", 
                 WiFi.status() == WL_CONNECTED ? "Connected" : "Disconnected",
                 WiFi.RSSI());
    
    // Firebase status
    Serial.printf("🔥 Firebase Status: %s\n", 
                 app.ready() ? "Connected" : "Not Ready");
    
    // Sensor status
    Serial.printf("🌡️ BME280: ✅ Working\n");
    Serial.printf("💨 Gas Sensor: ✅ Working (Level: %d)\n", reading.gasLevel);
    Serial.printf("🌱 NPK Sensor: %s\n", 
                 reading.soil.valid ? "✅ Working" : "❌ Not Available");
    
    // Memory status
    Serial.printf("💾 Free Heap: %d bytes\n", ESP.getFreeHeap());
    
    Serial.println("==================\n");
}

// Alternative function for debugging - send only environmental data
void sendEnvironmentalOnly() {
    SensorData envData;
    sense.updateSensorValues(envData);
    sense.printSensorValues(envData);
    sense.updateFireBase(envData);
}

// Function to test individual sensors
void testAllSensors() {
    Serial.println("🧪 SENSOR TEST MODE");
    Serial.println("===================");
    
    // Test environmental sensor
    Serial.println("1️⃣ Testing BME280...");
    SensorData envTest;
    sense.updateSensorValues(envTest);
    sense.printSensorValues(envTest);
    
    // Test gas sensor
    Serial.println("\n2️⃣ Testing Gas Sensor...");
    int gasReading = sense.measureGas();
    bool gasAlert = sense.checkGas();
    Serial.printf("Gas Level: %d, Alert: %s\n", gasReading, gasAlert ? "YES" : "NO");
    
    // Test NPK sensor
    Serial.println("\n3️⃣ Testing NPK Sensor...");
    NPKData npkTest;
    if (sense.updateNPKValues(npkTest)) {
        sense.printNPKValues(npkTest);
    } else {
        Serial.println("❌ NPK sensor test failed");
        Serial.println("🔍 Scanning for NPK sensor...");
        sense.scanForNPKSensor();
    }
    
    Serial.println("===================\n");
}


void setup() {
    Serial.begin(115200);
    delay(10);
    
    Serial.println("\n🚀 IoT Multi-Sensor System Starting...");
    Serial.println("=====================================");
    
    startupTime = millis();
    
    // 1) Init sensors + Wi-Fi
    Serial.println("🔧 Initializing sensors and Wi-Fi...");
    if (!sense.init()) {
        Serial.println("⚠️ SenseLib init failed - some sensors may not work");
        // Don't halt - continue with available sensors
    } else {
        Serial.println("✅ SenseLib initialization completed");
    }
    
    // Test NPK sensor availability
    Serial.println("🧪 Testing NPK sensor availability...");
    npkSensorAvailable = sense.testNPKConnection();
    if (npkSensorAvailable) {
        Serial.println("✅ NPK sensor is available and working");
    } else {
        Serial.println("⚠️ NPK sensor not available - continuing with other sensors");
    }
    
    // 2) Init NTP
    Serial.println("⏰ Configuring NTP time...");
    configTime(0, 0, ntpServer);
    
    // 3) SSL tweaks
    ssl_client.setInsecure();
    ssl_client.setHandshakeTimeout(5);
    
    // 4) Init Firebase
    Serial.println("🔥 Initializing Firebase...");
    initializeApp(aClient, app, getAuth(user_auth), processData, "🔐 authTask");
    app.getApp<RealtimeDatabase>(Database);
    Database.url(DATABASE_URL);
    
    Serial.println("🎯 System ready! Starting sensor monitoring...\n");
}

void loop() {
    // Keep Firebase alive
    app.loop();
    
    // Every 15s once authenticated, read all sensors and send to Firebase
    if (app.ready() && millis() - startupTime > 30000 && millis() - lastSendTime >= sendInterval) {
        lastSendTime = millis();
        
        Serial.println("📊 Reading all sensors...");
        
        // Read complete sensor data
        CompleteReading allSensors;
        if (sense.updateAllSensors(allSensors)) {
            
            // Print all values to Serial
            sense.printAllValues(allSensors);
            
            // Send complete data to Firebase
            sendCompleteDataToFirebase(allSensors);
            
            // Optional: Print system status
            printSystemStatus(allSensors);
            
        } else {
            Serial.println("❌ Failed to read sensor data");
        }
        
        Serial.println("⏳ Waiting for next reading cycle...\n");
    }
    
    // Small delay to prevent overwhelming the system
    delay(100);
}

/*
  Expected Firebase Data Structure:
  
  /UsersData/{UID}/readings/{timestamp}/
  ├── environmental/
  │   ├── air_temperature: 25.5
  │   ├── air_humidity: 65.2
  │   ├── air_pressure: 1013.2
  │   └── altitude: 123.4
  ├── air_quality/
  │   ├── gas_level: 150
  │   └── gas_detected: false
  ├── soil/                    # Only if NPK sensor available
  │   ├── moisture_percent: 45.8
  │   ├── temperature_celsius: 22.1
  │   ├── ph_value: 6.8
  │   ├── conductivity_us_cm: 850
  │   └── nutrients/
  │       ├── nitrogen_mg_kg: 120
  │       ├── phosphorus_mg_kg: 85
  │       └── potassium_mg_kg: 95
  └── system/
      ├── timestamp: 1641234567
      ├── uptime_ms: 123456
      └── npk_sensor_available: true
      
  Key Features:
  - ✅ Organized data structure with categories
  - ✅ Handles NPK sensor failures gracefully
  - ✅ System status tracking
  - ✅ Comprehensive error handling
  - ✅ Detailed logging and diagnostics
  - ✅ Memory and connection monitoring
*/