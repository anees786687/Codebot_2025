// SenseLib.cpp
#include "SenseLib.h"
#include <FirebaseClient.h>

// These externs pick up the objects & callback you declare in your .ino:
extern FirebaseApp      app;
extern AsyncClientClass aClient;  
extern RealtimeDatabase Database;
extern void processData(AsyncResult &aResult);

SenseLib::SenseLib() : _npkSerial(2) {} // Initialize UART2 for NPK sensor

bool SenseLib::init() {
    Serial.print("Connecting to Wi-Fi");
    if (!initWifi()) return false;
    Serial.println("  ✓");
    
    Serial.print("Initializing sensors");
    if (!initSensors()) return false;
    Serial.println("  ✓");
    
    Serial.print("Initializing NPK sensor");
    if (!initNPKSensor()) {
        Serial.println("  ⚠️ NPK sensor failed - continuing without it");
    } else {
        Serial.println("  ✓");
    }
    
    return true;
}

bool SenseLib::initWifi() {
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 10000) {
        Serial.print('.');
        delay(500);
    }
    return WiFi.status() == WL_CONNECTED;
}

bool SenseLib::initSensors() {
    if (!_bme.begin(0x76)) {
        Serial.println("Could not find BME280 sensor!");
        return false;
    }

    // initialize gas sensor
    analogSetAttenuation(ADC_11db); // attenuate ADC to achieve 3v3
    pinMode(GAS_DO_PIN, INPUT);
    Serial.println("Warming up gas sensor!");
    delay(20000);
    return true;
}

bool SenseLib::initNPKSensor() {
    // Initialize UART2 for NPK sensor with correct baud rate from datasheet
    _npkSerial.begin(NPK_BAUD_RATE, SERIAL_8N1, NPK_RX_PIN, NPK_TX_PIN);
    
    Serial.printf("\n📡 NPK Sensor Configuration:\n");
    Serial.printf("   • Baud Rate: %d\n", NPK_BAUD_RATE);
    Serial.printf("   • RX Pin: GPIO%d\n", NPK_RX_PIN);
    Serial.printf("   • TX Pin: GPIO%d\n", NPK_TX_PIN);
    Serial.printf("   • Address: 0x%02X\n", NPK_SENSOR_ADDRESS);
    
    delay(1000); // Allow sensor to stabilize
    
    // Test communication
    return testNPKConnection();
}

bool SenseLib::testNPKConnection() {
    Serial.println("🔍 Testing NPK sensor connection...");
    
    // Try to read moisture register as a simple test
    uint16_t testValue = readSingleNPKRegister(REG_MOISTURE);
    
    if (testValue != 0xFFFF) {
        Serial.println("✅ NPK sensor communication successful!");
        return true;
    } else {
        Serial.println("❌ NPK sensor communication failed!");
        return false;
    }
}

void SenseLib::updateSensorValues(SensorData &sd) {
    sd.temp     = _bme.readTemperature();
    sd.pressure = _bme.readPressure() / 100.0F;
    sd.altitude = _bme.readAltitude(SEALEVELPRESSURE_HPA);
    sd.humidity = _bme.readHumidity();
}

bool SenseLib::updateNPKValues(NPKData &npk) {
    return readNPKSensorData(npk);
}

bool SenseLib::updateAllSensors(CompleteReading &reading) {
    // Read environmental sensors (BME280)
    updateSensorValues(reading.environmental);
    
    // Read soil sensors (NPK)
    reading.soil.valid = updateNPKValues(reading.soil);
    
    // Read gas sensor
    reading.gasLevel = measureGas();
    reading.gasDetected = checkGas();
    
    // Set timestamp
    reading.timestamp = millis();
    
    return true; // Always return true for environmental sensors
}

bool SenseLib::readNPKSensorData(NPKData &data) {
    // Read all soil parameters in one request (registers 0x0000 to 0x0006)
    uint8_t request[8];
    buildModbusRequest(request, NPK_SENSOR_ADDRESS, NPK_FUNCTION_CODE, 0x0000, 7);
    
    // Clear receive buffer
    while (_npkSerial.available()) {
        _npkSerial.read();
    }
    
    // Send request
    _npkSerial.write(request, 8);
    _npkSerial.flush();
    
    // Wait for response
    delay(200); // Give sensor time to respond
    
    // Read response
    uint8_t response[32];
    int bytesReceived = 0;
    unsigned long startTime = millis();
    
    while (millis() - startTime < 1000 && bytesReceived < 32) {
        if (_npkSerial.available()) {
            response[bytesReceived] = _npkSerial.read();
            bytesReceived++;
        }
    }
    
    // Expected response: Address(1) + Function(1) + ByteCount(1) + Data(14) + CRC(2) = 19 bytes
    if (bytesReceived < 19) {
        Serial.printf("❌ NPK: Insufficient data received: %d bytes\n", bytesReceived);
        data.valid = false;
        return false;
    }
    
    // Validate response
    if (response[0] != NPK_SENSOR_ADDRESS || response[1] != NPK_FUNCTION_CODE) {
        Serial.println("❌ NPK: Invalid response header");
        data.valid = false;
        return false;
    }
    
    // Verify CRC
    uint16_t receivedCRC = (response[bytesReceived-1] << 8) | response[bytesReceived-2];
    uint16_t calculatedCRC = calculateCRC16(response, bytesReceived - 2);
    
    if (receivedCRC != calculatedCRC) {
        Serial.println("❌ NPK: CRC error in response");
        data.valid = false;
        return false;
    }
    
    // Parse data (big-endian format)
    int dataIndex = 3; // Start of data
    
    // Moisture (register 0x0000) - expanded 10 times
    uint16_t moistureRaw = (response[dataIndex] << 8) | response[dataIndex + 1];
    data.moisture = moistureRaw / 10.0;
    dataIndex += 2;
    
    // Temperature (register 0x0001) - expanded 10 times, complement for negative
    uint16_t tempRaw = (response[dataIndex] << 8) | response[dataIndex + 1];
    if (tempRaw > 32767) { // Negative temperature (two's complement)
        data.temperature = -(65536 - tempRaw) / 10.0;
    } else {
        data.temperature = tempRaw / 10.0;
    }
    dataIndex += 2;
    
    // Conductivity (register 0x0002)
    data.conductivity = (response[dataIndex] << 8) | response[dataIndex + 1];
    dataIndex += 2;
    
    // pH (register 0x0003) - expanded 10 times
    uint16_t phRaw = (response[dataIndex] << 8) | response[dataIndex + 1];
    data.ph = phRaw / 10.0;
    dataIndex += 2;
    
    // Nitrogen (register 0x0004)
    data.nitrogen = (response[dataIndex] << 8) | response[dataIndex + 1];
    dataIndex += 2;
    
    // Phosphorus (register 0x0005)
    data.phosphorus = (response[dataIndex] << 8) | response[dataIndex + 1];
    dataIndex += 2;
    
    // Potassium (register 0x0006)
    data.potassium = (response[dataIndex] << 8) | response[dataIndex + 1];
    
    data.valid = true;
    data.timestamp = millis();
    
    return true;
}

uint16_t SenseLib::readSingleNPKRegister(uint16_t registerAddress) {
    uint8_t request[8];
    buildModbusRequest(request, NPK_SENSOR_ADDRESS, NPK_FUNCTION_CODE, registerAddress, 1);
    
    // Clear buffer
    while (_npkSerial.available()) {
        _npkSerial.read();
    }
    
    // Send request
    _npkSerial.write(request, 8);
    _npkSerial.flush();
    
    // Wait for response
    delay(100);
    
    // Read response
    uint8_t response[8];
    int bytesReceived = 0;
    unsigned long startTime = millis();
    
    while (millis() - startTime < 500 && bytesReceived < 8) {
        if (_npkSerial.available()) {
            response[bytesReceived] = _npkSerial.read();
            bytesReceived++;
        }
    }
    
    if (bytesReceived >= 7 && response[0] == NPK_SENSOR_ADDRESS && response[1] == NPK_FUNCTION_CODE) {
        return (response[3] << 8) | response[4];
    }
    
    return 0xFFFF; // Error value
}

void SenseLib::buildModbusRequest(uint8_t *request, uint8_t address, uint8_t function, 
                                 uint16_t startReg, uint16_t numRegs) {
    request[0] = address;
    request[1] = function;
    request[2] = (startReg >> 8) & 0xFF;
    request[3] = startReg & 0xFF;
    request[4] = (numRegs >> 8) & 0xFF;
    request[5] = numRegs & 0xFF;
    
    // Calculate CRC
    uint16_t crc = calculateCRC16(request, 6);
    request[6] = crc & 0xFF;
    request[7] = (crc >> 8) & 0xFF;
}

uint16_t SenseLib::calculateCRC16(uint8_t *data, uint16_t length) {
    uint16_t crc = 0xFFFF;
    
    for (uint16_t i = 0; i < length; i++) {
        crc ^= (uint16_t)data[i];
        
        for (uint8_t j = 0; j < 8; j++) {
            if (crc & 0x0001) {
                crc >>= 1;
                crc ^= 0xA001;
            } else {
                crc >>= 1;
            }
        }
    }
    
    return crc;
}

void SenseLib::printSensorValues(const SensorData &sd) {
    Serial.print("Temperature: ");  Serial.print(sd.temp);     Serial.println(" °C");
    Serial.print("Pressure: ");     Serial.print(sd.pressure); Serial.println(" hPa");
    Serial.print("Altitude: ");     Serial.print(sd.altitude); Serial.println(" m");
    Serial.print("Humidity: ");     Serial.print(sd.humidity); Serial.println(" %");
}

void SenseLib::printNPKValues(const NPKData &npk) {
    if (!npk.valid) {
        Serial.println("❌ NPK Data: Invalid");
        return;
    }
    
    Serial.println("\n🌱 Soil Sensor Readings:");
    Serial.println("========================");
    Serial.printf("💧 Soil Moisture:  %.1f%%\n", npk.moisture);
    Serial.printf("🌡️ Soil Temp:      %.1f°C\n", npk.temperature);
    Serial.printf("⚡ Conductivity:   %d μS/cm\n", npk.conductivity);
    Serial.printf("🧪 pH:             %.1f\n", npk.ph);
    Serial.printf("🟢 Nitrogen (N):   %d mg/kg\n", npk.nitrogen);
    Serial.printf("🔵 Phosphorus (P): %d mg/kg\n", npk.phosphorus);
    Serial.printf("🟡 Potassium (K):  %d mg/kg\n", npk.potassium);
    Serial.println("========================\n");
}

void SenseLib::printAllValues(const CompleteReading &reading) {
    Serial.println("\n📊 Complete Sensor Reading:");
    Serial.println("============================");
    
    // Environmental data
    Serial.println("🌤️ Environmental Sensors (BME280):");
    Serial.printf("   Air Temperature:  %.1f°C\n", reading.environmental.temp);
    Serial.printf("   Air Pressure:     %.1f hPa\n", reading.environmental.pressure);
    Serial.printf("   Air Humidity:     %.1f%%\n", reading.environmental.humidity);
    Serial.printf("   Altitude:         %.1f m\n", reading.environmental.altitude);
    
    // Soil data
    if (reading.soil.valid) {
        Serial.println("\n🌱 Soil Sensors (ZTS-3002):");
        Serial.printf("   Soil Moisture:    %.1f%%\n", reading.soil.moisture);
        Serial.printf("   Soil Temperature: %.1f°C\n", reading.soil.temperature);
        Serial.printf("   Conductivity:     %d μS/cm\n", reading.soil.conductivity);
        Serial.printf("   pH:               %.1f\n", reading.soil.ph);
        Serial.printf("   Nitrogen (N):     %d mg/kg\n", reading.soil.nitrogen);
        Serial.printf("   Phosphorus (P):   %d mg/kg\n", reading.soil.phosphorus);
        Serial.printf("   Potassium (K):    %d mg/kg\n", reading.soil.potassium);
    } else {
        Serial.println("\n🌱 Soil Sensors: ❌ Not available");
    }
    
    // Gas data
    Serial.println("\n💨 Gas Sensor:");
    Serial.printf("   Gas Level:        %d\n", reading.gasLevel);
    Serial.printf("   Gas Detected:     %s\n", reading.gasDetected ? "YES" : "NO");
    
    Serial.printf("\n⏰ Timestamp: %lu ms\n", reading.timestamp);
    Serial.println("============================\n");
}

void SenseLib::updateFireBase(const SensorData &sd) {
    // 1) Get an NTP timestamp (requires configTime() in setup)
    time_t now = time(nullptr);

    // 2) Build the RTDB path: /UsersData/<UID>/readings/<timestamp>
    String uid  = app.getUid().c_str();
    String path = "/UsersData/" + uid + "/readings/" + String(now);

    // 3) Pack your four values into a single JSON object
    object_t obj1, obj2, obj3, obj4, jsonData;
    JsonWriter writer;
    writer.create(obj1, "/temperature", sd.temp);
    writer.create(obj2, "/humidity",    sd.humidity);
    writer.create(obj3, "/pressure",    sd.pressure);
    writer.create(obj4, "/timestamp",   (int)now);
    writer.join(jsonData, 4, obj1, obj2, obj3, obj4);

    // 4) Send it to RTDB
    Database.set<object_t>(
        aClient,
        path.c_str(),
        jsonData,
        processData,
        "RTDB_Send_Data"
    );
}

void SenseLib::updateFireBaseComplete(const CompleteReading &reading) {
    // Get NTP timestamp
    time_t now = time(nullptr);

    // Build the RTDB path
    String uid  = app.getUid().c_str();
    String path = "/UsersData/" + uid + "/readings/" + String(now);

    // Create comprehensive JSON object with all sensor data
    object_t obj1, obj2, obj3, obj4, obj5, obj6, obj7, obj8, obj9, obj10, obj11, obj12, obj13, jsonData;
    JsonWriter writer;
    
    // Environmental data
    writer.create(obj1, "/air_temperature", reading.environmental.temp);
    writer.create(obj2, "/air_humidity", reading.environmental.humidity);
    writer.create(obj3, "/air_pressure", reading.environmental.pressure);
    writer.create(obj4, "/altitude", reading.environmental.altitude);
    
    // Gas data
    writer.create(obj5, "/gas_level", reading.gasLevel);
    writer.create(obj6, "/gas_detected", reading.gasDetected);
    
    // Soil data (if available)
    if (reading.soil.valid) {
        writer.create(obj7, "/soil_moisture", reading.soil.moisture);
        writer.create(obj8, "/soil_temperature", reading.soil.temperature);
        writer.create(obj9, "/soil_ph", reading.soil.ph);
        writer.create(obj10, "/soil_conductivity", (int)reading.soil.conductivity);
        writer.create(obj11, "/nitrogen", (int)reading.soil.nitrogen);
        writer.create(obj12, "/phosphorus", (int)reading.soil.phosphorus);
        writer.create(obj13, "/potassium", (int)reading.soil.potassium);
        
        // Join all objects (13 total)
        writer.join(jsonData, 13, obj1, obj2, obj3, obj4, obj5, obj6, obj7, obj8, obj9, obj10, obj11, obj12, obj13);
    } else {
        // Join only environmental + gas data (6 total)
        writer.join(jsonData, 6, obj1, obj2, obj3, obj4, obj5, obj6);
    }
    
    // Add timestamp
    object_t timestampObj, finalData;
    writer.create(timestampObj, "/timestamp", (int)now);
    writer.join(finalData, 2, jsonData, timestampObj);

    // Send to Firebase
    Database.set<object_t>(
        aClient,
        path.c_str(),
        finalData,
        processData,
        "RTDB_Send_Complete_Data"
    );
}

int SenseLib::measureGas() {
    int val = analogRead(GAS_AO_PIN);
    return val;
}

bool SenseLib::checkGas() {
    return (digitalRead(GAS_DO_PIN));
}

bool SenseLib::scanForNPKSensor() {
    Serial.println("🔍 Scanning for NPK sensor...");
    
    for (uint8_t addr = 1; addr <= 10; addr++) {
        Serial.printf("   Testing address 0x%02X... ", addr);
        
        uint8_t request[8];
        buildModbusRequest(request, addr, NPK_FUNCTION_CODE, REG_MOISTURE, 1);
        
        // Clear buffer
        while (_npkSerial.available()) _npkSerial.read();
        
        // Send request
        _npkSerial.write(request, 8);
        _npkSerial.flush();
        
        delay(200);
        
        if (_npkSerial.available() >= 7) {
            Serial.println("✅ FOUND!");
            return true;
        } else {
            Serial.println("❌");
        }
    }
    
    Serial.println("❌ No NPK sensor found on any address");
    return false;
}