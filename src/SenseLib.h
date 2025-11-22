// SenseLib.h

#include <Wire.h>
#include <Adafruit_Sensor.h>
#include <Adafruit_BME280.h>
#include <Arduino.h>
#include <HardwareSerial.h>

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <Wire.h>
#include <Adafruit_Sensor.h>
#include <Adafruit_BME280.h>
#include "time.h"

#define SEALEVELPRESSURE_HPA (1013.25f)

#define ENABLE_USER_AUTH
#define ENABLE_DATABASE

// ——————————————————————————————
// Network & Firebase credentials
// ——————————————————————————————
#define WIFI_SSID     "Anees"
#define WIFI_PASSWORD "9619343695"

#define WEB_API_KEY "AIzaSyAdeSjEppVRt4b0Zh_TUjWC6-3in-N41VI"
#define DATABASE_URL "https://codebot-521af-default-rtdb.asia-southeast1.firebasedatabase.app/"
#define USER_EMAIL    "anisameen123@gmail.com"
#define USER_PASS     "1234567890"

// Gas Sensor Pins
#define GAS_AO_PIN 36
#define GAS_DO_PIN 34

// NPK Sensor Configuration (ZTS-3002-TR)
#define NPK_RX_PIN 16           // ESP32 RX2 -> RS485-TTL TX
#define NPK_TX_PIN 17           // ESP32 TX2 -> RS485-TTL RX
#define NPK_BAUD_RATE 4800      // From ZTS-3002 datasheet
#define NPK_SENSOR_ADDRESS 0x01 // Default sensor address
#define NPK_FUNCTION_CODE 0x03  // Read Holding Registers

// NPK Register Addresses (From ZTS-3002 Datasheet)
#define REG_MOISTURE     0x0000  // 40001 - Moisture content (×10)
#define REG_TEMPERATURE  0x0001  // 40002 - Temperature (×10)
#define REG_CONDUCTIVITY 0x0002  // 40003 - Conductivity
#define REG_PH           0x0003  // 40004 - pH value (×10)
#define REG_NITROGEN     0x0004  // 40005 - Nitrogen content
#define REG_PHOSPHORUS   0x0005  // 40006 - Phosphorus content
#define REG_POTASSIUM    0x0006  // 40007 - Potassium content

// Data structures
typedef struct {
    float temp;
    float pressure;
    float altitude;
    float humidity;
} SensorData;

typedef struct {
    float moisture;      // % (0-100%)
    float temperature;   // °C
    uint16_t conductivity; // μS/cm
    float ph;            // pH (3-9)
    uint16_t nitrogen;   // mg/kg
    uint16_t phosphorus; // mg/kg
    uint16_t potassium;  // mg/kg
    bool valid;
    unsigned long timestamp;
} NPKData;

typedef struct {
    SensorData environmental; // BME280 data
    NPKData soil;            // NPK sensor data
    int gasLevel;            // Gas sensor reading
    bool gasDetected;        // Gas threshold detection
    unsigned long timestamp;
} CompleteReading;

class SenseLib {
public:
    SenseLib();

    // Initialize Wi-Fi, BME280, and NPK sensor. Returns true on success.
    bool init();

    // Read raw values into the passed SensorData struct.
    void updateSensorValues(SensorData &sd);

    // Read NPK sensor values
    bool updateNPKValues(NPKData &npk);

    // Read all sensors (BME280 + NPK + Gas)
    bool updateAllSensors(CompleteReading &reading);

    // Push the passed SensorData as a JSON object to Firebase RTDB.
    void updateFireBase(const SensorData &sd);

    // Push complete reading (all sensors) to Firebase
    void updateFireBaseComplete(const CompleteReading &reading);

    // Print current SensorData over Serial.
    void printSensorValues(const SensorData &sd);

    // Print NPK sensor data
    void printNPKValues(const NPKData &npk);

    // Print all sensor data
    void printAllValues(const CompleteReading &reading);

    // Gas sensor functions
    int measureGas();
    bool checkGas();

    // NPK sensor utility functions
    bool testNPKConnection();
    bool scanForNPKSensor();

private:
    Adafruit_BME280 _bme;
    HardwareSerial _npkSerial;
    
    // Initialization functions
    bool initWifi();
    bool initSensors();
    bool initNPKSensor();
    
    // NPK sensor helper functions
    bool readNPKSensorData(NPKData &data);
    uint16_t readSingleNPKRegister(uint16_t registerAddress);
    void buildModbusRequest(uint8_t *request, uint8_t address, uint8_t function, 
                           uint16_t startReg, uint16_t numRegs);
    uint16_t calculateCRC16(uint8_t *data, uint16_t length);
    
    unsigned long getTime();
    time_t _now;
};