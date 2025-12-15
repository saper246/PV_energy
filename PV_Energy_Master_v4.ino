#define SD_LIBRARY_USE_ESP32

#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <SPI.h>
#include <SD.h>
#include <time.h>
#include <ESP_Mail_Client.h>
#include <ThingSpeak.h>
#include <PubSubClient.h>
#include <ESPAsyncWebServer.h>
#include <ArduinoOTA.h>
#include <esp_task_wdt.h>
#include <Preferences.h>
#include <map>
#include <vector>
#include <algorithm>

String generateMorningReport();
String generateAfternoonReport();
String generateEveningReport();
String generateManualReport();
void loadBaselineFromSD();
void rotateLogs();
void diagnosticSD();

enum ReportType {
  REPORT_TYPE_STARTUP = 0,
  REPORT_TYPE_MORNING = 1,
  REPORT_TYPE_AFTERNOON = 2,
  REPORT_TYPE_EVENING = 3,
  REPORT_TYPE_MANUAL = 4
};

struct MLModel {
  bool trained;
  float confidence;
  float bias;
  uint16_t samples;
};

// ===== DEFINICJE GODZIN RAPORTÓW =====
#define MORNING_REPORT_HOUR     5    // 05:00
#define AFTERNOON_REPORT_HOUR   15   // 15:00
#define EVENING_REPORT_HOUR     20   // 20:00

// ===== 1. CONFIG (bez struktur) =====
#include "config.h"


// Forward declaration
char* getTimestamp();
String generateStartupReport();

// === 2. WATCHDOG ===
#define WDT_TIMEOUT 180

// === 3. STRUKTURY DANYCH ===
struct Credentials {
  String wifiSSID;
  String wifiPass;
  String gmailUser;
  String gmailPass;
  String weatherAPI;
  String mqttUser;
  String mqttPass;
  String mqttServer;
  String tsAPIKey;
  unsigned long tsChannel;
};

struct SolarData {
  float temp;
  uint8_t clouds;
  uint8_t humidity;
  uint16_t pressure;
  float windSpeed;
  uint16_t windDeg;
  float feelsLike;
  float dewPoint;
  float uvi;
  uint16_t visibility;
  time_t sunrise;
  time_t sunset;
  uint16_t dayMinutes;
  float radiation;
  float sunAngle;
  float airQuality;
};

struct PVData {
  uint8_t currentScore;
  uint8_t forecastScore;
  uint8_t goodHours;
  bool isOptimal;
  float realEfficiency;
  float degradation;
  bool needsCleaning;
};

struct InverterData {
  String manufacturer;
  String model;
  String serialNumber;
  String version;
  
  float acPower;
  float acVoltageA, acVoltageB, acVoltageC;
  float acCurrentA, acCurrentB, acCurrentC;
  float frequency;
  float powerFactor;
  
  float dcPower;
  float dcVoltage;
  float dcCurrent;
  
  float temperature;
  uint32_t totalEnergy;
  uint32_t dailyEnergy;
  uint16_t status;
  
  float efficiency;
  float performanceRatio;
  
  time_t lastRead;
  bool isValid;
  uint8_t errorCount;
};

struct BatteryData {
  float soc;
  float voltage;
  float current;
  float power;
  float temperature;
  uint32_t cycles;
  bool connected;
  String mode;
  float capacity;
  float health;
};

struct EVChargerData {
  bool carConnected;
  float soc;
  float chargePower;
  float maxPower;
  float targetSoc;
  time_t departureTime;
  String mode;
  float totalCharged;
};

struct DailyStats {
  float yesterdayProduction;
  float yesterdayEarned;
  float yesterdayMaxPower;
  uint16_t yesterdaySunMinutes;
  
  float minTemp;
  float maxTemp;
  uint16_t sunMinutes;
  uint8_t avgPVScore;
  uint16_t samples;
  
  float peakPowerToday;
  float totalProductionToday;
  float avgEfficiency;
  
  float earnedToday;
  float savedCO2;
  
  float gridImport;
  float gridExport;
  float selfConsumption;
  float batteryChargedToday;
  float batteryDischargedToday;
  float evChargedToday;
};

struct ForecastDay {
  float tempMin, tempMax;
  uint8_t clouds;
  uint8_t humidity;
  uint16_t pressure;
  uint8_t rain;
  float rainMm;
  float windSpeed;
  float uvi;
  time_t sunrise, sunset;
  String description;
  String icon;
};

struct ProductionForecast {
  float next3h;
  float next6h;
  float next12h;
  float today;
  float tomorrow;
  uint8_t score3h;
  uint8_t score6h;
  uint8_t scoreToday;
  time_t bestWindowStart;
  uint8_t bestWindowScore;
  
  float mlPrediction3h;
  float mlPredictionToday;
  float confidence;
};

struct SmartControl {
  bool heatingEnabled;
  uint16_t heatingPower;
  uint8_t heatingPriority;
  uint16_t exportLimit;
  String recommendation;
  uint8_t schedule[24];
  
  bool autoMode;
  float targetTemp;
  float currentTemp;
  String operationMode;
};

struct SystemStatus {
  bool wifiConnected;
  int8_t wifiRSSI;
  bool mqttConnected;
  bool sdCardOK;
  uint32_t freeHeap;
  uint32_t uptime;
  uint8_t cpuTemp;
  float cpuUsage;
  uint8_t errorCount;
  time_t lastReboot;
  String lastError;
};

struct AlertFlags {
  bool inverterOffline;
  bool lowProduction;
  bool overTemperature;
  bool batteryLow;
  bool panelDirty;
  uint8_t errorCount;
  time_t lastAlert;
};

struct EnergyPrice {
  float priceKWh;
  uint8_t hour;
  String zone;
};

struct ErrorLog {
  time_t timestamp;
  String message;
  uint8_t severity;
};

// ═══════════════════════════════════════════════════════════════════
// STRUKTURA DANYCH DZIENNYCH NA SD
// ═══════════════════════════════════════════════════════════════════
struct TodayData {
  String date;
  uint32_t baselineWh;      // total_energy o północy
  uint32_t currentWh;       // aktualne total_energy
  float productionKwh;      // obliczona produkcja
  float peakPowerW;         // max moc AC
  float peakDcVoltage;      // max napięcie DC
  float maxTemp;            // max temperatura
  float minTemp;            // min temperatura
  uint16_t sunMinutes;      // minuty słońca
  uint32_t avgPvScoreSum;   // suma PV score (do średniej)
  uint16_t samples;         // ilość próbek
  float earnedPln;          // zarobione
  String lastUpdate;        // timestamp
  
  // Dodatkowe dane do śledzenia
  float maxAcVoltageA;
  float maxAcVoltageB;
  float maxAcVoltageC;
  float maxInverterTemp;
  
  TodayData() {
    date = "";
    baselineWh = 0;
    currentWh = 0;
    productionKwh = 0;
    peakPowerW = 0;
    peakDcVoltage = 0;
    maxTemp = -999;
    minTemp = 999;
    sunMinutes = 0;
    avgPvScoreSum = 0;
    samples = 0;
    earnedPln = 0;
    lastUpdate = "";
    maxAcVoltageA = 0;
    maxAcVoltageB = 0;
    maxAcVoltageC = 0;
    maxInverterTemp = 0;
  }
};

TodayData todaySD;  // Globalna zmienna


// === 4. ZMIENNE GLOBALNE ===
Credentials cred;
SolarData solar;
PVData pv;
InverterData inverter;
BatteryData battery;
EVChargerData evCharger;
DailyStats daily;
ForecastDay todayForecast, tomorrowForecast, dayAfterForecast;
ProductionForecast forecast;
SmartControl control;
SystemStatus sysStatus;
AlertFlags alerts;
EnergyPrice energyPrices[24];
ErrorLog errorRing[100];
uint8_t errorIdx = 0;
MLModel mlModel;
bool morningReportSent = false;
bool afternoonReportSent = false;
bool eveningReportSent = false;
int lastReportDay = -1;

bool sdOk = false;
bool startupEmailSent = false;
uint32_t energyAtDayStart = 0;

unsigned long lastWeatherUpdate = 0;
unsigned long lastInverterRead = 0;
unsigned long lastThingSpeakUpdate = 0;
unsigned long lastMqttUpdate = 0;
unsigned long lastBackup = 0;
unsigned long lastMLTrain = 0;

time_t lastMorningReportTime = 0;
time_t lastAfternoonReportTime = 0;
time_t lastEveningReportTime = 0;

Preferences preferences;

// === 5. KLIENCI ===
WiFiClient wifiClient;
WiFiClient modbusClient;
WiFiClientSecure secureClient;
HTTPClient http;
PubSubClient mqttClient(wifiClient);
AsyncWebServer server(80);
AsyncWebSocket ws("/ws");

SMTPSession smtp;
Session_Config mailConfig;
SMTP_Message mailMessage;

char MQTT_CLIENT_ID_BUF[24];


// === 6. BUFORY ===
char* mailBuffer = nullptr;
DynamicJsonDocument* weatherDoc = nullptr;
DynamicJsonDocument* forecastDoc = nullptr;

// ===================================================================
// FUNKCJE TODAY.CSV - MUSZĄ BYĆ PO DEKLARACJI ZMIENNYCH GLOBALNYCH!
// ===================================================================

bool loadTodayFromSD() {
  if (!sdOk) {
    Serial.println("⚠️ loadTodayFromSD: SD not available");
    return false;
  }
  
  if (!SD.exists("/data/today.csv")) {
    Serial.println("ℹ️ today.csv not found - will create on first save");
    return false;
  }
  
  File f = SD.open("/data/today.csv", FILE_READ);
  if (!f) {
    Serial.println("❌ Cannot open today.csv");
    return false;
  }
  
  // Pomiń nagłówek
  if (f.available()) {
    f.readStringUntil('\n');
  }
  
  // Wczytaj linię danych
  if (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    f.close();
    
    if (line.length() < 20) {
      Serial.println("⚠️ today.csv empty or corrupted");
      return false;
    }
    
    // Parsuj CSV
    int idx[15];
    idx[0] = line.indexOf(',');
    for (int i = 1; i < 15; i++) {
      idx[i] = line.indexOf(',', idx[i-1] + 1);
      if (idx[i] == -1) idx[i] = line.length();
    }
    
    todaySD.date = line.substring(0, idx[0]);
    todaySD.baselineWh = line.substring(idx[0]+1, idx[1]).toInt();
    todaySD.currentWh = line.substring(idx[1]+1, idx[2]).toInt();
    todaySD.productionKwh = line.substring(idx[2]+1, idx[3]).toFloat();
    todaySD.peakPowerW = line.substring(idx[3]+1, idx[4]).toFloat();
    todaySD.peakDcVoltage = line.substring(idx[4]+1, idx[5]).toFloat();
    todaySD.maxTemp = line.substring(idx[5]+1, idx[6]).toFloat();
    todaySD.minTemp = line.substring(idx[6]+1, idx[7]).toFloat();
    todaySD.sunMinutes = line.substring(idx[7]+1, idx[8]).toInt();
    todaySD.avgPvScoreSum = line.substring(idx[8]+1, idx[9]).toInt();
    todaySD.samples = line.substring(idx[9]+1, idx[10]).toInt();
    todaySD.earnedPln = line.substring(idx[10]+1, idx[11]).toFloat();
    todaySD.lastUpdate = line.substring(idx[11]+1, idx[12]);
    todaySD.maxAcVoltageA = line.substring(idx[12]+1, idx[13]).toFloat();
    todaySD.maxAcVoltageB = line.substring(idx[13]+1, idx[14]).toFloat();
    todaySD.maxAcVoltageC = line.substring(idx[14]+1).toFloat();
    
    Serial.printf("📂 Loaded today.csv: %s, %.3f kWh, peak %.0f W\n",
                  todaySD.date.c_str(), todaySD.productionKwh, todaySD.peakPowerW);
    
    // ✅ WALIDACJA
if (todaySD.productionKwh < 0 || todaySD.productionKwh > 100) {
    Serial.printf("❌ Invalid production: %.3f kWh - resetting!\n", todaySD.productionKwh);
    todaySD = TodayData();
    return false;
}

if (todaySD.baselineWh > 1000000000) {
    Serial.println("❌ Corrupted baseline - resetting!");
    todaySD = TodayData();
    return false;
}
    return true;
  }
  
  f.close();
  return false;
}

bool saveTodayToSD() {
  if (!sdOk) {
    Serial.println("⚠️ saveTodayToSD: SD not available");
    return false;
  }
  
  // Usuń stary plik i utwórz nowy (nadpisanie)
  if (SD.exists("/data/today.csv")) {
    SD.remove("/data/today.csv");
  }
  
  File f = SD.open("/data/today.csv", FILE_WRITE);
  if (!f) {
    Serial.println("❌ Cannot create today.csv");
    return false;
  }
  
  // Nagłówek
  f.println("date,baseline_wh,current_wh,production_kwh,peak_power_w,peak_dc_voltage,max_temp,min_temp,sun_minutes,avg_pv_sum,samples,earned_pln,last_update,max_vac_a,max_vac_b,max_vac_c");
  
  // Dane
  f.printf("%s,%u,%u,%.3f,%.1f,%.1f,%.1f,%.1f,%u,%u,%u,%.2f,%s,%.1f,%.1f,%.1f\n",
    todaySD.date.c_str(),
    todaySD.baselineWh,
    todaySD.currentWh,
    todaySD.productionKwh,
    todaySD.peakPowerW,
    todaySD.peakDcVoltage,
    todaySD.maxTemp,
    todaySD.minTemp,
    todaySD.sunMinutes,
    todaySD.avgPvScoreSum,
    todaySD.samples,
    todaySD.earnedPln,
    todaySD.lastUpdate.c_str(),
    todaySD.maxAcVoltageA,
    todaySD.maxAcVoltageB,
    todaySD.maxAcVoltageC
  );
  
  f.flush();
  f.close();
  
  return true;
}

bool archiveTodayToDaily() {
  if (!sdOk) return false;
  
  // Sprawdź czy mamy dane do archiwizacji
  if (todaySD.productionKwh < 0.01) {
    Serial.println("⏭️ archiveTodayToDaily: No production to archive");
    return false;
  }
  
  // Walidacja
  if (todaySD.productionKwh > 100.0) {
    Serial.printf("❌ archiveTodayToDaily: Invalid production %.3f kWh!\n", todaySD.productionKwh);
    return false;
  }
  
  // Sprawdź czy wpis dla tej daty już istnieje
  if (SD.exists("/data/daily.csv")) {
    File check = SD.open("/data/daily.csv", FILE_READ);
    if (check) {
      while (check.available()) {
        String line = check.readStringUntil('\n');
        if (line.startsWith(todaySD.date)) {
          check.close();
          Serial.printf("⏭️ Entry for %s already exists in daily.csv\n", todaySD.date.c_str());
          return false;
        }
      }
      check.close();
    }
  }
  
  // Oblicz średni PV score
  uint8_t avgPvScore = 0;
  if (todaySD.samples > 0) {
    avgPvScore = todaySD.avgPvScoreSum / todaySD.samples;
  }
  
  // Dodaj do daily.csv
  File f = SD.open("/data/daily.csv", FILE_APPEND);
  if (!f) {
    Serial.println("❌ Cannot open daily.csv for append");
    return false;
  }
  
  // Format: Date,Production_kWh,Peak_W,Sun_min,AvgPV_%,MinTemp_C,MaxTemp_C,Efficiency_%,Earned_PLN,CO2_kg
  float co2 = todaySD.productionKwh * CO2_PER_KWH;
  float efficiency = 0;
  if (todaySD.samples > 0 && todaySD.peakPowerW > 100) {
    efficiency = (todaySD.productionKwh * 1000.0) / (todaySD.peakPowerW * todaySD.samples * 0.5) * 100.0;
    efficiency = constrain(efficiency, 0, 100);
  }
  
  f.printf("%s,%.3f,%.0f,%u,%u,%.1f,%.1f,%.1f,%.2f,%.2f\n",
    todaySD.date.c_str(),
    todaySD.productionKwh,
    todaySD.peakPowerW,
    todaySD.sunMinutes,
    avgPvScore,
    todaySD.minTemp,
    todaySD.maxTemp,
    efficiency,
    todaySD.earnedPln,
    co2
  );
  
  f.flush();
  f.close();
  
  Serial.printf("✅ Archived to daily.csv: %s = %.3f kWh\n", 
                todaySD.date.c_str(), todaySD.productionKwh);
  
  return true;
}

void startNewDay(const char* newDate, uint32_t newBaseline) {
  Serial.printf("\n🌅 Starting new day: %s\n", newDate);
  
  // Wyczyść strukturę
  todaySD = TodayData();
  
  // Ustaw nowe wartości
  todaySD.date = String(newDate);
  todaySD.baselineWh = newBaseline;
  todaySD.currentWh = newBaseline;
  todaySD.productionKwh = 0;
  todaySD.minTemp = 999;
  todaySD.maxTemp = -999;
  
  // Pobierz timestamp
  todaySD.lastUpdate = String(getTimestamp());
  
  // Zapisz na SD
  saveTodayToSD();
  
  // Synchronizuj z RAM (dla kompatybilności)
  daily.totalProductionToday = 0;
  daily.peakPowerToday = 0;
  daily.sunMinutes = 0;
  daily.avgPVScore = 0;
  daily.samples = 0;
  daily.minTemp = 999;
  daily.maxTemp = -999;
  daily.earnedToday = 0;
  daily.savedCO2 = 0;
  energyAtDayStart = newBaseline;
  
  Serial.printf("   ✅ New day initialized with baseline: %u Wh (%.3f kWh)\n",
                newBaseline, newBaseline / 1000.0);
}

//void updateTodayProduction();  // Forward declaration

// === 7. DEKLARACJE FUNKCJI (FORWARD DECLARATIONS) ===
// ═══════════════════════════════════════════════════════════════════
// TE DEKLARACJE MUSZĄ BYĆ PRZED WSZYSTKIMI FUNKCJAMI!
// ═══════════════════════════════════════════════════════════════════

// --- Logging & Utilities ---
void logError(const char* msg, uint8_t severity);
void logMessage(const char* msg);
char* getTimestamp();
char* getDateStamp();
String formatTime(time_t t);
String getInverterStatusString(uint16_t status);
bool isDaytime();
void cleanupMemory();

// --- Network & Communication ---
void setupWiFi();
void setupMQTT();
void connectMQTT();
void mqttCallback(char* topic, byte* payload, unsigned int length);
void handleMQTTCommand(String cmd);
void handleMQTTControl(String topic, String value);
void publishDiscovery();
void sendToThingSpeak();
void sendToHA();

// --- Weather ---
void updateWeatherData();
void updateCurrentWeather();
void updateWeatherForecast();
void parseForecastData();
void calculateSolarMetrics();
void calculatePVPotential();
void calculateProductionForecast();
void updateSmartControl();

// --- Inverter Modbus ---
bool readInverterData();
bool readModbusRegisters(uint16_t startAddr, uint16_t numRegs, uint16_t* buffer);
void parseInverterData(uint16_t* regs);
String extractString(uint16_t* registers, int numRegs);
float applyScaleFactor(int16_t value, int16_t scaleFactor);
uint16_t calculateModbusCRC(uint8_t* data, uint16_t length);

// --- Daily Stats & Data ---
void resetDailyStats();
void updateDailyStats();
void saveYesterdayData();
void loadYesterdayData();
void saveDailySummary();
void saveMonthlyAggregate(int year, int month, float dailyProduction);
void saveAllData();

// --- Baseline & Backup ---
void saveBaselineToSD();
void loadBaselineFromSD();
void createBackup();
void restoreFromBackup();

// --- Reports ---
bool generateAndSendReport(ReportType type);
bool sendEmailReport(const char* subject, const char* body);
String generateStartupReport();
String generateMorningReport();
String generateAfternoonReport();
String generateEveningReport();
String generateManualReport();
String analyzeHistoricalData();

// --- Control & Settings ---
void saveControlSettings();
void loadControlSettings();
void setBatteryMode(String mode);
void setEVMode(String mode);
void updateBatteryControl();
void updateEVCharging();
void initBattery();
bool readBatteryData();

// --- ML & Forecast ---
void initMLModel();
void saveMLModel();
void collectTrainingData();
float predictProductionML(float radiation, uint8_t clouds, float temp, uint8_t hours);

// --- Alerts ---
void sendAlert(const char* msg, uint8_t severity);

// --- Web & WebSocket ---
void setupWebServer();
void notifyClients();
void handleWebSocketMessage(String message);

// --- System ---
void updateSystemStatus();
void checkDailyTasks();
void handleSerialCommands();
void processSerialCommand(String cmd, String originalCmd);

// --- SD Card ---
void setupSD();
void rotateLogs();
void diagnosticSD();
void showDailyCSV();
void showErrorLog();
void showYesterdayCSV();
void listAllFiles();
void listDirectory(fs::FS &fs, const char *dirname, uint8_t levels);

// --- Deep Sleep ---
void checkAndEnterDeepSleep();
bool shouldSkipSleep();
void prepareForSleep();
void handleWakeup();

// ═══════════════════════════════════════════════════════════════════
// SMTP Callback - resetuje watchdog podczas wysyłania emaila
// ═══════════════════════════════════════════════════════════════════
void smtpCallback(SMTP_Status status) {
  // ✅ Reset watchdog przy KAŻDYM uupdacie statusu!
  esp_task_wdt_reset();
  
  // Pokaż postęp
  Serial.print(".");
}

// === 8. TERAZ DOPIERO INCLUDY INNYCH PLIKÓW .h ===
#include "data_analysis.h"
#include "webserver.h"
#include "battery_control.h"
#include "alerts.h"
#include "ml_forecast.h"

// === FUNKCJE POMOCNICZE (implementacja) ===
void logError(const char* msg, uint8_t severity) {
  errorRing[errorIdx] = {time(nullptr), String(msg), severity};
  errorIdx = (errorIdx + 1) % 100;

  Serial.printf("[%s] ERROR[%d]: %s\n", getTimestamp(), severity, msg);

  // Zapisz do SD (to działa bez WiFi)
  if (sdOk) {
    File f = SD.open("/logs/errors.log", FILE_APPEND);
    if (f) {
      f.printf("%s,%d,%s\n", getTimestamp(), severity, msg);
      f.flush();
      f.close();
    }
  }

  // ✅ Wysyłaj alert TYLKO gdy WiFi działa i severity >= 3
  if (severity >= 3 && sysStatus.wifiConnected) {
    sendAlert(msg, severity);
  }

  sysStatus.errorCount++;
  sysStatus.lastError = String(msg);
}

char* getTimestamp() {
  static char buffer[20];
  time_t now = time(nullptr);
  strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", localtime(&now));
  return buffer;
}

char* getDateStamp() {
  static char buffer[11];
  time_t now = time(nullptr);
  strftime(buffer, sizeof(buffer), "%Y-%m-%d", localtime(&now));
  return buffer;
}

String formatTime(time_t t) {
  struct tm* tm = localtime(&t);
  char buffer[6];
  snprintf(buffer, sizeof(buffer), "%02d:%02d", tm->tm_hour, tm->tm_min);
  return String(buffer);
}

void logMessage(const char* msg) {
  Serial.printf("[%s] %s\n", getTimestamp(), msg);
  
  if (sdOk) {
    File f = SD.open("/logs/system.log", FILE_APPEND);
    if (f) {
      f.printf("%s,%s\n", getTimestamp(), msg);
      f.flush(); 
      f.close();
    } else {
      Serial.println("⚠️ Cannot open system.log!");
    }
  }
}


// === MODBUS CRC ===
uint16_t calculateModbusCRC(uint8_t* data, uint16_t length) {
  uint16_t crc = 0xFFFF;
  for (uint16_t i = 0; i < length; i++) {
    crc ^= data[i];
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

// === LOAD CREDENTIALS FROM SD ===
bool loadCredentials() {
  if (!SD.exists("/credentials.json")) {
    logError("credentials.json not found!", 4);
    return false;
  }
  
  File f = SD.open("/credentials.json", FILE_READ);
  if (!f) {
    logError("Cannot open credentials.json", 4);
    return false;
  }
  
  StaticJsonDocument<1024> doc;
  DeserializationError err = deserializeJson(doc, f);
  f.close();
  
  if (err) {
    logError("Invalid JSON in credentials.json", 4);
    return false;
  }
  
  cred.wifiSSID = doc["wifi"]["ssid"].as<String>();
  cred.wifiPass = doc["wifi"]["password"].as<String>();
  cred.gmailUser = doc["email"]["user"].as<String>();
  cred.gmailPass = doc["email"]["password"].as<String>();
  cred.weatherAPI = doc["weather"]["api_key"].as<String>();
  cred.mqttServer = doc["mqtt"]["server"].as<String>();
  cred.mqttUser = doc["mqtt"]["user"].as<String>();
  cred.mqttPass = doc["mqtt"]["password"].as<String>();
  cred.tsAPIKey = doc["thingspeak"]["api_key"].as<String>();
  cred.tsChannel = doc["thingspeak"]["channel"];
  
  logMessage("Credentials loaded from SD");
  return true;
}

// === SETUP FUNCTIONS ===
void setupWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);  // ✅ DODAJ - automatyczne reconnect
  WiFi.begin(cred.wifiSSID.c_str(), cred.wifiPass.c_str());
  
  uint8_t attempts = 0;
  Serial.print("Connecting to WiFi");
  
  while (WiFi.status() != WL_CONNECTED && attempts < 30) {
    delay(500);
    Serial.print(".");
    attempts++;
    esp_task_wdt_reset();
  }
  
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("\n⚠️  WiFi connection failed - will retry in background");
    Serial.println("   System will continue with limited functionality");
    
    sysStatus.wifiConnected = false;
    sysStatus.wifiRSSI = 0;
    
  return;
  }
  
  sysStatus.wifiConnected = true;
  sysStatus.wifiRSSI = WiFi.RSSI();
  
  Serial.printf("\n✅ WiFi connected! IP: %s\n", WiFi.localIP().toString().c_str());
  Serial.printf("Signal: %d dBm\n", sysStatus.wifiRSSI);
  logMessage("WiFi connected");
}

void setupSD() {
  SPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);

  if (!SD.begin(SD_CS)) {
    logError("SD Card initialization failed!", 3);
    sdOk = false;
    return;
  }

  sdOk = true;
  sysStatus.sdCardOK = true;

  uint64_t cardSize = SD.cardSize() / (1024 * 1024);
  uint64_t usedSize = SD.usedBytes() / (1024 * 1024);
  Serial.printf("SD Card: %llu MB total, %llu MB used\n", cardSize, usedSize);

  // Utwórz strukturę katalogów
  const char* dirs[] = {"/data", "/logs", "/backups", "/config"};
  for (auto dir : dirs) {
    if (!SD.exists(dir)) {
      if (SD.mkdir(dir)) {
        Serial.printf("✅ Created directory: %s\n", dir);
      }
    } else {
      Serial.printf("📁 Directory exists: %s\n", dir);
    }
  }

  // Utwórz pliki CSV z nagłówkami TYLKO RAZ
  struct {
    const char* path;
    const char* header;
  } files[] = {
    {"/data/weather.csv", "timestamp,temp,clouds,humidity,pressure,wind_ms,radiation,pv_score,sun_angle"},
    {"/data/inverter.csv", "timestamp,ac_power,dc_power,dc_voltage,dc_current,efficiency,daily_kwh,temp,status"},
    {"/data/battery.csv", "timestamp,soc,voltage,current,power,mode,cycles,health"},
    {"/data/control.csv", "timestamp,heating_enabled,heating_power,export_limit,battery_mode,ev_power"},
    {"/data/daily.csv", "Date,Production_kWh,Peak_W,Sun_min,AvgPV_%,MinTemp_C,MaxTemp_C,Efficiency_%,Earned_PLN,CO2_kg"},
    {"/data/forecast.csv", "timestamp,score_3h,score_6h,prod_3h,prod_6h,prod_today,ml_pred_today"},
    {"/data/alerts.csv", "timestamp,type,severity,message"},
    {"/data/ev_charging.csv", "timestamp,soc,power,mode,total_charged"},
    {"/data/yesterday.csv", "date,production,earned,max_power,sun_minutes,efficiency"},
    {"/data/hourly.csv", "timestamp,total_production,peak_power,avg_pv_score"},
    {"/logs/system.log", "timestamp,message"},
    {"/logs/errors.log", "timestamp,severity,message"}
  };

  for (auto &fileInfo : files) {
    if (!SD.exists(fileInfo.path)) {
      File f = SD.open(fileInfo.path, FILE_WRITE);
      if (f) {
        f.println(fileInfo.header);
        f.close();
        Serial.printf("✅ Created file: %s\n", fileInfo.path);
      }
    } else {
      Serial.printf("📄 File exists: %s\n", fileInfo.path);
    }
  }

  Serial.println("✅ SD card initialized");
  logMessage("SD card initialized");
}

void setupTime() {
  configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", "pool.ntp.org", "time.nist.gov");
  
  time_t now = time(nullptr);
  uint8_t attempts = 0;
  Serial.print("Synchronizing time");
  
  while (now < 1700000000 && attempts < 15) {
    delay(500);
    Serial.print(".");
    now = time(nullptr);
    attempts++;
    esp_task_wdt_reset();
  }
  
  if (now < 1700000000) {
    // ═══════════════════════════════════════════════════════════════════
    // ✅✅✅ NIE RESTARTUJ! Kontynuuj bez zsynchronizowanego czasu
    // ═══════════════════════════════════════════════════════════════════
    Serial.println("\n⚠️  Time sync failed - continuing without sync");
    Serial.println("   System will retry when WiFi is available");
    logMessage("Time sync failed - continuing");
   
    return;
  }
  
  Serial.printf("\n✅ Time synchronized: %s\n", getTimestamp());
  logMessage("Time synchronized");
}
  
void setupMail() {
  mailConfig.server.host_name = "smtp.gmail.com";
  mailConfig.server.port = 465;
  mailConfig.login.email = cred.gmailUser.c_str();
  mailConfig.login.password = cred.gmailPass.c_str();
  mailConfig.time.ntp_server = "pool.ntp.org";
  mailConfig.time.gmt_offset = 3600;
  mailConfig.time.day_light_offset = 0;
  
  mailMessage.sender.name = "PV Energy Master";
  mailMessage.sender.email = cred.gmailUser.c_str();
  mailMessage.text.charSet = "utf-8";
  mailMessage.text.transfer_encoding = Content_Transfer_Encoding::enc_7bit;
  mailMessage.priority = esp_mail_smtp_priority::esp_mail_smtp_priority_normal;
  
  // ✅ POPRAWKA: Sprawdź czy już alokowany
  if (!mailBuffer) {
    mailBuffer = (char*)malloc(MAIL_BUFFER_SIZE);
    if (!mailBuffer) {
      logError("Cannot allocate mail buffer", 4);
      ESP.restart();
    }
    Serial.println("✅ Mail buffer allocated");
  }
  
  // ✅✅✅ DODAJ TO - callback resetuje watchdog podczas wysyłania!
  smtp.callback(smtpCallback);
  
  logMessage("Email configured");
}

void buildClientId() {
  uint32_t chip = (uint32_t)(ESP.getEfuseMac() & 0xFFFFFF);
  snprintf(MQTT_CLIENT_ID_BUF, sizeof(MQTT_CLIENT_ID_BUF), "PV-MASTER-%06X", chip);
}

void setupOTA() {
  ArduinoOTA.setHostname("pv-energy-master");
  ArduinoOTA.setPassword("PV2024Secure!");
  
  ArduinoOTA.onStart([]() {
    String type = (ArduinoOTA.getCommand() == U_FLASH) ? "sketch" : "filesystem";
    Serial.println("🔄 OTA Update: " + type);
    logMessage(("OTA Update started: " + type).c_str());
  });
  
  ArduinoOTA.onEnd([]() {
    Serial.println("\n✅ OTA Update complete!");
    logMessage("OTA Update completed");
  });
  
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    static uint8_t lastPercent = 0;
    uint8_t percent = (progress / (total / 100));
    if (percent != lastPercent && percent % 10 == 0) {
      Serial.printf("Progress: %u%%\n", percent);
      lastPercent = percent;
    }
    esp_task_wdt_reset();
  });
  
  ArduinoOTA.onError([](ota_error_t error) {
    Serial.printf("❌ OTA Error[%u]: ", error);
    if (error == OTA_AUTH_ERROR) Serial.println("Auth Failed");
    else if (error == OTA_BEGIN_ERROR) Serial.println("Begin Failed");
    else if (error == OTA_CONNECT_ERROR) Serial.println("Connect Failed");
    else if (error == OTA_RECEIVE_ERROR) Serial.println("Receive Failed");
    else if (error == OTA_END_ERROR) Serial.println("End Failed");
    logError("OTA Update failed", 3);
  });
  
  ArduinoOTA.begin();
  logMessage("OTA ready");
}

void setupMQTT() {
  Serial.println("🔄 Setting up MQTT...");
  
  // ✅ TIMEOUT 5 sekund zamiast 15
  mqttClient.setSocketTimeout(5);
  mqttClient.setKeepAlive(60);
  
  mqttClient.setServer(cred.mqttServer.c_str(), MQTT_PORT);
  mqttClient.setCallback(mqttCallback);
  
  // ✅ Pierwsza próba połączenia
  connectMQTT();
}

void connectMQTT() {
  if (mqttClient.connected()) return;
  
  // ✅ Sprawdź WiFi PRZED próbą
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("❌ WiFi not connected - skipping MQTT");
    sysStatus.mqttConnected = false;
    return;
  }
  
  esp_task_wdt_reset();
  
  const char* AVAIL = "pv_master/status/availability";
  static uint8_t attempts = 0;
  
  // ✅ MAX 2 próby (z timeoutem 5s każda = max 10s łącznie)
  if (attempts >= 2) {
    static unsigned long lastRetry = 0;
    // Reset licznika co 5 minut
    if (millis() - lastRetry > 300000) {
      attempts = 0;
      lastRetry = millis();
    } else {
      return;  // Nie próbuj za często
    }
  }
  
  Serial.print("Connecting to MQTT... ");
  esp_task_wdt_reset();
  
  // ✅ connect() ma już timeout 5s (ustawiony w setup)
  if (mqttClient.connect(MQTT_CLIENT_ID_BUF, cred.mqttUser.c_str(), 
                        cred.mqttPass.c_str(), AVAIL, 1, true, "offline")) {
    Serial.println("✅");
    mqttClient.publish(AVAIL, "online", true);
    
    // Subscribe to topics
    mqttClient.subscribe("pv_master/commands");
    mqttClient.subscribe("pv_master/control/#");
    
    publishDiscovery();
    sysStatus.mqttConnected = true;
    logMessage("MQTT connected");
    attempts = 0;  // Reset na sukces
  } else {
    int rc = mqttClient.state();
    Serial.printf("❌ (rc=%d)\n", rc);
    
    // ✅ Wyjaśnij błąd
    switch (rc) {
      case -4: Serial.println("   → Connection timeout"); break;
      case -3: Serial.println("   → Connection lost"); break;
      case -2: Serial.println("   → Connection failed (network)"); break;
      case -1: Serial.println("   → Disconnected"); break;
      case 1:  Serial.println("   → Bad protocol"); break;
      case 2:  Serial.println("   → Bad client ID"); break;
      case 3:  Serial.println("   → Unavailable"); break;
      case 4:  Serial.println("   → Bad credentials"); break;
      case 5:  Serial.println("   → Unauthorized"); break;
    }
    
    attempts++;
    sysStatus.mqttConnected = false;
    
    // ✅ Loguj tylko po 2 nieudanych próbach
    if (attempts >= 2) {
      char err[64];
      snprintf(err, sizeof(err), "MQTT connection failed (rc=%d)", rc);
      logError(err, 2);
    }
  }
  
  esp_task_wdt_reset();
}

void mqttCallback(char* topic, byte* payload, unsigned int length) {
  payload[length] = '\0';
  String message = String((char*)payload);
  String topicStr = String(topic);
  
  Serial.printf("📨 MQTT: %s = %s\n", topic, message.c_str());
  
  if (topicStr == "pv_master/commands") {
    handleMQTTCommand(message);
  } else if (topicStr.startsWith("pv_master/control/")) {
    handleMQTTControl(topicStr, message);
  }
}

void handleMQTTCommand(String cmd) {
  if (cmd == "update_weather") {
    updateWeatherData();
  } else if (cmd == "read_inverter") {
    readInverterData();
  } else if (cmd == "send_report") {
    generateAndSendReport(REPORT_TYPE_MANUAL);
  } else if (cmd == "reset_daily") {
    resetDailyStats();
  } else if (cmd == "backup") {
    createBackup();
  } else if (cmd == "restart") {
    logMessage("Remote restart requested");
    delay(1000);
    ESP.restart();
  }
}

void handleMQTTControl(String topic, String value) {
  if (topic.endsWith("/heating")) {
    control.heatingEnabled = (value == "ON" || value == "1");
    saveControlSettings();
  } else if (topic.endsWith("/export_limit")) {
    control.exportLimit = value.toInt();
    saveControlSettings();
  } else if (topic.endsWith("/auto_mode")) {
    control.autoMode = (value == "ON" || value == "1");
    saveControlSettings();
  } else if (topic.endsWith("/battery_mode")) {
    setBatteryMode(value);
  } else if (topic.endsWith("/ev_mode")) {
    setEVMode(value);
  }
}

void publishDiscovery() {
  // Home Assistant MQTT Discovery
  const char* sensors[] = {
    "temperature", "clouds", "radiation", "pv_score",
    "ac_power", "dc_power", "efficiency", "daily_production",
    "battery_soc", "battery_power", "ev_soc", "ev_power"
  };
  
  for (auto sensor : sensors) {
    StaticJsonDocument<512> doc;
    char topic[128];
    snprintf(topic, sizeof(topic), "homeassistant/sensor/pv_master_%s/config", sensor);
    
    doc["name"] = "PV " + String(sensor);
    doc["state_topic"] = "pv_master/status";
    doc["unique_id"] = "pv_master_" + String(sensor);
    doc["device"]["identifiers"] = MQTT_CLIENT_ID_BUF;
    doc["device"]["name"] = "PV Energy Master";
    doc["device"]["model"] = "v4.0";
    doc["device"]["manufacturer"] = "Custom";
    
    char buffer[512];
    serializeJson(doc, buffer);
    mqttClient.publish(topic, buffer, true);
    delay(50);
  }
}

// === WEATHER FUNCTIONS ===
void updateWeatherData() {
  
  cleanupMemory();

  if (WiFi.status() != WL_CONNECTED) {
    logError("WiFi disconnected - cannot update weather", 2);
    return;
  }
  
  Serial.println("🌤️  updateWeatherData() START");
  esp_task_wdt_reset();
  
  updateCurrentWeather();
  esp_task_wdt_reset();
  
  delay(100);
  esp_task_wdt_reset();
  
  updateWeatherForecast();
  esp_task_wdt_reset();
  
  delay(100);
  esp_task_wdt_reset();
  
  calculateSolarMetrics();
  esp_task_wdt_reset();
  
  calculatePVPotential();
  esp_task_wdt_reset();
  
  calculateProductionForecast();
  esp_task_wdt_reset();
  
  updateSmartControl();
  esp_task_wdt_reset();
  
  cleanupMemory();
  esp_task_wdt_reset();
  
  logMessage("Weather data updated");
  Serial.println("🌤️  updateWeatherData() END\n");
}

void updateCurrentWeather() {
  Serial.println("  ├─ Fetching current weather...");
  
  secureClient.setInsecure();
  
  char url[256];
  snprintf(url, sizeof(url),
           "https://api.openweathermap.org/data/2.5/weather?"
           "lat=%s&lon=%s&units=metric&appid=%s",
           LAT, LON, cred.weatherAPI.c_str());
  
  if (!http.begin(secureClient, url)) {
    logError("HTTP begin failed (current weather)", 2);
    Serial.println("  ├─ ❌ HTTP begin failed");
    return;
  }
  
  esp_task_wdt_reset();
  
  http.setTimeout(10000);
  int httpCode = http.GET();
  
  esp_task_wdt_reset();
  
  if (httpCode == HTTP_CODE_OK) {
    String payload = http.getString();
    
    esp_task_wdt_reset();
    
    StaticJsonDocument<1024> doc;
    DeserializationError err = deserializeJson(doc, payload);
    
    esp_task_wdt_reset();
    
    if (!err) {
      solar.temp = doc["main"]["temp"] | 0.0f;
      solar.feelsLike = doc["main"]["feels_like"] | 0.0f;
      solar.humidity = doc["main"]["humidity"] | 0;
      solar.pressure = doc["main"]["pressure"] | 0;
      solar.clouds = doc["clouds"]["all"] | 0;
      solar.windSpeed = doc["wind"]["speed"] | 0.0f;
      solar.windDeg = doc["wind"]["deg"] | 0;
      solar.visibility = doc["visibility"] | 10000;
      solar.sunrise = doc["sys"]["sunrise"] | 0;
      solar.sunset = doc["sys"]["sunset"] | 0;
      solar.dayMinutes = (solar.sunset - solar.sunrise) / 60;
      
      esp_task_wdt_reset();
      
      Serial.printf("  ├─ ✅ Weather: %.1f°C, %u%% clouds\n", 
                    solar.temp, solar.clouds);
    } else {
      logError("Weather JSON parse error", 2);
      Serial.println("  ├─ ❌ JSON parse error");
    }
  } else {
    char err[64];
    snprintf(err, sizeof(err), "Weather API error: %d", httpCode);
    logError(err, 2);
    Serial.printf("  ├─ ❌ HTTP error: %d\n", httpCode);
  }
  
  http.end();
  esp_task_wdt_reset();
}

void updateWeatherForecast() {
  Serial.println("  ├─ Fetching weather forecast...");
  
  secureClient.setInsecure();
  
  char url[256];
  snprintf(url, sizeof(url),
           "https://api.openweathermap.org/data/2.5/forecast?"
           "lat=%s&lon=%s&units=metric&cnt=40&appid=%s",
           LAT, LON, cred.weatherAPI.c_str());
  
  if (!http.begin(secureClient, url)) {
    logError("HTTP begin failed (forecast)", 2);
    Serial.println("  ├─ ❌ HTTP begin failed");
    return;
  }
  
  esp_task_wdt_reset();
  
  http.setTimeout(15000);
  int httpCode = http.GET();
  
  esp_task_wdt_reset();
  
  if (httpCode == HTTP_CODE_OK) {
    if (!forecastDoc) {
      forecastDoc = new DynamicJsonDocument(JSON_BUFFER_SIZE);
    }
    forecastDoc->clear();
    
    DeserializationError err = deserializeJson(*forecastDoc, http.getStream());
    
    esp_task_wdt_reset();
    
    if (!err) {
      parseForecastData();
      esp_task_wdt_reset();
      Serial.println("  ├─ ✅ Forecast parsed");
    } else {
      logError("Forecast JSON parse error", 2);
      Serial.println("  ├─ ❌ JSON parse error");
    }
  } else {
    char err[64];
    snprintf(err, sizeof(err), "Forecast API error: %d", httpCode);
    logError(err, 2);
    Serial.printf("  ├─ ❌ HTTP error: %d\n", httpCode);
  }
  
  http.end();
  esp_task_wdt_reset();
}

void parseForecastData() {
  JsonArray list = (*forecastDoc)["list"];
  if (!list) return;
  
  time_t now = time(nullptr);
  struct tm* nowTm = localtime(&now);
  int currentDay = nowTm->tm_mday;
  
  // Reset min/max
  todayForecast.tempMin = 100;
  todayForecast.tempMax = -100;
  tomorrowForecast.tempMin = 100;
  tomorrowForecast.tempMax = -100;
  
  float clouds3h = 0, clouds6h = 0;
  int count3h = 0, count6h = 0;
  
  for (JsonObject item : list) {
    time_t dt = item["dt"] | 0;
    struct tm* tm = localtime(&dt);
    
    float temp = item["main"]["temp"] | 0.0f;
    int clouds = item["clouds"]["all"] | 0;
    
    int dayDiff = tm->tm_mday - currentDay;
    if (dayDiff < 0) dayDiff += 31;
    
    ForecastDay* targetDay = nullptr;
    if (dayDiff == 0) targetDay = &todayForecast;
    else if (dayDiff == 1) targetDay = &tomorrowForecast;
    else if (dayDiff == 2) targetDay = &dayAfterForecast;
    
    if (targetDay) {
      targetDay->tempMin = min(targetDay->tempMin, temp);
      targetDay->tempMax = max(targetDay->tempMax, temp);
      targetDay->clouds = (targetDay->clouds + clouds) / 2;
    }
    
    float hoursFromNow = (dt - now) / 3600.0;
    
    if (hoursFromNow > 0 && hoursFromNow <= 3) {
      clouds3h += clouds;
      count3h++;
    }
    if (hoursFromNow > 0 && hoursFromNow <= 6) {
      clouds6h += clouds;
      count6h++;
    }
  }
  
  if (count3h > 0) forecast.score3h = 100 - (clouds3h / count3h);
  if (count6h > 0) forecast.score6h = 100 - (clouds6h / count6h);
}

void calculateSolarMetrics() {
  time_t now = time(nullptr);
  
  if (now < solar.sunrise || now > solar.sunset) {
    solar.sunAngle = 0;
    solar.radiation = 0;
    return;
  }
  
  struct tm* tm = localtime(&now);
  float lat_rad = atof(LAT) * PI / 180.0;
  int dayOfYear = tm->tm_yday + 1;
  
  float declination = 23.45 * sin(2 * PI * (284 + dayOfYear) / 365.0) * PI / 180.0;
  float hour = tm->tm_hour + tm->tm_min / 60.0;
  float hourAngle = (hour - 12.0) * 15.0 * PI / 180.0;
  
  float elevation = asin(sin(lat_rad) * sin(declination) + 
                         cos(lat_rad) * cos(declination) * cos(hourAngle));
  solar.sunAngle = elevation * 180.0 / PI;
  
  if (solar.sunAngle > 0) {
    float airMass = 1.0 / sin(elevation);
    float clearSkyRadiation = 1000.0 * pow(0.7, pow(airMass, 0.678));
    float cloudFactor = 1.0 - (solar.clouds / 100.0) * 0.75;
    solar.radiation = clearSkyRadiation * cloudFactor;
    solar.radiation = constrain(solar.radiation, 0, 1000);
  } else {
    solar.radiation = 0;
  }
}

void calculatePVPotential() {
  // ═══════════════════════════════════════════════════════════════════
  // ✅ POPRAWIONA FUNKCJA - z walidacją i fallbackiem
  // ═══════════════════════════════════════════════════════════════════
  
  // 1️⃣ NOC - wszystko = 0
  if (!isDaytime()) {
    pv.currentScore = 0;
    pv.isOptimal = false;
    solar.radiation = 0;
    return;
  }
  
  // 2️⃣ DZIEŃ - ale radiation = 0? BŁĄD API!
  if (solar.radiation < 1) {
    // ✅ FALLBACK: Oszacuj radiation z rzeczywistej produkcji
    if (inverter.isValid && inverter.acPower > 0) {
      // 8 kWp przy pełnym słońcu (1000 W/m²) = ~8000W AC
      solar.radiation = (inverter.acPower / SYSTEM_CAPACITY_KWP) * 1000.0 / SYSTEM_EFFICIENCY;
      solar.radiation = constrain(solar.radiation, 0, 1000);
      
      Serial.printf("⚠️ API radiation=0 - estimated from power: %.0f W/m²\n", solar.radiation);
    } else {
      // Brak produkcji - może być pochmurno
      solar.radiation = 50;  // Minimalna wartość dla pochmurnego dnia
    }
  }
  
  // 3️⃣ Kąt słońca - walidacja
  if (solar.sunAngle <= 0) {
    solar.sunAngle = 5;  // Minimalny kąt w dzień (świt/zmierzch)
  }
  
  // 4️⃣ OBLICZ SCORE
  float angleScore = sin(solar.sunAngle * PI / 180.0);
  float cloudScore = (100 - solar.clouds) / 100.0;
  
  pv.currentScore = (uint8_t)(angleScore * cloudScore * 100);
  pv.currentScore = constrain(pv.currentScore, 0, 100);
  
  // 5️⃣ ✅ WALIDACJA: Jeśli mamy produkcję > 1kW ale score < 20%, popraw!
  if (inverter.isValid && inverter.acPower > 1000 && pv.currentScore < 20) {
    // Oszacuj score z mocy: 8kW = 100%, 4kW = 50%, itd.
    uint8_t estimatedScore = constrain((uint8_t)(inverter.acPower / 80), 20, 100);
    
    Serial.printf("⚠️ Score %u%% too low for %.0f W - corrected to %u%%\n", 
                  pv.currentScore, inverter.acPower, estimatedScore);
    
    pv.currentScore = estimatedScore;
  }
  
  // 6️⃣ Forecast score
  pv.forecastScore = forecast.score3h;
  
  // 7️⃣ Optimal?
  pv.isOptimal = (pv.currentScore > 70 && solar.radiation > 600);
  
  // 8️⃣ Efektywność
  if (inverter.isValid && inverter.dcPower > 0) {
    pv.realEfficiency = inverter.efficiency;
  }
  
  // 🔍 DEBUG
  static unsigned long lastDebug = 0;
  if (millis() - lastDebug > 60000) {
    Serial.printf("📊 PV: score=%u%%, rad=%.0f W/m², angle=%.1f°, power=%.0f W\n",
                  pv.currentScore, solar.radiation, solar.sunAngle, inverter.acPower);
    lastDebug = millis();
  }
}

void calculateProductionForecast() {
  // ═══════════════════════════════════════════════════════════════════
  // ✅ POPRAWIONA - sprawdza sunset!
  // ═══════════════════════════════════════════════════════════════════
  
  time_t now = time(nullptr);
  
  // 1️⃣ Ile godzin do zachodu słońca?
  float hoursToSunset = 0;
  if (solar.sunset > now) {
    hoursToSunset = (solar.sunset - now) / 3600.0;
  }
  
  // Ogranicz do 12h max
  if (hoursToSunset > 12) hoursToSunset = 12;
  
  // 2️⃣ Prognoza 3h - ale MAX do zachodu!
  float hours3h = min(3.0f, hoursToSunset);
  if (hours3h > 0.1) {
    forecast.next3h = (forecast.score3h / 100.0) * 0.8 * SYSTEM_CAPACITY_KWP * SYSTEM_EFFICIENCY * hours3h;
  } else {
    forecast.next3h = 0;
  }
  
  // 3️⃣ Prognoza 6h - ale MAX do zachodu!
  float hours6h = min(6.0f, hoursToSunset);
  if (hours6h > 0.1) {
    forecast.next6h = (forecast.score6h / 100.0) * 0.7 * SYSTEM_CAPACITY_KWP * SYSTEM_EFFICIENCY * hours6h;
  } else {
    forecast.next6h = 0;
  }
  
  // 4️⃣ ML prediction
  if (mlModel.trained) {
    forecast.mlPrediction3h = predictProductionML(solar.radiation, solar.clouds, solar.temp, (uint8_t)hours3h);
    forecast.mlPredictionToday = predictProductionML(solar.radiation, solar.clouds, solar.temp, 12);
    forecast.confidence = mlModel.confidence;
  }
  
  // 5️⃣ DEBUG
  Serial.printf("🔮 Forecast: 3h=%.2f kWh (%.1fh to sunset), 6h=%.2f kWh\n",
                forecast.next3h, hoursToSunset, forecast.next6h);
}

void updateSmartControl() {
  if (!control.autoMode) return;
  
  bool dayTime = isDaytime();
  float excessPower = inverter.acPower - 1000;  // 1kW na dom
  
  // Inteligentne sterowanie grzaniem
  if (dayTime && excessPower > 2000 && pv.currentScore > 60) {
    control.heatingEnabled = true;
    control.heatingPower = min((uint16_t)excessPower, (uint16_t)3000);
  } else {
    control.heatingEnabled = false;
    control.heatingPower = 0;
  }
  
  // Sterowanie baterią
  if (battery.connected) {
    updateBatteryControl();
  }
  
  // Sterowanie ładowaniem EV
  if (evCharger.carConnected) {
    updateEVCharging();
  }
}

bool isDaytime() {
  time_t now = time(nullptr);
  return (now > solar.sunrise && now < solar.sunset);
}

// ═══════════════════════════════════════════════════════════════════
// ✅ GŁÓWNA FUNKCJA - AKTUALIZACJA PRODUKCJI DZISIEJSZEJ
// ═══════════════════════════════════════════════════════════════════
void updateTodayProduction() {
  // Pobierz aktualną datę
  time_t now = time(nullptr);
  if (now < 1700000000) {
    Serial.println("  ⚠️ Time not synced - skipping production update");
    return;
  }
  
  struct tm* t = localtime(&now);
  char currentDate[11];
  snprintf(currentDate, sizeof(currentDate), "%04d-%02d-%02d",
           t->tm_year + 1900, t->tm_mon + 1, t->tm_mday);
  
  esp_task_wdt_reset();
  
  // ═══════════════════════════════════════════════════════════════════
  // PRZYPADEK 1: Pierwszy odczyt po starcie - wczytaj z SD
  // ═══════════════════════════════════════════════════════════════════
  if (todaySD.date.length() == 0) {
    Serial.println("  📂 First read - loading today.csv...");
    
    if (loadTodayFromSD()) {
      // Sprawdź czy to ten sam dzień
      if (todaySD.date == String(currentDate)) {
        Serial.printf("  ✅ Resuming day: %s (prod: %.3f kWh)\n", 
                      todaySD.date.c_str(), todaySD.productionKwh);
        
        // Synchronizuj z RAM
        daily.totalProductionToday = todaySD.productionKwh;
        daily.peakPowerToday = todaySD.peakPowerW;
        daily.sunMinutes = todaySD.sunMinutes;
        daily.minTemp = todaySD.minTemp;
        daily.maxTemp = todaySD.maxTemp;
        daily.samples = todaySD.samples;
        daily.earnedToday = todaySD.earnedPln;
        energyAtDayStart = todaySD.baselineWh;
        
      } else {
        // Inny dzień - archiwizuj stary i zacznij nowy
        Serial.printf("  🔄 New day detected: %s -> %s\n", todaySD.date.c_str(), currentDate);
        
        // Archiwizuj poprzedni dzień
        archiveTodayToDaily();
        
        // Zacznij nowy dzień
        startNewDay(currentDate, inverter.totalEnergy);
      }
    } else {
      // Brak pliku - pierwszy raz
      Serial.println("  📝 No today.csv - creating new day");
      startNewDay(currentDate, inverter.totalEnergy);
    }
    
    return;  // Wyjdź - pierwszy odczyt ustawił baseline
  }
  
  // ═══════════════════════════════════════════════════════════════════
  // PRZYPADEK 2: Zmiana dnia (rollover)
  // ═══════════════════════════════════════════════════════════════════
  if (todaySD.date != String(currentDate)) {
    Serial.println("\n  ╔════════════════════════════════════════════╗");
    Serial.println("  ║   🌅 AUTOMATYCZNY ROLLOVER                 ║");
    Serial.println("  ╚════════════════════════════════════════════╝");
    
    Serial.printf("  Old date: %s -> New date: %s\n", todaySD.date.c_str(), currentDate);
    
    // Zapisz wczorajsze dane
    daily.yesterdayProduction = todaySD.productionKwh;
    daily.yesterdayEarned = todaySD.earnedPln;
    daily.yesterdayMaxPower = todaySD.peakPowerW;
    daily.yesterdaySunMinutes = todaySD.sunMinutes;
    
    // Archiwizuj do daily.csv
    archiveTodayToDaily();
    
    // Reset flag raportów
    morningReportSent = false;
    afternoonReportSent = false;
    eveningReportSent = false;
    lastReportDay = t->tm_mday;
    
    preferences.begin("pv-reports", false);
    preferences.putBool("morning", false);
    preferences.putBool("afternoon", false);
    preferences.putBool("evening", false);
    preferences.putInt("reportDay", t->tm_mday);
    preferences.end();
    
    // Zacznij nowy dzień
    startNewDay(currentDate, inverter.totalEnergy);
    
    logMessage("Day rollover complete (automatic)");
    return;
  }
  
  // ═══════════════════════════════════════════════════════════════════
  // PRZYPADEK 3: Normalny odczyt - aktualizuj dane
  // ═══════════════════════════════════════════════════════════════════
  
  // Aktualizuj current energy
  todaySD.currentWh = inverter.totalEnergy;
  
  // Oblicz produkcję
  if (todaySD.currentWh >= todaySD.baselineWh) {
    todaySD.productionKwh = (todaySD.currentWh - todaySD.baselineWh) / 1000.0f;
  } else {
    // Licznik się przekręcił lub błąd
    Serial.printf("  ⚠️ Energy counter issue: current=%u < baseline=%u\n",
                  todaySD.currentWh, todaySD.baselineWh);
    // Zachowaj poprzednią wartość
  }
  
  // Walidacja
  if (todaySD.productionKwh > 100.0) {
    Serial.printf("  ❌ Invalid production: %.3f kWh - resetting\n", todaySD.productionKwh);
    todaySD.baselineWh = todaySD.currentWh;
    todaySD.productionKwh = 0;
  }
  
  // Aktualizuj peak values
  if (inverter.acPower > todaySD.peakPowerW) {
    todaySD.peakPowerW = inverter.acPower;
    Serial.printf("  📈 NEW PEAK POWER: %.0f W\n", todaySD.peakPowerW);
  }
  
  if (inverter.dcVoltage > todaySD.peakDcVoltage) {
    todaySD.peakDcVoltage = inverter.dcVoltage;
  }
  
  if (inverter.acVoltageA > todaySD.maxAcVoltageA) {
    todaySD.maxAcVoltageA = inverter.acVoltageA;
  }
  if (inverter.acVoltageB > todaySD.maxAcVoltageB) {
    todaySD.maxAcVoltageB = inverter.acVoltageB;
  }
  if (inverter.acVoltageC > todaySD.maxAcVoltageC) {
    todaySD.maxAcVoltageC = inverter.acVoltageC;
  }
  
  if (inverter.temperature > todaySD.maxInverterTemp) {
    todaySD.maxInverterTemp = inverter.temperature;
  }
  
  // Aktualizuj temperatury pogodowe
  if (solar.temp < todaySD.minTemp) {
    todaySD.minTemp = solar.temp;
  }
  if (solar.temp > todaySD.maxTemp) {
    todaySD.maxTemp = solar.temp;
  }
  
  // Aktualizuj PV score (do średniej)
  todaySD.avgPvScoreSum += pv.currentScore;
  todaySD.samples++;
  
  // Aktualizuj finansowe
  todaySD.earnedPln = todaySD.productionKwh * PRICE_PER_KWH;
  
  // Timestamp
  todaySD.lastUpdate = String(getTimestamp());
  
  // ═══════════════════════════════════════════════════════════════════
  // ZAPISZ NA SD (nadpisz plik)
  // ═══════════════════════════════════════════════════════════════════
  saveTodayToSD();
  
  // Synchronizuj z RAM (dla kompatybilności z istniejącym kodem)
  daily.totalProductionToday = todaySD.productionKwh;
  daily.peakPowerToday = todaySD.peakPowerW;
  daily.minTemp = todaySD.minTemp;
  daily.maxTemp = todaySD.maxTemp;
  daily.samples = todaySD.samples;
  daily.earnedToday = todaySD.earnedPln;
  daily.savedCO2 = todaySD.productionKwh * CO2_PER_KWH;
  energyAtDayStart = todaySD.baselineWh;
  inverter.dailyEnergy = (uint32_t)(todaySD.productionKwh * 1000);
  
  // Debug
  Serial.printf("  📊 Today: %.3f kWh (baseline: %u, current: %u)\n",
                todaySD.productionKwh, todaySD.baselineWh, todaySD.currentWh);
}

// === INVERTER MODBUS ===
// ═══════════════════════════════════════════════════════════════════
// ODCZYT DANYCH Z FALOWNIKA - ZMODYFIKOWANA WERSJA
// ═══════════════════════════════════════════════════════════════════
bool readInverterData() {
  Serial.println("\n📡 readInverterData() START");
  esp_task_wdt_reset();
  
  // ✅ SPRAWDŹ CZY JEST DZIEŃ
  if (!isDaytime()) {
    Serial.println("  🌙 Night time - inverter sleeping, skipping read");
    inverter.acPower = 0;
    inverter.dcPower = 0;
    return false;
  }
  
  // ✅ TIMEOUT NA CONNECT
  modbusClient.setTimeout(5000);
  
  unsigned long connectStart = millis();
  bool connected = false;
  
  while (millis() - connectStart < 5000) {
    esp_task_wdt_reset();
    
    if (modbusClient.connect(INVERTER_IP, INVERTER_PORT)) {
      connected = true;
      break;
    }
    
    delay(500);
  }
  
  if (!connected) {
    if (inverter.errorCount++ > 5) {
      alerts.inverterOffline = true;
      inverter.isValid = false;
    }
    logError("Cannot connect to inverter", 2);
    Serial.println("  ❌ Connection failed (timeout)\n");
    return false;
  }
  
  Serial.println("  ✅ Connected to inverter");
  esp_task_wdt_reset();
  
  // Czytaj common registers
  uint16_t commonRegs[68];
  if (readModbusRegisters(40001, 68, commonRegs)) {
    inverter.manufacturer = extractString(&commonRegs[4], 16);
    inverter.model = extractString(&commonRegs[20], 16);
    inverter.serialNumber = extractString(&commonRegs[44], 16);
    esp_task_wdt_reset();
  }
  
  esp_task_wdt_reset();
  
  // Czytaj inverter registers
  uint16_t invRegs[50];
  if (!readModbusRegisters(40070, 50, invRegs)) {
    Serial.println("  ❌ Failed to read registers");
    modbusClient.stop();
    esp_task_wdt_reset();
    logError("Failed to read inverter registers", 2);
    return false;
  }
  
  esp_task_wdt_reset();
  
  // ═══════════════════════════════════════════════════════════════════
  // PARSUJ DANE Z REJESTRÓW
  // ═══════════════════════════════════════════════════════════════════
  
  // Scale factors
  int16_t acCurrentSf, acVoltageSf, acPowerSf, dcCurrentSf, dcVoltageSf, dcPowerSf, tempSf, energySf;
  
  memcpy(&acCurrentSf, &invRegs[6], sizeof(int16_t));
  memcpy(&acVoltageSf, &invRegs[13], sizeof(int16_t));
  memcpy(&acPowerSf, &invRegs[15], sizeof(int16_t));
  memcpy(&dcCurrentSf, &invRegs[28], sizeof(int16_t));
  memcpy(&dcVoltageSf, &invRegs[30], sizeof(int16_t));
  memcpy(&dcPowerSf, &invRegs[32], sizeof(int16_t));
  memcpy(&tempSf, &invRegs[37], sizeof(int16_t));
  memcpy(&energySf, &invRegs[26], sizeof(int16_t));
  
  // AC Output
  inverter.acPower = applyScaleFactor((int16_t)invRegs[14], acPowerSf);
  inverter.acVoltageA = applyScaleFactor(invRegs[10], acVoltageSf);
  inverter.acVoltageB = applyScaleFactor(invRegs[11], acVoltageSf);
  inverter.acVoltageC = applyScaleFactor(invRegs[12], acVoltageSf);
  inverter.acCurrentA = applyScaleFactor(invRegs[3], acCurrentSf);
  inverter.frequency = applyScaleFactor((int16_t)invRegs[16], (int16_t)invRegs[17]);
  
  // DC Input
  inverter.dcPower = applyScaleFactor((int16_t)invRegs[31], dcPowerSf);
  inverter.dcVoltage = applyScaleFactor(invRegs[29], dcVoltageSf);
  inverter.dcCurrent = applyScaleFactor(invRegs[27], dcCurrentSf);
  
  // Temperature & Status
  inverter.temperature = applyScaleFactor((int16_t)invRegs[34], tempSf);
  inverter.status = invRegs[38];
  
  // Total Energy (lifetime)
  uint32_t lifetimeRaw = ((uint32_t)invRegs[24] << 16) | invRegs[25];
  float scaledEnergy = lifetimeRaw * pow(10.0f, energySf);
  
  if (energySf <= -3) {
    inverter.totalEnergy = (uint32_t)(scaledEnergy * 1000.0f);
  } else {
    inverter.totalEnergy = (uint32_t)scaledEnergy;
  }
  
  // Efficiency
  if (inverter.dcPower > 50) {
    inverter.efficiency = (inverter.acPower / inverter.dcPower) * 100.0;
    inverter.efficiency = constrain(inverter.efficiency, 0, 100);
  } else {
    inverter.efficiency = 0;
  }
  
  inverter.isValid = true;
  inverter.errorCount = 0;
  inverter.lastRead = time(nullptr);
  alerts.inverterOffline = false;
  
  modbusClient.stop();
  esp_task_wdt_reset();
  
  Serial.printf("  ├─ AC Power: %.0f W\n", inverter.acPower);
  Serial.printf("  ├─ Total Energy: %u Wh (%.3f kWh)\n", 
                inverter.totalEnergy, inverter.totalEnergy/1000.0);
  
  // ═══════════════════════════════════════════════════════════════════
  // ✅✅✅ NOWA LOGIKA - AKTUALIZACJA TODAY.CSV ✅✅✅
  // ═══════════════════════════════════════════════════════════════════
  
  updateTodayProduction();
  
  esp_task_wdt_reset();
  
  Serial.println("📡 readInverterData() END\n");
  return true;
}

bool readModbusRegisters(uint16_t startAddr, uint16_t numRegs, uint16_t* buffer) {
  uint8_t frame[12];
  static uint16_t transactionId = 1;
  
  // Build Modbus TCP frame
  frame[0] = (transactionId >> 8) & 0xFF;
  frame[1] = transactionId & 0xFF;
  frame[2] = 0x00;
  frame[3] = 0x00;
  frame[4] = 0x00;
  frame[5] = 0x06;
  frame[6] = MODBUS_SLAVE_ID;
  frame[7] = 0x03;  // Read Holding Registers
  frame[8] = ((startAddr - 1) >> 8) & 0xFF;
  frame[9] = (startAddr - 1) & 0xFF;
  frame[10] = (numRegs >> 8) & 0xFF;
  frame[11] = numRegs & 0xFF;
  
  modbusClient.write(frame, 12);
  modbusClient.flush();
  
  esp_task_wdt_reset();
  
  // ✅ TIMEOUT: czekaj MAX 5 sekund, ale resetuj watchdoga co 500ms
  unsigned long timeout = millis() + 5000;
  unsigned long lastReset = millis();
  
  while (!modbusClient.available() && millis() < timeout) {
    delay(10);
    
    // ✅ Reset watchdoga co 500ms jeśli czekamy
    if (millis() - lastReset > 500) {
      esp_task_wdt_reset();
      lastReset = millis();
    }
  }
  
  if (!modbusClient.available()) {
    logError("Modbus timeout waiting for response", 2);
    Serial.println("    ❌ Modbus timeout");
    return false;
  }
  
  esp_task_wdt_reset();
  
  // Czytaj header
  uint8_t response[512];
  int bytesRead = modbusClient.readBytes(response, 9);
  if (bytesRead < 9) {
    logError("Modbus short response", 2);
    Serial.println("    ❌ Short response");
    return false;
  }
  
  esp_task_wdt_reset();
  
  uint8_t byteCount = response[8];
  
  // ✅ TIMEOUT na datę - czekaj na resztę bajtów, ale resetuj watchdoga
  timeout = millis() + 3000;
  lastReset = millis();
  
  while (modbusClient.available() < byteCount && millis() < timeout) {
    delay(5);
    
    // ✅ Reset watchdoga co 300ms
    if (millis() - lastReset > 300) {
      esp_task_wdt_reset();
      lastReset = millis();
    }
  }
  
  bytesRead = modbusClient.readBytes(&response[9], byteCount);
  if (bytesRead != byteCount) {
    logError("Modbus incomplete data", 2);
    Serial.println("    ❌ Incomplete data");
    return false;
  }
  
  esp_task_wdt_reset();
  
  // Parse registers
  for (int i = 0; i < numRegs; i++) {
    buffer[i] = (response[9 + i*2] << 8) | response[9 + i*2 + 1];
  }
  
  transactionId++;
  return true;
}

void parseInverterData(uint16_t* regs) {
  Serial.println("\n🔍 === PARSING SOLAREDGE SE8K DATA ===");
  
  // === SCALE FACTORS ===
  int16_t acCurrentSf, acVoltageSf, acPowerSf, dcCurrentSf, dcVoltageSf, dcPowerSf, tempSf, energySf;
  
  memcpy(&acCurrentSf, &regs[6], sizeof(int16_t));
  memcpy(&acVoltageSf, &regs[13], sizeof(int16_t));
  memcpy(&acPowerSf, &regs[15], sizeof(int16_t));
  memcpy(&dcCurrentSf, &regs[28], sizeof(int16_t));
  memcpy(&dcVoltageSf, &regs[30], sizeof(int16_t));
  memcpy(&dcPowerSf, &regs[32], sizeof(int16_t));
  memcpy(&tempSf, &regs[37], sizeof(int16_t));
  memcpy(&energySf, &regs[26], sizeof(int16_t));
  
  Serial.printf("Scale Factors: AC=%d, DC=%d, ENERGY=%d\n", 
                acPowerSf, dcPowerSf, energySf);
  
  // === AC OUTPUT ===
  inverter.acPower = applyScaleFactor((int16_t)regs[14], acPowerSf);
  inverter.acVoltageA = applyScaleFactor(regs[10], acVoltageSf);
  inverter.acCurrentA = applyScaleFactor(regs[3], acCurrentSf);
  inverter.frequency = applyScaleFactor((int16_t)regs[16], (int16_t)regs[17]);
  inverter.powerFactor = applyScaleFactor((int16_t)regs[18], (int16_t)regs[19]);
  
  Serial.printf("AC: %.0f W, %.1f V, %.2f A\n", 
                inverter.acPower, inverter.acVoltageA, inverter.acCurrentA);
  
  // === DC INPUT ===
  inverter.dcPower = applyScaleFactor((int16_t)regs[31], dcPowerSf);
  inverter.dcVoltage = applyScaleFactor(regs[29], dcVoltageSf);
  inverter.dcCurrent = applyScaleFactor(regs[27], dcCurrentSf);
  
  Serial.printf("DC: %.0f W, %.1f V, %.2f A\n", 
                inverter.dcPower, inverter.dcVoltage, inverter.dcCurrent);
  
  // === TEMPERATURE ===
  inverter.temperature = applyScaleFactor((int16_t)regs[34], tempSf);
  
  // === STATUS ===
  inverter.status = regs[38];

  // ════════════════════════════════════════════════════════════════════
  // ✅✅✅ NAPRAWIONE OBLICZANIE ENERGII ✅✅✅
  // ════════════════════════════════════════════════════════════════════

  Serial.println("\n⚡ ENERGY (SolarEdge SE8K):");
  Serial.printf("  reg[24] = %u (high word)\n", regs[24]);
  Serial.printf("  reg[25] = %u (low word)\n", regs[25]);
  Serial.printf("  SF = %d\n", energySf);

  // SolarEdge ACC32 format: 32-bit lifetime energy
  uint32_t lifetimeRaw = ((uint32_t)regs[24] << 16) | regs[25];
  
  // ✅✅✅ POPRAWKA: Użyj FLOAT do scale factor! ✅✅✅
  float scaledEnergy = lifetimeRaw * pow(10.0f, energySf);
  
  // ✅ Konwersja na Wh
  if (energySf <= -3) {
    inverter.totalEnergy = (uint32_t)(scaledEnergy * 1000.0f);
  } else {
    inverter.totalEnergy = (uint32_t)scaledEnergy;
  }

  Serial.printf("  📊 Calculation:\n");
  Serial.printf("     Raw 32-bit: %u\n", lifetimeRaw);
  Serial.printf("     Scaled (SF=%d): %.3f\n", energySf, scaledEnergy);
  Serial.printf("     Final: %u Wh (%.3f kWh)\n", 
                inverter.totalEnergy, inverter.totalEnergy/1000.0);

  // ✅ WALIDACJA - max 100 MWh lifetime dla instalacji domowej
  if (inverter.totalEnergy > 100000000) {
    Serial.println("  ⚠️  WARNING: Unrealistic lifetime energy!");
    Serial.println("  ⚠️  Check Modbus register mapping!");
    
    uint32_t altEnergy = regs[24] * (uint32_t)pow(10, abs(energySf));
    if (altEnergy < 100000000 && altEnergy > 0) {
      Serial.printf("  🔧 Using alternative: %u Wh\n", altEnergy);
      inverter.totalEnergy = altEnergy;
    }
  }

   // ════════════════════════════════════════════════════════════════════
  // ✅ DAILY ENERGY - oblicz z baseline (z ochroną danych po restarcie)
  // ════════════════════════════════════════════════════════════════════

  if (energyAtDayStart == 0) {
    Serial.println("\n  ⚙️  FIRST READ - setting baseline");
    
    energyAtDayStart = inverter.totalEnergy;
    inverter.dailyEnergy = 0;
    
    // ✅ NIE resetuj totalProductionToday jeśli mamy zapisaną wartość!
    // (po restarcie ta wartość jest już odtworzona z preferences)
    if (daily.totalProductionToday < 0.01) {
      daily.totalProductionToday = 0;
    } else {
      Serial.printf("  ✅ Keeping restored production: %.3f kWh\n", daily.totalProductionToday);
    }
    
    time_t nowTime = time(nullptr);
    struct tm* nowTm = localtime(&nowTime);
    
    preferences.begin("pv-energy", false);
    preferences.putUInt("dayStart", energyAtDayStart);
    preferences.putInt("dayStartDay", nowTm->tm_mday);
    preferences.end();
    
    Serial.printf("  ✅ Baseline: %u Wh (%.3f kWh)\n", 
                  energyAtDayStart, energyAtDayStart/1000.0);
    
  } else if (inverter.totalEnergy >= energyAtDayStart) {
    uint32_t calculatedDaily = inverter.totalEnergy - energyAtDayStart;
    float dailyKwh = calculatedDaily / 1000.0f;
    
    if (dailyKwh > 80.0) {
      Serial.printf("\n  ⚠️  INVALID daily: %.3f kWh!\n", dailyKwh);
      
      // ✅ Jeśli mamy sensowną zapisaną wartość - użyj jej
      if (daily.totalProductionToday > 0.1 && daily.totalProductionToday < 80.0) {
        Serial.printf("  ✅ Using saved production: %.3f kWh\n", daily.totalProductionToday);
        inverter.dailyEnergy = (uint32_t)(daily.totalProductionToday * 1000);
        // NIE resetuj baseline - trzymaj zapisaną produkcję
      } else {
        // Reset tylko jeśli nie mamy dobrej wartości
        energyAtDayStart = inverter.totalEnergy;
        inverter.dailyEnergy = 0;
        daily.totalProductionToday = 0;
        
        time_t nowTime = time(nullptr);
        struct tm* nowTm = localtime(&nowTime);
        
        preferences.begin("pv-energy", false);
        preferences.putUInt("dayStart", energyAtDayStart);
        preferences.putInt("dayStartDay", nowTm->tm_mday);
        preferences.end();
      }
      
    } else {
      // ✅ Dane OK - aktualizuj TYLKO jeśli nowa wartość jest większa
      inverter.dailyEnergy = calculatedDaily;
      
      if (dailyKwh > daily.totalProductionToday) {
        daily.totalProductionToday = dailyKwh;
      }
      
      Serial.printf("\n  📊 Daily: %.3f kWh\n", daily.totalProductionToday);
    }
    
  } else {
    // Energia spadła - zachowaj zapisaną wartość
    Serial.println("\n  ⚠️  Energy counter decreased");
    if (daily.totalProductionToday > 0.01) {
      Serial.printf("  ✅ Keeping saved production: %.3f kWh\n", daily.totalProductionToday);
    }
  }

  // === EFFICIENCY ===
  if (inverter.dcPower > 50) {
    inverter.efficiency = (inverter.acPower / inverter.dcPower) * 100.0;
    inverter.efficiency = constrain(inverter.efficiency, 0, 100);
  } else {
    inverter.efficiency = 0;
  }
  
  // === PEAK POWER ===
// ✅ FIX: Walidacja (max 8000W dla 8kWp invertera)
if (inverter.acPower > daily.peakPowerToday && inverter.acPower < 8500) {
  daily.peakPowerToday = inverter.acPower;
  Serial.printf("  📈 NEW PEAK: %.0f W\n", daily.peakPowerToday);
} else if (inverter.acPower > 8500) {
  Serial.printf("  ⚠️ INVALID PEAK: %.0f W (ignored)\n", inverter.acPower);
}
  
  // ═══════════════════════════════════════════════════════════════════
  // ✅ ZAPISZ DANE DO PREFERENCES (przetrwają restart!)
  // ═══════════════════════════════════════════════════════════════════
  if (daily.totalProductionToday > 0.01) {
    preferences.begin("pv-daily", false);
    preferences.putFloat("totalProd", daily.totalProductionToday);
    preferences.putFloat("peakPower", daily.peakPowerToday);
    preferences.putUShort("sunMins", daily.sunMinutes);
    preferences.putUChar("avgPV", daily.avgPVScore);
    preferences.end();
  }
}


String extractString(uint16_t* registers, int numRegs) {
  String result = "";
  for (int i = 0; i < numRegs; i++) {
    char c1 = (registers[i] >> 8) & 0xFF;
    char c2 = registers[i] & 0xFF;
    if (c1 >= 0x20 && c1 < 0x7F) result += c1;
    if (c2 >= 0x20 && c2 < 0x7F) result += c2;
  }
  result.trim();
  return result;
}

float applyScaleFactor(int16_t value, int16_t scaleFactor) {
  if (value == (int16_t)0x8000 || scaleFactor == (int16_t)0x8000) {
    return NAN;
  }
  return value * pow(10, scaleFactor);
}

// === DAILY STATS ===
void resetDailyStats() {
  Serial.println("📊 Resetting daily statistics...");
  
  // ✅ ZACHOWAJ poprzednie dane jako "wczorajsze"
  daily.yesterdayProduction = daily.totalProductionToday;
  daily.yesterdayEarned = daily.earnedToday;
  daily.yesterdayMaxPower = daily.peakPowerToday;
  daily.yesterdaySunMinutes = daily.sunMinutes;
  
  // ✅ RESET dzisiejszych
  daily.minTemp = 999;
  daily.maxTemp = -999;
  daily.sunMinutes = 0;
  daily.avgPVScore = 0;
  daily.samples = 0;
  daily.peakPowerToday = 0;
  daily.totalProductionToday = 0;
  daily.avgEfficiency = 0;
  daily.earnedToday = 0;
  daily.savedCO2 = 0;
  daily.gridImport = 0;
  daily.gridExport = 0;
  daily.selfConsumption = 0;
  daily.batteryChargedToday = 0;
  daily.batteryDischargedToday = 0;
  daily.evChargedToday = 0;
  
  // ✅ WYCZYŚĆ preferences dla nowego dnia
  time_t now = time(nullptr);
  struct tm* t = localtime(&now);
  
  preferences.begin("pv-daily", false);
  preferences.putInt("day", t->tm_mday);
  preferences.putFloat("peakPower", 0);
  preferences.putFloat("totalProd", 0);
  preferences.putUShort("sunMins", 0);
  preferences.putUChar("avgPV", 0);
  preferences.putUShort("samples", 0);
  preferences.putFloat("minTemp", 999);
  preferences.putFloat("maxTemp", -999);
  preferences.putFloat("avgEff", 0);
  preferences.end();
  
  Serial.printf("   ✅ Stats reset for new day (yesterday: %.3f kWh)\n",
                daily.yesterdayProduction);
  
  logMessage("Daily stats reset");
}

void updateDailyStats() {
  // ═══════════════════════════════════════════════════════════════════
  // ✅ POPRAWIONA - aktualizuje temperatury i średnie
  // MINUTY SŁOŃCA są teraz śledzone w loop() CO MINUTĘ!
  // ═══════════════════════════════════════════════════════════════════
  
  static unsigned long lastStatsUpdate = 0;
  unsigned long now = millis();
  
  // Aktualizuj średnie co 60 sekund
  if (now - lastStatsUpdate < 60000) {
    return;
  }
  lastStatsUpdate = now;
  
  daily.samples++;
  
  // Temperatura
  if (solar.temp < daily.minTemp) daily.minTemp = solar.temp;
  if (solar.temp > daily.maxTemp) daily.maxTemp = solar.temp;
  
  // PV Score (średnia ważona)
  uint8_t effectiveScore = pv.currentScore;
  
  // ✅ Jeśli score=0 ale jest produkcja - oszacuj
  if (effectiveScore == 0 && inverter.isValid && inverter.acPower > 50) {
    effectiveScore = constrain((uint8_t)(inverter.acPower / 80), 5, 100);
  }
  
  if (daily.samples > 1) {
    daily.avgPVScore = ((daily.avgPVScore * (daily.samples - 1)) + effectiveScore) / daily.samples;
  } else {
    daily.avgPVScore = effectiveScore;
  }
  
  // Efektywność
  if (inverter.isValid && inverter.efficiency > 0) {
    if (daily.samples > 1) {
      daily.avgEfficiency = ((daily.avgEfficiency * (daily.samples - 1)) + inverter.efficiency) / daily.samples;
    } else {
      daily.avgEfficiency = inverter.efficiency;
    }
  }
  
  // ✅ Produkcja - aktualizuj z invertera
  if (inverter.isValid && inverter.dailyEnergy > 0) {
    float prodKwh = inverter.dailyEnergy / 1000.0f;
    
    if (prodKwh < 100.0 && prodKwh >= daily.totalProductionToday) {
      daily.totalProductionToday = prodKwh;
    }
  }
  
  // Finansowe
  daily.earnedToday = daily.totalProductionToday * PRICE_PER_KWH;
  daily.savedCO2 = daily.totalProductionToday * CO2_PER_KWH;
  
  // ✅ Zapisuj co 5 minut
  static unsigned long lastPreferencesSave = 0;
  if (now - lastPreferencesSave > 300000) {
    time_t t = time(nullptr);
    struct tm* tm = localtime(&t);
    
    preferences.begin("pv-daily", false);
    preferences.putInt("day", tm->tm_mday);
    preferences.putFloat("peakPower", daily.peakPowerToday);
    preferences.putFloat("totalProd", daily.totalProductionToday);
    preferences.putUShort("sunMins", daily.sunMinutes);
    preferences.putUChar("avgPV", daily.avgPVScore);
    preferences.putUShort("samples", daily.samples);
    preferences.putFloat("minTemp", daily.minTemp);
    preferences.putFloat("maxTemp", daily.maxTemp);
    preferences.putFloat("avgEff", daily.avgEfficiency);
    preferences.putFloat("earned", daily.earnedToday);
    preferences.end();
    
    lastPreferencesSave = now;
    
    Serial.printf("💾 Stats saved: prod=%.3f kWh, sun=%u min, peak=%.0f W\n",
                  daily.totalProductionToday, daily.sunMinutes, daily.peakPowerToday);
  }
}

void saveYesterdayData() {
  if (!sdOk) return;
  
  File f = SD.open("/data/yesterday.csv", FILE_WRITE);
  if (f) {
    f.printf("%s,%.3f,%.2f,%.1f,%u,%.1f\n",
      getDateStamp(),
      daily.yesterdayProduction,
      daily.yesterdayEarned,
      daily.yesterdayMaxPower,
      daily.yesterdaySunMinutes,
      daily.avgEfficiency);
    f.close();
  }
}

void loadYesterdayData() {
  if (!sdOk || !SD.exists("/data/yesterday.csv")) return;
  
  File f = SD.open("/data/yesterday.csv", FILE_READ);
  if (f) {
    String lastLine = "";
    while (f.available()) {
      String line = f.readStringUntil('\n');
      if (line.length() > 0) lastLine = line;
    }
    f.close();
    
    if (lastLine.length() > 0) {
      // Parse CSV
      int idx1 = lastLine.indexOf(',');
      int idx2 = lastLine.indexOf(',', idx1 + 1);
      int idx3 = lastLine.indexOf(',', idx2 + 1);
      int idx4 = lastLine.indexOf(',', idx3 + 1);
      
      daily.yesterdayProduction = lastLine.substring(idx1 + 1, idx2).toFloat();
      daily.yesterdayEarned = lastLine.substring(idx2 + 1, idx3).toFloat();
      daily.yesterdayMaxPower = lastLine.substring(idx3 + 1, idx4).toFloat();
    }
  }
}

void saveDailySummary() {
  if (!sdOk) {
    Serial.println("❌ SD Card not available");
    return;
  }
  
  Serial.println("\n💾 Saving daily summary...");
  
  // ✅ WALIDACJA
  if (daily.totalProductionToday < 0.01) {
    Serial.printf("   ⏭️ Skipping: production too low (%.3f kWh)\n", 
                  daily.totalProductionToday);
    return;
  }
  
  if (daily.totalProductionToday > 80.0) {
    Serial.printf("   ❌ INVALID: production too high (%.3f kWh)!\n", 
                  daily.totalProductionToday);
    return;
  }
  
  // ═══════════════════════════════════════════════════════════════════
  // ✅ Oszacuj brakujące dane
  // ═══════════════════════════════════════════════════════════════════
  
  float peakToSave = daily.peakPowerToday;
  uint16_t sunMinsToSave = daily.sunMinutes;
  uint8_t avgPVToSave = daily.avgPVScore;
  
  // Jeśli peak_power jest 0 ale mamy produkcję - oszacuj
  if (peakToSave < 100 && daily.totalProductionToday > 1.0) {
    peakToSave = daily.totalProductionToday * 200;
    Serial.printf("   📐 Estimated peak power: %.0f W\n", peakToSave);
  }
  
  // Jeśli sun_minutes jest 0 ale mamy produkcję - oszacuj
  if (sunMinsToSave == 0 && daily.totalProductionToday > 0.5) {
    sunMinsToSave = (uint16_t)(daily.totalProductionToday * 15);
    Serial.printf("   📐 Estimated sun minutes: %u\n", sunMinsToSave);
  }
  
  // Jeśli avg_pv jest 0 ale mamy produkcję - oszacuj
  if (avgPVToSave == 0 && daily.totalProductionToday > 0.5) {
    avgPVToSave = constrain((uint8_t)(daily.totalProductionToday * 2), 10, 100);
    Serial.printf("   📐 Estimated avg PV score: %u%%\n", avgPVToSave);
  }
  
  // ═══════════════════════════════════════════════════════════════════
  // ✅ Pobierz datę
  // ═══════════════════════════════════════════════════════════════════
  
  time_t now = time(nullptr);
  struct tm* tm = localtime(&now);
  char dateStr[16];
  snprintf(dateStr, sizeof(dateStr), "%04d-%02d-%02d", 
           tm->tm_year + 1900, tm->tm_mon + 1, tm->tm_mday);
  
  // ═══════════════════════════════════════════════════════════════════
  // ✅ Sprawdź czy plik istnieje
  // ═══════════════════════════════════════════════════════════════════
  
  bool needsHeader = !SD.exists("/data/daily.csv");
  
  File f = SD.open("/data/daily.csv", FILE_APPEND);
  if (!f) {
    Serial.println("   ❌ Failed to open daily.csv");
    logError("Cannot open daily.csv", 2);
    return;
  }
  
  // Dodaj nagłówek jeśli nowy plik
  if (needsHeader) {
    f.println("Date,Production_kWh,Peak_W,Sun_min,AvgPV_%,MinTemp_C,MaxTemp_C,Efficiency_%,Earned_PLN,CO2_kg");
    Serial.println("   📝 Added CSV header");
  }
  
  // ═══════════════════════════════════════════════════════════════════
  // ✅ PROSTY FORMAT - 10 kolumn!
  // ═══════════════════════════════════════════════════════════════════
  
  f.printf("%s,%.3f,%.0f,%u,%u,%.1f,%.1f,%.1f,%.2f,%.2f\n",
    dateStr,                      // 1. Data
    daily.totalProductionToday,   // 2. Produkcja [kWh]
    peakToSave,                   // 3. Moc szczytowa [W]
    sunMinsToSave,                // 4. Minuty słońca
    avgPVToSave,                  // 5. Średni PV score [%]
    daily.minTemp,                // 6. Min temp [°C]
    daily.maxTemp,                // 7. Max temp [°C]
    daily.avgEfficiency,          // 8. Efektywność [%]
    daily.earnedToday,            // 9. Zarobione [PLN]
    daily.savedCO2                // 10. CO2 [kg]
  );
  
  f.flush();
  f.close();
  
  Serial.println("   ✅ Daily summary saved");
  Serial.printf("   📊 %s: %.3f kWh, peak %.0f W, sun %u min\n",
                dateStr, daily.totalProductionToday, peakToSave, sunMinsToSave);
  
  logMessage("Daily summary saved");
}

// ═══════════════════════════════════════════════════════════════════
// ✅ FUNKCJA POMOCNICZA: Agregacja miesięczna
// ═══════════════════════════════════════════════════════════════════

void saveMonthlyAggregate(int year, int month, float dailyProduction) {
  if (!sdOk) return;
  
  char filename[32];
  snprintf(filename, sizeof(filename), "/data/monthly_%04d.csv", year);
  
  // Wczytaj istniejące dane miesięczne
  float monthlyTotals[12] = {0};
  
  if (SD.exists(filename)) {
    File f = SD.open(filename, FILE_READ);
    if (f) {
      // Pomiń nagłówek
      if (f.available()) f.readStringUntil('\n');
      
      // Wczytaj dane
      while (f.available()) {
        String line = f.readStringUntil('\n');
        int m = line.substring(0, line.indexOf(',')).toInt();
        float prod = line.substring(line.indexOf(',') + 1).toFloat();
        if (m >= 1 && m <= 12) {
          monthlyTotals[m - 1] = prod;
        }
      }
      f.close();
    }
  }
  
  // Dodaj dzisiejszą produkcję
  monthlyTotals[month - 1] += dailyProduction;
  
  // Zapisz zaktualizowane dane
  File f = SD.open(filename, FILE_WRITE);
  if (f) {
    f.println("Month,Production_kWh");
    for (int m = 1; m <= 12; m++) {
      if (monthlyTotals[m - 1] > 0) {
        f.printf("%d,%.3f\n", m, monthlyTotals[m - 1]);
      }
    }
    f.close();
    
    Serial.printf("   📅 Monthly total for %04d-%02d: %.3f kWh\n", 
                  year, month, monthlyTotals[month - 1]);
  }
}

// === DATA SAVING ===
void saveAllData() {
  if (!sdOk) {
    Serial.println("❌ SD not OK - cannot save data");
    return;
  }

  static uint32_t saveCounter = 0;
  saveCounter++;

  Serial.printf("💾 Saving data #%u...\n", saveCounter);

  esp_task_wdt_reset();

  // ═══════════════════════════════════════════════════════════════════
  // WEATHER DATA - zawsze zapisuj
  // ═══════════════════════════════════════════════════════════════════
  File f = SD.open("/data/weather.csv", FILE_APPEND);
  if (f) {
    f.printf("%s,%.1f,%u,%u,%u,%.1f,%.1f,%u,%.1f\n",
      getTimestamp(), solar.temp, solar.clouds, solar.humidity,
      solar.pressure, solar.windSpeed, solar.radiation,
      pv.currentScore, solar.sunAngle);
    f.flush();
    f.close();
    Serial.println("   ✅ Weather saved");
  } else {
    Serial.println("   ❌ Failed to save weather");
    logError("Failed to save weather data", 1);
  }

  esp_task_wdt_reset();

  // ═══════════════════════════════════════════════════════════════════
  // INVERTER DATA - zapisuj ZAWSZE (nawet status offline)
  // ═══════════════════════════════════════════════════════════════════
  f = SD.open("/data/inverter.csv", FILE_APPEND);
  if (f) {
    if (inverter.isValid) {
      // ✅ Dane prawidłowe - pełny zapis
      f.printf("%s,%.1f,%.1f,%.1f,%.2f,%.1f,%.3f,%.1f,%u\n",
        getTimestamp(), inverter.acPower, inverter.dcPower,
        inverter.dcVoltage, inverter.dcCurrent, inverter.efficiency,
        inverter.dailyEnergy/1000.0, inverter.temperature, inverter.status);
      Serial.println("   ✅ Inverter saved (online)");
    } else {
      // ✅ NAPRAWKA: Zapisz też gdy offline (status = 0, wartości = 0)
      f.printf("%s,0,0,0,0,0,%.3f,0,0\n",
        getTimestamp(), daily.totalProductionToday);
      Serial.println("   ⚠️ Inverter saved (offline marker)");
    }
    f.flush();
    f.close();
  } else {
    Serial.println("   ❌ Failed to save inverter");
    logError("Failed to save inverter data", 1);
  }

  esp_task_wdt_reset();

  // ═══════════════════════════════════════════════════════════════════
  // BATTERY DATA - jeśli połączona
  // ═══════════════════════════════════════════════════════════════════
  if (battery.connected) {
    f = SD.open("/data/battery.csv", FILE_APPEND);
    if (f) {
      f.printf("%s,%.1f,%.2f,%.2f,%.1f,%s,%u,%.1f\n",
        getTimestamp(), battery.soc, battery.voltage, battery.current,
        battery.power, battery.mode.c_str(), battery.cycles, battery.health);
      f.flush();
      f.close();
      Serial.println("   ✅ Battery saved");
    }
  }

  esp_task_wdt_reset();

  // ═══════════════════════════════════════════════════════════════════
  // FORECAST DATA - zapisuj prognozę
  // ═══════════════════════════════════════════════════════════════════
  f = SD.open("/data/forecast.csv", FILE_APPEND);
  if (f) {
    f.printf("%s,%u,%u,%.2f,%.2f,%.2f,%.2f\n",
      getTimestamp(), 
      forecast.score3h, forecast.score6h,
      forecast.next3h, forecast.next6h,
      forecast.today, forecast.mlPredictionToday);
    f.flush();
    f.close();
    Serial.println("   ✅ Forecast saved");
  }

  esp_task_wdt_reset();

  // ═══════════════════════════════════════════════════════════════════
  // CONTROL DATA - zapisuj ustawienia sterowania
  // ═══════════════════════════════════════════════════════════════════
  f = SD.open("/data/control.csv", FILE_APPEND);
  if (f) {
    f.printf("%s,%d,%u,%u,%s,%.1f\n",
      getTimestamp(),
      control.heatingEnabled ? 1 : 0,
      control.heatingPower,
      control.exportLimit,
      battery.mode.c_str(),
      evCharger.chargePower);
    f.flush();
    f.close();
    Serial.println("   ✅ Control saved");
  }

  esp_task_wdt_reset();

  // ═══════════════════════════════════════════════════════════════════
  // HOURLY SUMMARY - co pełną godzinę
  // ═══════════════════════════════════════════════════════════════════
  static uint8_t lastSavedHour = 99;
  time_t now = time(nullptr);
  struct tm* t = localtime(&now);

  if (t->tm_hour != lastSavedHour && now > 1700000000) {
    f = SD.open("/data/hourly.csv", FILE_APPEND);
    if (f) {
      f.printf("%s,%.3f,%.1f,%u\n",
        getTimestamp(),
        daily.totalProductionToday,
        daily.peakPowerToday,
        daily.avgPVScore);
      f.flush();
      f.close();
      lastSavedHour = t->tm_hour;
      Serial.printf("   ✅ Hourly data saved (hour: %02d)\n", t->tm_hour);
    }
  }

  esp_task_wdt_reset();

  Serial.printf("📊 Save complete (total: %u records)\n", saveCounter);
  
  // Cleanup
  cleanupMemory();
}

// === BACKUP & RECOVERY ===
void createBackup() {
  if (!sdOk) return;
  
  char filename[48];
  snprintf(filename, sizeof(filename), "/backups/backup_%s.json", getDateStamp());
  
  DynamicJsonDocument doc(4096);
  
  doc["timestamp"] = getTimestamp();
  doc["inverter"]["total_energy"] = inverter.totalEnergy;
  doc["inverter"]["daily_energy"] = inverter.dailyEnergy;
  doc["daily"]["production"] = daily.totalProductionToday;
  doc["daily"]["peak_power"] = daily.peakPowerToday;
  doc["battery"]["soc"] = battery.soc;
  doc["battery"]["cycles"] = battery.cycles;
  doc["settings"]["heating"] = control.heatingEnabled;
  doc["settings"]["auto_mode"] = control.autoMode;
  doc["settings"]["export_limit"] = control.exportLimit;
  
  File f = SD.open(filename, FILE_WRITE);
  if (f) {
    serializeJson(doc, f);
    f.close();
    Serial.printf("✅ Backup created: %s\n", filename);
    logMessage("Backup created");
  }
}

void restoreFromBackup() {
  if (!sdOk || !SD.exists("/backups/backup_latest.json")) return;
  
  File f = SD.open("/backups/backup_latest.json", FILE_READ);
  if (f) {
    DynamicJsonDocument doc(4096);
    DeserializationError err = deserializeJson(doc, f);
    f.close();
    
    if (!err) {
      energyAtDayStart = doc["inverter"]["total_energy"];
      daily.totalProductionToday = doc["daily"]["production"];
      control.heatingEnabled = doc["settings"]["heating"];
      control.autoMode = doc["settings"]["auto_mode"];
      
      logMessage("Data restored from backup");
    }
  }
}

// === CLOUD SERVICES ===
void sendToThingSpeak() {
  
  if (!sysStatus.wifiConnected) return;
  esp_task_wdt_reset(); 
  
  ThingSpeak.setField(1, (int)solar.radiation);
  ThingSpeak.setField(2, (int)pv.currentScore);
  ThingSpeak.setField(3, solar.temp);
  ThingSpeak.setField(4, (int)solar.clouds);
  
  if (inverter.isValid) {
    ThingSpeak.setField(5, inverter.acPower);
    ThingSpeak.setField(6, inverter.efficiency);
    ThingSpeak.setField(7, daily.totalProductionToday);
    ThingSpeak.setField(8, daily.earnedToday);
  }
  
  int result = ThingSpeak.writeFields(cred.tsChannel, cred.tsAPIKey.c_str());
  if (result != 200) {
    char err[48];
    snprintf(err, sizeof(err), "ThingSpeak error: %d", result);
    logError(err, 1);
  }
}

void sendToHA() {
  if (!mqttClient.connected()) return;
  
  DynamicJsonDocument doc(2048);
  
  doc["temperature"] = solar.temp;
  doc["clouds"] = solar.clouds;
  doc["radiation"] = solar.radiation;
  doc["pv_score"] = pv.currentScore;
  doc["sunrise"] = formatTime(solar.sunrise);
  doc["sunset"] = formatTime(solar.sunset);
  
  if (inverter.isValid) {
    doc["inverter_ac_power"] = inverter.acPower;
    doc["inverter_dc_power"] = inverter.dcPower;
    doc["inverter_efficiency"] = inverter.efficiency;
    doc["inverter_temp"] = inverter.temperature;
    doc["daily_production"] = daily.totalProductionToday;
    doc["inverter_status"] = getInverterStatusString(inverter.status);
  }
  
  if (battery.connected) {
    doc["battery_soc"] = battery.soc;
    doc["battery_power"] = battery.power;
    doc["battery_mode"] = battery.mode;
  }
  
  if (evCharger.carConnected) {
    doc["ev_soc"] = evCharger.soc;
    doc["ev_power"] = evCharger.chargePower;
    doc["ev_mode"] = evCharger.mode;
  }
  
  doc["heating_enabled"] = control.heatingEnabled ? "ON" : "OFF";
  doc["heating_power"] = control.heatingPower;
  doc["earned_today"] = daily.earnedToday;
  doc["saved_co2"] = daily.savedCO2;
  
  doc["forecast_3h"] = forecast.next3h;
  doc["forecast_score"] = forecast.score3h;
  
  doc["system_uptime"] = millis() / 1000;
  doc["system_ram"] = ESP.getFreeHeap();
  doc["wifi_rssi"] = WiFi.RSSI();
  
  char buffer[2048];
  serializeJson(doc, buffer);
  mqttClient.publish("pv_master/status", buffer);
}

String getInverterStatusString(uint16_t status) {
  switch (status) {
    case 1: return "OFF";
    case 2: return "SLEEPING";
    case 3: return "STARTING";
    case 4: return "PRODUCING";
    case 5: return "THROTTLED";
    case 6: return "SHUTTING_DOWN";
    case 7: return "FAULT";
    case 8: return "STANDBY";
    default: return "UNKNOWN";
  }
}

// ============================================================
// FUNKCJA GŁÓWNA - checkDailyTasks() - NAPRAWIONA
// ============================================================

// ============================================================
// FUNKCJA GŁÓWNA - checkDailyTasks() - NAPRAWIONA v2
// ============================================================

void checkDailyTasks() {
 time_t now = time(nullptr);
struct tm* t = localtime(&now);

// ═══════════════════════════════════════════════════════════════════
// ✅ FALLBACK: Jeśli brak czasu ale minęło 24h - wymuszaj rollover!
// ═══════════════════════════════════════════════════════════════════
if (now < 1700000000) {
  static unsigned long lastTimeWarning = 0;
  static unsigned long bootTime = millis();
  
  // Jeśli uptime > 25h - prawdopodobnie minęła doba!
  if (millis() - bootTime > 90000000) {  // 25 godzin
    Serial.println("⚠️ Time not synced but uptime > 25h - forcing rollover!");
    
    // Wymuś rollover
    if (lastReportDay != -1) {
      Serial.println("🔄 EMERGENCY ROLLOVER (no NTP)");
      
      daily.yesterdayProduction = daily.totalProductionToday;
      daily.yesterdayEarned = daily.earnedToday;
      saveYesterdayData();
      
      resetDailyStats();
      
      lastReportDay++;  // Inkrementuj dzień
      if (lastReportDay > 31) lastReportDay = 1;
      
      preferences.begin("pv-reports", false);
      preferences.putBool("morning", false);
      preferences.putBool("afternoon", false);
      preferences.putBool("evening", false);
      preferences.end();
      
      morningReportSent = false;
      afternoonReportSent = false;
      eveningReportSent = false;
      
      Serial.println("✅ Emergency rollover complete");
      logMessage("Emergency rollover (no NTP sync)");
    }
    
    bootTime = millis();  // Reset licznika
  }
  
  if (millis() - lastTimeWarning > 60000) {
    Serial.println("⏰ Time not synchronized - limited functionality");
    lastTimeWarning = millis();
  }
  return;
}

  int currentDay = t->tm_mday;
  int currentHour = t->tm_hour;
  int currentMin = t->tm_min;

  esp_task_wdt_reset();

  // ═══════════════════════════════════════════════════════════════════
  // WCZYTAJ FLAGI Z PREFERENCES (TYLKO RAZ NA POCZĄTKU)
  // ═══════════════════════════════════════════════════════════════════
  preferences.begin("pv-reports", true);  // READ-ONLY
  int savedReportDay = preferences.getInt("reportDay", -1);
  
  if (savedReportDay == currentDay) {
    // Ten sam dzień - wczytaj zapisane flagi
    morningReportSent = preferences.getBool("morning", false);
    afternoonReportSent = preferences.getBool("afternoon", false);
    eveningReportSent = preferences.getBool("evening", false);
  } else {
    // Inny dzień - flagi będą zresetowane przy rollover
    // NIE resetuj tutaj! Rollover to zrobi
  }
  preferences.end();

  // Diagnostic - monitoring co 10 minut
  static unsigned long lastDiagnostic = 0;
  if (millis() - lastDiagnostic > 600000) {
    Serial.printf("🔍 checkDailyTasks(): %s, day=%d, hour=%02d:%02d\n", 
                  getTimestamp(), currentDay, currentHour, currentMin);
    Serial.printf("   Flags: M=%d, A=%d, E=%d, savedDay=%d, lastDay=%d\n",
                  morningReportSent, afternoonReportSent, eveningReportSent, 
                  savedReportDay, lastReportDay);
    lastDiagnostic = millis();
  }

  esp_task_wdt_reset();

  // ═══════════════════════════════════════════════════════════════════
  // ✅ ZAPIS DAILY SUMMARY O 23:50 (PRZED ROLLOVER!)
  // ═══════════════════════════════════════════════════════════════════
  static bool dailySaved = false;
  
  // Reset flagi po północy
  if (currentHour >= 0 && currentHour < 1) {
    dailySaved = false;
  }
  
  if (currentHour == 23 && currentMin >= 50 && !dailySaved) {
    Serial.println("\n╔════════════════════════════════════════════╗");
    Serial.println("║   💾 23:50 - SAVING TODAY'S SUMMARY        ║");
    Serial.println("╚════════════════════════════════════════════╝");
    
    if (sdOk && daily.totalProductionToday > 0.1) {
      saveDailySummary();
      dailySaved = true;
      logMessage("Daily summary saved at 23:50");
    }
    
    esp_task_wdt_reset();
  }

  // ═══════════════════════════════════════════════════════════════════
// ✅ BACKUP o 23:45 - na wypadek braku prądu przed 23:50!
// ═══════════════════════════════════════════════════════════════════
static bool backupSaved = false;

if (currentHour >= 0 && currentHour < 1) {
  backupSaved = false;
}

if (currentHour == 23 && currentMin >= 45 && currentMin < 50 && !backupSaved) {
  Serial.println("\n💾 23:45 - EMERGENCY BACKUP");
  
  if (sdOk && daily.totalProductionToday > 0.1) {
    File f = SD.open("/data/today_backup.txt", FILE_WRITE);
    if (f) {
      f.printf("%s,%.3f,%.0f,%u,%u,%.2f\n",
        getDateStamp(),
        daily.totalProductionToday,
        daily.peakPowerToday,
        daily.sunMinutes,
        daily.avgPVScore,
        daily.earnedToday);
      f.flush();
      f.close();
      Serial.println("   ✅ Emergency backup saved");
    }
    backupSaved = true;
  }
}

    // ═══════════════════════════════════════════════════════════════════
  // ROLLOVER - ZMIANA DNIA
  // ═══════════════════════════════════════════════════════════════════
  if (currentDay != lastReportDay && lastReportDay != -1) {
    Serial.println("\n╔════════════════════════════════════════════╗");
    Serial.println("║   🌅 NOWY DZIEŃ - ROLLOVER                 ║");
    Serial.println("╚════════════════════════════════════════════╝");
    
    esp_task_wdt_reset();
    
    // 1. ✅ Wczytaj WCZORAJSZE dane z SD (before midnight)
    Serial.println("   💾 Archiving yesterday's data...");
    
    // Wczytaj today.csv - to są dane WCZORAJSZE (przed północą)
    if (loadTodayFromSD()) {
        // Jeśli data w pliku = wczoraj, to OK
        daily.yesterdayProduction = todaySD.productionKwh;
        daily.yesterdayEarned = todaySD.earnedPln;
        daily.yesterdayMaxPower = todaySD.peakPowerW;
        daily.yesterdaySunMinutes = todaySD.sunMinutes;
        
        Serial.printf("   ✅ Yesterday: %.3f kWh, peak %.0f W, sun %u min\n",
                      daily.yesterdayProduction, daily.yesterdayMaxPower, 
                      daily.yesterdaySunMinutes);
    } else {
        // Fallback - użyj RAM (może być nieaktualne po restarcie)
        Serial.println("   ⚠️ SD not available - using RAM data");
        daily.yesterdayProduction = daily.totalProductionToday;
        daily.yesterdayEarned = daily.earnedToday;
        daily.yesterdayMaxPower = daily.peakPowerToday;
        daily.yesterdaySunMinutes = daily.sunMinutes;
    }
    
    // Zapisz do yesterday.csv
    saveYesterdayData();
    
    esp_task_wdt_reset();
    
    // 2. Archiwizuj do daily.csv
    archiveTodayToDaily();
    
    esp_task_wdt_reset();
    
    // 3. Reset flag raportów
    preferences.begin("pv-reports", false);
    preferences.putBool("morning", false);
    preferences.putBool("afternoon", false);
    preferences.putBool("evening", false);
    preferences.putInt("reportDay", currentDay);
    preferences.end();
    
    morningReportSent = false;
    afternoonReportSent = false;
    eveningReportSent = false;
    
    esp_task_wdt_reset();
    
    // 4. Reset statystyk dziennych
    resetDailyStats();
    
    esp_task_wdt_reset();
    
    // 5. ✅ Baseline - ustawi się rano przy pierwszym odczycie
    energyAtDayStart = 0;
    
    preferences.begin("pv-energy", false);
    preferences.putUInt("dayStart", 0);
    preferences.putInt("dayStartDay", currentDay);
    preferences.end();
    
    Serial.println("   ⏳ Baseline will be set at sunrise");
    
    // 6. Aktualizuj dzień
    lastReportDay = currentDay;
    
    Serial.println("✅ ROLLOVER COMPLETE\n");
    logMessage("Day rollover complete");
    
    esp_task_wdt_reset();
    return;  // Wyjdź - nie wysyłaj raportów w tym samym cyklu
  }
  
  // Jeśli pierwszy run, ustaw na dzisiaj
  if (lastReportDay == -1) {
    lastReportDay = currentDay;
    
    preferences.begin("pv-reports", false);
    preferences.putInt("reportDay", currentDay);
    preferences.end();
    
    Serial.printf("📅 First run - setting lastReportDay = %d\n", currentDay);
  }

  esp_task_wdt_reset();

  // ═══════════════════════════════════════════════════════════════════
  // 🌅 RAPORT PORANNY (05:00-05:01) - OKNO 1 MINUTA!
  // ═══════════════════════════════════════════════════════════════════
  if (currentHour == MORNING_REPORT_HOUR && currentMin < 2 && !morningReportSent) {
    
    Serial.println("\n🌅 RAPORT PORANNY - START");
    
    // ✅✅✅ NATYCHMIAST ustaw flagę I zapisz do preferences!
    morningReportSent = true;
    
    preferences.begin("pv-reports", false);
    preferences.putBool("morning", true);
    preferences.putInt("reportDay", currentDay);  // ✅ ZAWSZE zapisuj reportDay!
    preferences.end();
    
    Serial.println("   ✅ Flag set and saved to preferences");
    
    esp_task_wdt_reset();
    
    // Teraz dopiero przygotuj dane i wyślij
    loadYesterdayData();
    esp_task_wdt_reset();
    
    updateWeatherData();
    esp_task_wdt_reset();
    
    bool sent = generateAndSendReport(REPORT_TYPE_MORNING);
    
    if (sent) {
      Serial.println("✅ RAPORT PORANNY WYSŁANY\n");
      logMessage("Morning report sent");
    } else {
      Serial.println("❌ RAPORT PORANNY FAILED (flag already set - no retry)\n");
      logError("Morning report send failed", 2);
    }
    
    esp_task_wdt_reset();
    return;  // ✅ Wyjdź z funkcji
  }

  // ═══════════════════════════════════════════════════════════════════
  // ☀️ RAPORT POPOŁUDNIOWY (15:00-15:01) - OKNO 1 MINUTA!
  // ═══════════════════════════════════════════════════════════════════
  if (currentHour == AFTERNOON_REPORT_HOUR && currentMin < 2 && !afternoonReportSent) {
    
    Serial.println("\n☀️ RAPORT POPOŁUDNIOWY - START");
    
    // ✅✅✅ NATYCHMIAST ustaw flagę I zapisz do preferences!
    afternoonReportSent = true;
    
    preferences.begin("pv-reports", false);
    preferences.putBool("afternoon", true);
    preferences.putInt("reportDay", currentDay);  // ✅ ZAWSZE zapisuj reportDay!
    preferences.end();
    
    Serial.println("   ✅ Flag set and saved to preferences");
    
    esp_task_wdt_reset();
    
    readInverterData();
    esp_task_wdt_reset();
    
    updateWeatherData();
    esp_task_wdt_reset();
    
    bool sent = generateAndSendReport(REPORT_TYPE_AFTERNOON);
    
    if (sent) {
      Serial.println("✅ RAPORT POPOŁUDNIOWY WYSŁANY\n");
      logMessage("Afternoon report sent");
    } else {
      Serial.println("❌ RAPORT POPOŁUDNIOWY FAILED (flag already set - no retry)\n");
      logError("Afternoon report send failed", 2);
    }
    
    esp_task_wdt_reset();
    return;
  }

  // ═══════════════════════════════════════════════════════════════════
  // 🌙 RAPORT WIECZORNY (20:00-20:01) - OKNO 1 MINUTA!
  // ═══════════════════════════════════════════════════════════════════
  if (currentHour == EVENING_REPORT_HOUR && currentMin < 2 && !eveningReportSent) {
    
    Serial.println("\n🌙 RAPORT WIECZORNY - START");
    
    // ✅✅✅ NATYCHMIAST ustaw flagę I zapisz do preferences!
    eveningReportSent = true;
    
    preferences.begin("pv-reports", false);
    preferences.putBool("evening", true);
    preferences.putInt("reportDay", currentDay);  // ✅ ZAWSZE zapisuj reportDay!
    preferences.end();
    
    Serial.println("   ✅ Flag set and saved to preferences");
    
    esp_task_wdt_reset();
    
    readInverterData();
    esp_task_wdt_reset();
    
    updateDailyStats();
    esp_task_wdt_reset();
    
    bool sent = generateAndSendReport(REPORT_TYPE_EVENING);
    
    if (sent) {
      Serial.println("✅ RAPORT WIECZORNY WYSŁANY\n");
      logMessage("Evening report sent");
    } else {
      Serial.println("❌ RAPORT WIECZORNY FAILED (flag already set - no retry)\n");
      logError("Evening report send failed", 2);
    }
    
    esp_task_wdt_reset();
    return;
  }
}

bool generateAndSendReport(ReportType type) {  // ✅ Zmień void → bool
  String subject, body;
  
  esp_task_wdt_reset();
  Serial.printf("📧 Generating report type: %d\n", type);
  Serial.println("🔄 Resetting watchdog before report generation...");
  cleanupMemory();
  switch (type) {
    case REPORT_TYPE_STARTUP:
      subject = "🚀 PV System - Startup";
      body = generateStartupReport();
      break;
    case REPORT_TYPE_MORNING:
      subject = "☀️ Raport poranny - " + String(getDateStamp());
      body = generateMorningReport();
      break;
    case REPORT_TYPE_AFTERNOON:
      subject = "☀️ Raport południowy - " + String(getDateStamp());
      body = generateAfternoonReport();
      break;
    case REPORT_TYPE_EVENING:
      subject = "🌙 Raport wieczorny - " + String(getDateStamp());
      body = generateEveningReport();
      break;
    case REPORT_TYPE_MANUAL:
      subject = "📊 Raport manualny - " + String(getTimestamp());
      body = generateManualReport();
      break;
    default:
      Serial.println("❌ Unknown report type!");
      return false;  // ✅ Zwróć false
  }
  
  esp_task_wdt_reset();
  
  Serial.printf("Subject: %s\n", subject.c_str());
  Serial.printf("Body length: %d\n", body.length());
  
  cleanupMemory();
  esp_task_wdt_reset();
  
  bool result = sendEmailReport(subject.c_str(), body.c_str());
  
  subject = "";
  body = "";
  cleanupMemory();

  if (result) {
    Serial.println("✅ Report sent successfully!");
  } else {
    Serial.println("❌ Report send failed!");
  }
  
  return result;  // ✅ Zwróć wynik
}

// === SETTINGS ===
void saveControlSettings() {
  preferences.begin("pv-control", false);
  preferences.putBool("heating", control.heatingEnabled);
  preferences.putUShort("exportLimit", control.exportLimit);
  preferences.putBool("autoMode", control.autoMode);
  preferences.end();
}

void loadControlSettings() {
  preferences.begin("pv-control", true);
  control.heatingEnabled = preferences.getBool("heating", false);
  control.exportLimit = preferences.getUShort("exportLimit", 1000);
  control.autoMode = preferences.getBool("autoMode", true);
  preferences.end();
}

// ═══════════════════════════════════════════════════════════════════
// SERIAL COMMANDS - NON-BLOCKING VERSION
// ═══════════════════════════════════════════════════════════════════
static String serialBuffer = "";  // Bufor globalny (static)

void handleSerialCommands() {
  // Czytaj wszystkie dostępne znaki (NON-BLOCKING!)
  while (Serial.available() > 0) {
    char c = Serial.read();
    
    // Enter = wykonaj komendę
    if (c == '\n' || c == '\r') {
      if (serialBuffer.length() > 0) {
        serialBuffer.trim();
        
        // Zachowaj oryginalną komendę do wyświetlenia
        String originalCmd = serialBuffer;
        
        // Konwertuj na wielkie litery do porównań
        String cmd = serialBuffer;
        cmd.toUpperCase();
        
        Serial.printf("\n🔹 Command: %s\n", originalCmd.c_str());
        
        // Przetwórz komendę
        processSerialCommand(cmd, originalCmd);
        
        serialBuffer = "";  // Wyczyść bufor
      }
    } 
    // Backspace
    else if (c == 8 || c == 127) {
      if (serialBuffer.length() > 0) {
        serialBuffer.remove(serialBuffer.length() - 1);
      }
    }
    // Normalny znak - dodaj do bufora
    else if (isPrintable(c)) {
      if (serialBuffer.length() < 64) {  // Limit długości
        serialBuffer += c;
      }
    }
  }
}

// ═══════════════════════════════════════════════════════════════════
// PROCESS SERIAL COMMAND - Osobna funkcja dla czytelności
// ═══════════════════════════════════════════════════════════════════
void processSerialCommand(String cmd, String originalCmd) {
  esp_task_wdt_reset();  // Reset watchdog przed wykonaniem komendy
  
  // ===== SYSTEM COMMANDS =====
  
  if (cmd == "STATUS") {
    Serial.println("\n╔════════════════════════════════════════════╗");
    Serial.println("║           SYSTEM STATUS                   ║");
    Serial.println("╚════════════════════════════════════════════╝\n");
    
    time_t now = time(nullptr);
    Serial.printf("📅 Time:       %s\n", getTimestamp());
    Serial.printf("⏱️  Uptime:     %lu seconds (%ld hours)\n\n", millis()/1000, millis()/3600000);
    
    Serial.println("📡 NETWORK:");
    Serial.printf("├─ WiFi SSID:   %s\n", cred.wifiSSID.c_str());
    Serial.printf("├─ IP Address:  %s\n", WiFi.localIP().toString().c_str());
    Serial.printf("├─ Signal:      %d dBm\n", WiFi.RSSI());
    Serial.printf("├─ MQTT:        %s\n", mqttClient.connected() ? "✅ Connected" : "❌ Disconnected");
    Serial.printf("└─ ThingSpeak:  ✅ Ready\n\n");
    
    Serial.println("💾 STORAGE:");
    Serial.printf("├─ SD Card:     %s\n", sdOk ? "✅ OK" : "❌ Not Ready");
    if (sdOk) {
      uint64_t cardSize = SD.cardSize() / (1024 * 1024);
      uint64_t usedSize = SD.usedBytes() / (1024 * 1024);
      Serial.printf("├─ Total:       %llu MB\n", cardSize);
      Serial.printf("├─ Used:        %llu MB (%.1f%%)\n", usedSize, (usedSize*100.0)/cardSize);
      Serial.printf("└─ Free:        %llu MB\n", cardSize - usedSize);
    }
    Serial.println();
    
    Serial.println("💻 HARDWARE:");
    Serial.printf("├─ CPU Temp:    %d°C\n", (int)(temperatureRead()));
    Serial.printf("├─ Free RAM:    %u bytes (%.1f kB)\n", ESP.getFreeHeap(), ESP.getFreeHeap()/1024.0);
    Serial.printf("└─ Flash:       %u bytes\n\n", ESP.getFlashChipSize());
    
    Serial.println("⚙️  SENSORS:");
    Serial.printf("├─ Inverter:    %s\n", inverter.isValid ? "✅ Online" : "❌ Offline");
    if (inverter.isValid) {
      Serial.printf("├─ Model:       %s\n", inverter.model.c_str());
      Serial.printf("└─ Last read:   %lds ago\n", (time(nullptr) - inverter.lastRead));
    }
    Serial.printf("├─ Battery:     %s\n", battery.connected ? "✅ Connected" : "❌ Not connected");
    Serial.printf("└─ EV Charger:  %s\n\n", evCharger.carConnected ? "✅ Active" : "❌ Idle");
    
    Serial.println("🔔 ALERTS:");
    Serial.printf("├─ Total errors: %d\n", sysStatus.errorCount);
    Serial.printf("├─ Inv offline:  %s\n", alerts.inverterOffline ? "⚠️  YES" : "✅ No");
    Serial.printf("├─ Low prod:     %s\n", alerts.lowProduction ? "⚠️  YES" : "✅ No");
    Serial.printf("├─ Overtemp:     %s\n", alerts.overTemperature ? "⚠️  YES" : "✅ No");
    Serial.printf("├─ Battery low:  %s\n", alerts.batteryLow ? "⚠️  YES" : "✅ No");
    Serial.printf("└─ Panel dirty:  %s\n\n", alerts.panelDirty ? "⚠️  YES" : "✅ No");
    
    Serial.println("╚════════════════════════════════════════════╝\n");
    
  } else if (cmd == "WEATHER") {
    Serial.println("\n╔════════════════════════════════════════════╗");
    Serial.println("║         WEATHER & RADIATION               ║");
    Serial.println("╚════════════════════════════════════════════╝\n");
    
    Serial.println("🌡️  CURRENT CONDITIONS:");
    Serial.printf("├─ Temperature:     %.1f°C (feels like %.1f°C)\n", solar.temp, solar.feelsLike);
    Serial.printf("├─ Humidity:        %u%%\n", solar.humidity);
    Serial.printf("├─ Dew Point:       %.1f°C\n", solar.dewPoint);
    Serial.printf("├─ Pressure:        %u hPa\n", solar.pressure);
    Serial.printf("├─ Visibility:      %.2f km\n", solar.visibility / 1000.0);
    Serial.printf("└─ UV Index:        %.1f\n\n", solar.uvi);
    
    Serial.println("☁️  CLOUDS & WIND:");
    Serial.printf("├─ Cloud cover:     %u%%\n", solar.clouds);
    Serial.printf("├─ Wind speed:      %.1f m/s\n", solar.windSpeed);
    Serial.printf("├─ Wind direction:  %u°\n", solar.windDeg);
    Serial.printf("└─ Air quality:     %.1f\n\n", solar.airQuality);
    
    Serial.println("☀️  SOLAR METRICS:");
    Serial.printf("├─ Sunrise:         %s\n", formatTime(solar.sunrise).c_str());
    Serial.printf("├─ Sunset:          %s\n", formatTime(solar.sunset).c_str());
    Serial.printf("├─ Day length:      %u min (%uh %umin)\n", solar.dayMinutes, solar.dayMinutes/60, solar.dayMinutes%60);
    Serial.printf("├─ Sun angle:       %.1f°\n", solar.sunAngle);
    Serial.printf("├─ Radiation:       %.0f W/m²\n", solar.radiation);
    Serial.printf("└─ Daytime:         %s\n\n", isDaytime() ? "✅ YES" : "❌ NO");
    
    Serial.println("📊 PV POTENTIAL:");
    Serial.printf("├─ Current score:   %u%%\n", pv.currentScore);
    Serial.printf("├─ Forecast score:  %u%%\n", pv.forecastScore);
    Serial.printf("├─ Real efficiency: %.1f%%\n", pv.realEfficiency);
    Serial.printf("├─ Optimal:         %s\n", pv.isOptimal ? "✅ YES" : "❌ NO");
    Serial.printf("└─ Panel needs clean: %s\n\n", pv.needsCleaning ? "⚠️  YES" : "✅ NO");
    
    Serial.println("╚════════════════════════════════════════════╝\n");
    
  } else if (cmd == "INVERTER") {
    Serial.println("\n╔════════════════════════════════════════════╗");
    Serial.println("║         INVERTER DATA (MODBUS)            ║");
    Serial.println("╚════════════════════════════════════════════╝\n");
    
    if (inverter.isValid) {
      Serial.println("✅ INVERTER ONLINE\n");
      
      Serial.println("📋 DEVICE INFO:");
      Serial.printf("├─ Manufacturer:    %s\n", inverter.manufacturer.c_str());
      Serial.printf("├─ Model:           %s\n", inverter.model.c_str());
      Serial.printf("├─ Serial:          %s\n", inverter.serialNumber.c_str());
      Serial.printf("├─ Version:         %s\n", inverter.version.c_str());
      Serial.printf("└─ Last read:       %lds ago\n\n", (time(nullptr) - inverter.lastRead));
      
      Serial.println("⚡ AC OUTPUT:");
      Serial.printf("├─ Power:           %.0f W\n", inverter.acPower);
      Serial.printf("├─ Voltage A:       %.1f V\n", inverter.acVoltageA);
      Serial.printf("├─ Current A:       %.2f A\n", inverter.acCurrentA);
      Serial.printf("├─ Frequency:       %.1f Hz\n", inverter.frequency);
      Serial.printf("└─ Power factor:    %.3f\n\n", inverter.powerFactor);
      
      Serial.println("🔌 DC INPUT:");
      Serial.printf("├─ Power:           %.0f W\n", inverter.dcPower);
      Serial.printf("├─ Voltage:         %.1f V\n", inverter.dcVoltage);
      Serial.printf("├─ Current:         %.2f A\n", inverter.dcCurrent);
      Serial.printf("└─ Temperature:     %.1f°C\n\n", inverter.temperature);
      
      Serial.println("📊 EFFICIENCY:");
      Serial.printf("├─ Efficiency:      %.1f%%\n", inverter.efficiency);
      Serial.printf("└─ Performance:     %.1f%%\n\n", inverter.performanceRatio);
      
      Serial.println("⚙️  ENERGY COUNTERS:");
      Serial.printf("├─ Total energy:    %u Wh (%.3f kWh)\n", inverter.totalEnergy, inverter.totalEnergy/1000.0);
      Serial.printf("├─ Daily energy:    %u Wh (%.3f kWh)\n", inverter.dailyEnergy, inverter.dailyEnergy/1000.0);
      Serial.printf("└─ Status:          %s\n\n", getInverterStatusString(inverter.status).c_str());
      
    } else {
      Serial.println("❌ INVERTER OFFLINE\n");
      Serial.println("⏳ Waiting for connection...\n");
    }
    
    Serial.println("╚════════════════════════════════════════════╝\n");

  } else if (cmd == "DAILY") {
    Serial.println("\n╔════════════════════════════════════════════╗");
    Serial.println("║       TODAY & YESTERDAY STATS              ║");
    Serial.println("╚════════════════════════════════════════════╝\n");
    
    Serial.println("📊 TODAY (CURRENT):");
    Serial.printf("├─ Production:      %.3f kWh\n", daily.totalProductionToday);
    Serial.printf("├─ Peak power:      %.0f W\n", daily.peakPowerToday);
    Serial.printf("├─ Avg efficiency:  %.1f%%\n", daily.avgEfficiency);
    Serial.printf("├─ Earnings:        %.2f PLN\n", daily.earnedToday);
    Serial.printf("├─ CO2 saved:       %.2f kg\n", daily.savedCO2);
    Serial.printf("├─ Temperature:     %.1f - %.1f °C\n", daily.minTemp, daily.maxTemp);
    Serial.printf("├─ Sun minutes:     %u min\n", daily.sunMinutes);
    Serial.printf("├─ Avg PV score:    %u%%\n", daily.avgPVScore);
    Serial.printf("└─ Samples:         %u\n\n", daily.samples);
    
    Serial.println("📈 YESTERDAY:");
    Serial.printf("├─ Production:      %.3f kWh\n", daily.yesterdayProduction);
    Serial.printf("├─ Earnings:        %.2f PLN\n", daily.yesterdayEarned);
    Serial.printf("├─ Peak power:      %.0f W\n", daily.yesterdayMaxPower);
    Serial.printf("└─ Sun minutes:     %u min\n\n", daily.yesterdaySunMinutes);
    
    Serial.println("╚════════════════════════════════════════════╝\n");

  } else if (cmd == "REPORTS") {
    Serial.println("\n╔════════════════════════════════════════╗");
    Serial.println("║ 📊 STATUS RAPORTÓW                     ║");
    Serial.println("╚════════════════════════════════════════╝");
    
    time_t now = time(nullptr);
    struct tm* t = localtime(&now);
    
    Serial.printf("\nAktualna godzina: %02d:%02d\n", t->tm_hour, t->tm_min);
    Serial.printf("Dzień: %d\n\n", t->tm_mday);
    
    Serial.printf("🌅 Raport poranny (05:00): %s\n", 
                  morningReportSent ? "✅ WYSŁANY" : "⏳ Oczekuje");
    Serial.printf("☀️ Raport popołudniowy (15:00): %s\n", 
                  afternoonReportSent ? "✅ WYSŁANY" : "⏳ Oczekuje");
    Serial.printf("🌙 Raport wieczorny (20:00): %s\n", 
                  eveningReportSent ? "✅ WYSŁANY" : "⏳ Oczekuje");
    Serial.printf("\nOstatni raport z dnia: %d\n\n", lastReportDay);

  } else if (cmd == "SEND_MORNING") {
    Serial.println("\n🌅 Wymuszam raport poranny...");
    esp_task_wdt_reset();
    loadYesterdayData();
    delay(500);
    esp_task_wdt_reset();
    updateWeatherData();
    delay(1500);
    esp_task_wdt_reset();
    generateAndSendReport(REPORT_TYPE_MORNING);
    Serial.println("✅ Raport wysłany!\n");
    
  } else if (cmd == "SEND_AFTERNOON") {
    Serial.println("\n☀️ Wymuszam raport popołudniowy...");
    esp_task_wdt_reset();
    readInverterData();
    delay(500);
    esp_task_wdt_reset();
    updateWeatherData();
    delay(1500);
    esp_task_wdt_reset();
    generateAndSendReport(REPORT_TYPE_AFTERNOON);
    Serial.println("✅ Raport wysłany!\n");
    
  } else if (cmd == "SEND_EVENING") {
    Serial.println("\n🌙 Wymuszam raport wieczorny...");
    esp_task_wdt_reset();
    readInverterData();
    delay(500);
    esp_task_wdt_reset();
    saveDailySummary();
    esp_task_wdt_reset();
    updateDailyStats();
    esp_task_wdt_reset();
    generateAndSendReport(REPORT_TYPE_EVENING);
    Serial.println("✅ Raport wysłany!\n");

  } else if (cmd.startsWith("SET_DAILY ")) {
    // ✅ POPRAWKA: Użyj oryginalnej komendy do pobrania wartości
    String valueStr = originalCmd.substring(10);
    valueStr.trim();
    float appDaily = valueStr.toFloat();
    
    if (appDaily < 0.001 || appDaily > 100) {
      Serial.println("\n❌ Invalid value! Use: SET_DAILY <kWh>");
      Serial.println("   Example: SET_DAILY 2.92\n");
      return;
    }
    
    Serial.println("\n╔════════════════════════════════════════════╗");
    Serial.println("║   SYNC WITH SOLAREDGE APP                  ║");
    Serial.println("╚════════════════════════════════════════════╝\n");
    
    uint32_t appDailyWh = (uint32_t)(appDaily * 1000);
    uint32_t newBaseline = inverter.totalEnergy - appDailyWh;
    
    energyAtDayStart = newBaseline;
    inverter.dailyEnergy = appDailyWh;
    daily.totalProductionToday = appDaily;
    
    time_t nowTime = time(nullptr);
    struct tm* nowTm = localtime(&nowTime);
    
    preferences.begin("pv-energy", false);
    preferences.putUInt("dayStart", energyAtDayStart);
    preferences.putInt("dayStartDay", nowTm->tm_mday);
    preferences.end();
    
    saveBaselineToSD();
    
    Serial.printf("✅ BASELINE SET to %.3f kWh!\n\n", appDaily);
    
  } else if (cmd == "SHOW_BASELINE") {
    Serial.println("\n╔════════════════════════════════════════════╗");
    Serial.println("║   ENERGY BASELINE STATUS                   ║");
    Serial.println("╚════════════════════════════════════════════╝\n");
    
    Serial.printf("📊 Current Status:\n");
    Serial.printf("├─ inverter.totalEnergy:    %u Wh (%.3f kWh)\n", 
                  inverter.totalEnergy, inverter.totalEnergy/1000.0);
    Serial.printf("├─ energyAtDayStart:        %u Wh (%.3f kWh)\n", 
                  energyAtDayStart, energyAtDayStart/1000.0);
    Serial.printf("└─ daily.totalProductionToday: %.3f kWh\n\n", 
                  daily.totalProductionToday);
    
    Serial.println("╚════════════════════════════════════════════╝\n");

  } else if (cmd == "RESTART" || cmd == "REBOOT") {
    Serial.println("\n⚠️  RESTARTING ESP32 IN 5 SECONDS...\n");
    for (int i = 5; i > 0; i--) {
      Serial.printf("   %d...\n", i);
      delay(1000);
      esp_task_wdt_reset();
    }
    Serial.println("\n🔌 RESTARTING NOW!\n");
    ESP.restart();

  } else if (cmd == "FIX_DAILY") {
    Serial.println("\n🔧 Fixing daily.csv - recalculating sun_mins...");
    
    if (!sdOk || !SD.exists("/data/daily.csv")) {
      Serial.println("❌ File not found!");
      return;
    }
    
    // Wczytaj wszystkie wpisy
    std::vector<String> lines;
    File f = SD.open("/data/daily.csv", FILE_READ);
    String header = f.readStringUntil('\n');
    
    while (f.available()) {
      String line = f.readStringUntil('\n');
      line.trim();
      if (line.length() > 10 && !line.startsWith("date")) {
        lines.push_back(line);
      }
    }
    f.close();
    
    // Backup
    SD.remove("/data/daily.csv.old");
    SD.rename("/data/daily.csv", "/data/daily.csv.old");
    
    // Przepisz z szacowaniem sun_mins
    File out = SD.open("/data/daily.csv", FILE_WRITE);
    out.println(header);
    
    for (auto& line : lines) {
      // Parsuj: date,sun_mins,avg_pv,peak_power,total_kwh,...
      int idx[9];
      idx[0] = -1;
      for (int i = 1; i <= 8; i++) {
        idx[i] = line.indexOf(',', idx[i-1] + 1);
      }
      
      String date = line.substring(0, idx[1]);
      uint16_t oldSunMins = line.substring(idx[1] + 1, idx[2]).toInt();
      float production = line.substring(idx[4] + 1, idx[5]).toFloat();
      
      // Szacuj sun_mins z produkcji
      uint16_t estimatedMins = 0;
      if (production > 0.1) {
        float sunHours = production / (8.0 * 0.5);
        estimatedMins = sunHours * 60;
      }
      
      uint16_t newSunMins = max(oldSunMins, estimatedMins);
      
      String newLine = date + "," + String(newSunMins);
      newLine += line.substring(idx[2]);
      
      out.println(newLine);
      
      if (newSunMins != oldSunMins) {
        Serial.printf("   📝 %s: %u → %u min (%.2f kWh)\n", 
                      date.c_str(), oldSunMins, newSunMins, production);
      }
    }
    
    out.close();
    Serial.println("   ✅ Fixed! Backup: daily.csv.old\n");
    
  } else if (cmd == "SHOW_DAILY") {
    showDailyCSV();
    
  } else if (cmd == "SHOW_ERRORS") {
    showErrorLog();
    
  } else if (cmd == "SHOW_YESTERDAY") {
    showYesterdayCSV();
    
  } else if (cmd == "LIST_FILES") {
    listAllFiles();
    
  } else if (cmd == "CLEAN_DAILY") {
    Serial.println("\n🧹 Cleaning duplicates from daily.csv...");
    
    if (!sdOk || !SD.exists("/data/daily.csv")) {
      Serial.println("❌ File not found!");
      return;
    }
    
    std::map<String, String> uniqueEntries;
    
    File f = SD.open("/data/daily.csv", FILE_READ);
    String header = f.readStringUntil('\n');
    
    while (f.available()) {
      String line = f.readStringUntil('\n');
      line.trim();
      
      if (line.length() > 10 && !line.startsWith("date")) {
        String date = line.substring(0, 10);
        
        if (!uniqueEntries.count(date)) {
          uniqueEntries[date] = line;
        } else {
          Serial.printf("   🗑️ Removing duplicate: %s\n", date.c_str());
        }
      }
    }
    f.close();
    
    SD.remove("/data/daily.csv.bak");
    SD.rename("/data/daily.csv", "/data/daily.csv.bak");
    
    File out = SD.open("/data/daily.csv", FILE_WRITE);
    out.println(header);
    
    for (auto& entry : uniqueEntries) {
      out.println(entry.second);
    }
    out.close();
    
    Serial.printf("   ✅ Cleaned! %d unique entries saved\n", uniqueEntries.size());
    Serial.println("   💾 Backup: daily.csv.bak\n");

  } else if (cmd == "MEMORY" || cmd == "RAM" || cmd == "MEM") {
    Serial.println("\n╔════════════════════════════════════════════╗");
    Serial.println("║         MEMORY STATUS                      ║");
    Serial.println("╚════════════════════════════════════════════╝\n");
    
    Serial.printf("🧠 Free heap:     %u bytes (%.1f kB)\n", 
                  ESP.getFreeHeap(), ESP.getFreeHeap()/1024.0);
    Serial.printf("📦 Max block:     %u bytes (%.1f kB)\n", 
                  ESP.getMaxAllocHeap(), ESP.getMaxAllocHeap()/1024.0);
    Serial.printf("📊 Min free ever: %u bytes (%.1f kB)\n", 
                  ESP.getMinFreeHeap(), ESP.getMinFreeHeap()/1024.0);
    Serial.printf("💾 PSRAM:         %u bytes\n", ESP.getPsramSize());
    Serial.println();

    } else if (cmd == "DIAGNOSE" || cmd == "DIAG") {
    Serial.println("\n╔════════════════════════════════════════════╗");
    Serial.println("║   🔬 SYSTEM DIAGNOSTICS                    ║");
    Serial.println("╚════════════════════════════════════════════╝\n");
    
    esp_task_wdt_reset();
    
    // === REBOOT HISTORY ===
    Serial.println("🔄 REBOOT ANALYSIS:");
    preferences.begin("pv-startup", true);
    unsigned long lastReboot = preferences.getULong("lastReboot", 0);
    preferences.end();
    
    if (lastReboot > 0) {
      time_t rebootTime = (time_t)lastReboot;
      struct tm* rt = localtime(&rebootTime);
      Serial.printf("├─ Last startup email: %04d-%02d-%02d %02d:%02d:%02d\n",
                    rt->tm_year + 1900, rt->tm_mon + 1, rt->tm_mday,
                    rt->tm_hour, rt->tm_min, rt->tm_sec);
      
      time_t now = time(nullptr);
      long uptimeSeconds = now - rebootTime;
      Serial.printf("├─ Uptime since then: %ld seconds (%.1f hours)\n", 
                    uptimeSeconds, uptimeSeconds / 3600.0);
    }
    
    Serial.printf("├─ Current uptime: %lu ms (%.1f hours)\n", 
                  millis(), millis() / 3600000.0);
    Serial.printf("└─ Total errors: %d\n\n", sysStatus.errorCount);
    
    esp_task_wdt_reset();
    
    // === MEMORY STATUS ===
    Serial.println("🧠 MEMORY:");
    Serial.printf("├─ Free heap: %u bytes (%.1f kB)\n", 
                  ESP.getFreeHeap(), ESP.getFreeHeap() / 1024.0);
    Serial.printf("├─ Min free ever: %u bytes (%.1f kB)\n", 
                  ESP.getMinFreeHeap(), ESP.getMinFreeHeap() / 1024.0);
    Serial.printf("├─ Max alloc block: %u bytes (%.1f kB)\n", 
                  ESP.getMaxAllocHeap(), ESP.getMaxAllocHeap() / 1024.0);
    
    if (ESP.getFreeHeap() < 50000) {
      Serial.println("│  ⚠️  WARNING: Low memory!");
    }
    if (ESP.getMinFreeHeap() < 30000) {
      Serial.println("│  ⚠️  WARNING: Memory dropped very low!");
    }
    Serial.println();
    
    esp_task_wdt_reset();
    
    // === REPORT FLAGS ===
    Serial.println("📧 REPORT FLAGS:");
    preferences.begin("pv-reports", true);
    int savedDay = preferences.getInt("reportDay", -1);
    bool savedMorning = preferences.getBool("morning", false);
    bool savedAfternoon = preferences.getBool("afternoon", false);
    bool savedEvening = preferences.getBool("evening", false);
    preferences.end();
    
    time_t now = time(nullptr);
    struct tm* t = localtime(&now);
    
    Serial.printf("├─ Current day: %d\n", t->tm_mday);
    Serial.printf("├─ Saved reportDay: %d %s\n", savedDay, 
                  (savedDay == t->tm_mday) ? "✅" : "❌ MISMATCH!");
    Serial.printf("├─ RAM flags: M=%d A=%d E=%d\n", 
                  morningReportSent, afternoonReportSent, eveningReportSent);
    Serial.printf("└─ Saved flags: M=%d A=%d E=%d\n\n", 
                  savedMorning, savedAfternoon, savedEvening);
    
    if (savedDay != t->tm_mday) {
      Serial.println("   ⚠️  reportDay MISMATCH - run RESET_FLAGS!\n");
    }
    
    esp_task_wdt_reset();
    
    // === ERROR LOG (FAST - only last 10 lines) ===
    Serial.println("📋 LAST 10 ERRORS:");
    if (sdOk && SD.exists("/logs/errors.log")) {
      File f = SD.open("/logs/errors.log", FILE_READ);
      if (f) {
        size_t fileSize = f.size();
        Serial.printf("   (file size: %d bytes)\n", fileSize);
        
        // ✅ Jeśli plik > 50KB, czytaj tylko ostatnie 50KB
        if (fileSize > 50000) {
          f.seek(fileSize - 50000);
          f.readStringUntil('\n');  // Pomiń częściową linię
        }
        
        String lines[10];
        int count = 0;
        int lineNum = 0;
        
        while (f.available()) {
          String line = f.readStringUntil('\n');
          lineNum++;
          
          // ✅ Reset watchdog co 100 linii
          if (lineNum % 100 == 0) {
            esp_task_wdt_reset();
          }
          
          line.trim();
          if (line.length() > 10 && !line.startsWith("timestamp")) {
            lines[count % 10] = line;
            count++;
          }
        }
        f.close();
        
        esp_task_wdt_reset();
        
        if (count == 0) {
          Serial.println("├─ No errors recorded ✅\n");
        } else {
          int start = (count > 10) ? (count % 10) : 0;
          int total = min(count, 10);
          
          for (int i = 0; i < total; i++) {
            int idx = (start + i) % 10;
            Serial.printf("├─ %s\n", lines[idx].c_str());
          }
          Serial.printf("└─ Total: %d errors in file\n\n", count);
        }
      }
    } else {
      Serial.println("├─ Error log not available\n");
    }
    
    esp_task_wdt_reset();
    
    // === LOG FILES SIZE ===
    Serial.println("📁 LOG FILE SIZES:");
    if (sdOk) {
      if (SD.exists("/logs/errors.log")) {
        File f = SD.open("/logs/errors.log", FILE_READ);
        Serial.printf("├─ errors.log: %d bytes (%.1f KB)\n", f.size(), f.size()/1024.0);
        if (f.size() > 500000) Serial.println("│  ⚠️  Consider: CLEAR_ERRORS");
        f.close();
      }
      if (SD.exists("/logs/system.log")) {
        File f = SD.open("/logs/system.log", FILE_READ);
        Serial.printf("├─ system.log: %d bytes (%.1f KB)\n", f.size(), f.size()/1024.0);
        if (f.size() > 1000000) Serial.println("│  ⚠️  Consider: CLEAR_LOGS");
        f.close();
      }
    }
    Serial.println();
    
    esp_task_wdt_reset();
    
    // === WATCHDOG STATUS ===
    Serial.println("🐕 WATCHDOG:");
    Serial.printf("├─ Timeout: %d seconds\n", WDT_TIMEOUT);
    Serial.printf("└─ Status: Active ✅\n\n");
    
    // === RECOMMENDATIONS ===
    Serial.println("💡 RECOMMENDATIONS:");
    Serial.println("├─ CLEAR_ERRORS - Clear error log");
    Serial.println("├─ CLEAR_LOGS   - Clear system log");
    Serial.println("├─ RESET_FLAGS  - Fix report flag mismatch");
    Serial.println("└─ SHOW_ERRORS  - View recent errors\n");

    } else if (cmd == "CLEAR_ERRORS") {
    Serial.println("\n🗑️ Clearing error log...");
    
    if (sdOk) {
      // Backup last 20 entries
      if (SD.exists("/logs/errors.log")) {
        File f = SD.open("/logs/errors.log", FILE_READ);
        size_t oldSize = f.size();
        
        // Czytaj ostatnie 20 linii
        String lastLines[20];
        int count = 0;
        
        // Przeskocz do ostatnich 10KB
        if (f.size() > 10000) {
          f.seek(f.size() - 10000);
          f.readStringUntil('\n');
        }
        
        while (f.available()) {
          String line = f.readStringUntil('\n');
          line.trim();
          if (line.length() > 5) {
            lastLines[count % 20] = line;
            count++;
          }
          esp_task_wdt_reset();
        }
        f.close();
        
        // Przepisz tylko ostatnie 20
        SD.remove("/logs/errors.log");
        File out = SD.open("/logs/errors.log", FILE_WRITE);
        out.println("timestamp,severity,message");
        
        int start = (count > 20) ? (count % 20) : 0;
        int total = min(count, 20);
        for (int i = 0; i < total; i++) {
          out.println(lastLines[(start + i) % 20]);
        }
        out.close();
        
        Serial.printf("✅ Cleared! %d bytes → kept last %d entries\n\n", oldSize, total);
      }
    } else {
      Serial.println("❌ SD Card not available\n");
    }
    
  } else if (cmd == "CLEAR_LOGS") {
    Serial.println("\n🗑️ Clearing system log...");
    
    if (sdOk) {
      if (SD.exists("/logs/system.log")) {
        File f = SD.open("/logs/system.log", FILE_READ);
        size_t oldSize = f.size();
        f.close();
        
        SD.remove("/logs/system.log");
        File out = SD.open("/logs/system.log", FILE_WRITE);
        out.println("timestamp,message");
        out.printf("%s,Log cleared by user\n", getTimestamp());
        out.close();
        
        Serial.printf("✅ Cleared! Was %d bytes (%.1f MB)\n\n", oldSize, oldSize/1048576.0);
      }
    } else {
      Serial.println("❌ SD Card not available\n");
    }
    
  } else if (cmd == "CLEAR_ALL_LOGS") {
    Serial.println("\n🗑️ Clearing ALL logs...");
    
    if (sdOk) {
      // Errors
      SD.remove("/logs/errors.log");
      File f = SD.open("/logs/errors.log", FILE_WRITE);
      f.println("timestamp,severity,message");
      f.close();
      
      // System
      SD.remove("/logs/system.log");
      f = SD.open("/logs/system.log", FILE_WRITE);
      f.println("timestamp,message");
      f.printf("%s,All logs cleared\n", getTimestamp());
      f.close();
      
      Serial.println("✅ All logs cleared!\n");
    } else {
      Serial.println("❌ SD Card not available\n");
    }
  
    } else if (cmd == "SHOW_RESTARTS" || cmd == "RESTARTS") {
    Serial.println("\n╔════════════════════════════════════════════╗");
    Serial.println("║   🔄 RESTART HISTORY                       ║");
    Serial.println("╚════════════════════════════════════════════╝\n");
    
    Serial.println("Reset codes: 1=Power, 3=SW, 5=WDT, 9=Brownout, 15=Panic\n");
    
    if (sdOk && SD.exists("/logs/restarts.log")) {
      File f = SD.open("/logs/restarts.log", FILE_READ);
      if (f) {
        int count = 0;
        while (f.available() && count < 30) {
          String line = f.readStringUntil('\n');
          if (line.length() > 0) {
            Serial.printf("[%d] %s\n", ++count, line.c_str());
          }
        }
        f.close();
        Serial.printf("\nTotal recorded: %d restarts\n\n", count);
      }
    } else {
      Serial.println("No restart log yet.\n");
    }

    } else if (cmd == "CLEANUP_SD") {
    Serial.println("\n🧹 Cleaning up SD card...");
    esp_task_wdt_reset();
    
    // Usuń stare logi
    if (SD.exists("/logs/system.log.old")) {
      SD.remove("/logs/system.log.old");
      Serial.println("├─ Deleted system.log.old");
    }
    if (SD.exists("/logs/errors.log.old")) {
      SD.remove("/logs/errors.log.old");
      Serial.println("├─ Deleted errors.log.old");
    }
    
    // Usuń pliki tymczasowe
    if (SD.exists("/data/.~lock.forecast.csv#")) {
      SD.remove("/data/.~lock.forecast.csv#");
      Serial.println("├─ Deleted lock file");
    }
    if (SD.exists("/log.txt")) {
      SD.remove("/log.txt");
      Serial.println("├─ Deleted old log.txt");
    }
    
    esp_task_wdt_reset();
    
    Serial.println("└─ ✅ Cleanup complete!");
    Serial.println("\n⚠️  Manually delete .Trash-1000 folder from SD card on PC\n");

  } else if (cmd == "FIX_DAILY_DATA") {
  Serial.println("\n🔧 Fixing invalid entries in daily.csv...");
  esp_task_wdt_reset();
  
  if (!sdOk || !SD.exists("/data/daily.csv")) {
    Serial.println("❌ File not found!");
    return;
  }
  
  std::vector<String> validLines;
  int removed = 0;
  int kept = 0;
  
  File f = SD.open("/data/daily.csv", FILE_READ);
  String header = f.readStringUntil('\n');
  header.trim();
  
  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    
    if (line.length() < 10) continue;
    
    esp_task_wdt_reset();
    
    // Parsuj production (kolumna 4: po 4 przecinkach)
    int commaCount = 0;
    int startIdx = 0;
    int endIdx = 0;
    
    for (int i = 0; i < line.length(); i++) {
      if (line.charAt(i) == ',') {
        commaCount++;
        if (commaCount == 4) startIdx = i + 1;
        if (commaCount == 5) { endIdx = i; break; }
      }
    }
    
    if (endIdx == 0) endIdx = line.length();
    
    float production = line.substring(startIdx, endIdx).toFloat();
    String date = line.substring(0, 10);
    
    // ✅ Walidacja: max 100 kWh/dzień dla 8kWp
    if (production > 100.0) {
      Serial.printf("   🗑️ REMOVING: %s = %.1f kWh (INVALID!)\n", 
                    date.c_str(), production);
      removed++;
    } else if (production < 0.01) {
      Serial.printf("   🗑️ REMOVING: %s = %.3f kWh (zero)\n", 
                    date.c_str(), production);
      removed++;
    } else {
      validLines.push_back(line);
      kept++;
      Serial.printf("   ✅ KEEPING:  %s = %.2f kWh\n", 
                    date.c_str(), production);
    }
  }
  f.close();
  
  esp_task_wdt_reset();
  
  if (removed == 0) {
    Serial.println("\n✅ No invalid entries found!");
    return;
  }
  
  // Backup i przepisz
  Serial.println("\n💾 Saving cleaned file...");
  
  SD.remove("/data/daily.csv.broken");
  SD.rename("/data/daily.csv", "/data/daily.csv.broken");
  
  File out = SD.open("/data/daily.csv", FILE_WRITE);
  out.println(header);
  for (auto& line : validLines) {
    out.println(line);
    esp_task_wdt_reset();
  }
  out.flush();
  out.close();
  
  Serial.printf("\n✅ FIXED!\n");
  Serial.printf("   Removed: %d invalid entries\n", removed);
  Serial.printf("   Kept: %d valid entries\n", kept);
  Serial.println("   Backup: /data/daily.csv.broken\n");

  } else if (cmd == "FIX_HISTORICAL_DATA") {
  Serial.println("\n🔧 Fixing historical data (estimating missing values)...");
  esp_task_wdt_reset();
  
  if (!sdOk || !SD.exists("/data/daily.csv")) {
    Serial.println("❌ File not found!");
    return;
  }
  
  std::vector<String> fixedLines;
  int fixed = 0;
  
  File f = SD.open("/data/daily.csv", FILE_READ);
  String header = f.readStringUntil('\n');
  header.trim();
  
  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    
    if (line.length() < 10) continue;
    
    esp_task_wdt_reset();
    
    // Parsuj linię
    // Format: date,sun_mins,avg_pv,peak_power,total_kwh,...
    int idx[9];
    idx[0] = line.indexOf(',');
    for (int i = 1; i < 9; i++) {
      idx[i] = line.indexOf(',', idx[i-1] + 1);
      if (idx[i] == -1) idx[i] = line.length();
    }
    
    String date = line.substring(0, idx[0]);
    uint16_t sunMins = line.substring(idx[0]+1, idx[1]).toInt();
    uint8_t avgPV = line.substring(idx[1]+1, idx[2]).toInt();
    float peakPower = line.substring(idx[2]+1, idx[3]).toFloat();
    float production = line.substring(idx[3]+1, idx[4]).toFloat();
    String rest = line.substring(idx[4]);  // earned,co2,import,export
    
    bool modified = false;
    
    // Oszacuj brakujące wartości
    if (production > 0.5) {
      if (sunMins == 0) {
        sunMins = (uint16_t)(production * 15);
        modified = true;
      }
      if (avgPV == 0) {
        avgPV = constrain((uint8_t)(production * 2), 10, 100);
        modified = true;
      }
      if (peakPower < 100) {
        peakPower = production * 200;
        modified = true;
      }
    }
    
    // Zbuduj nową linię
    String newLine = date + "," + 
                     String(sunMins) + "," + 
                     String(avgPV) + "," + 
                     String(peakPower, 1) + 
                     rest;
    
    fixedLines.push_back(newLine);
    
    if (modified) {
      Serial.printf("   📝 %s: sun=%u, pv=%u%%, peak=%.0f W\n",
                    date.c_str(), sunMins, avgPV, peakPower);
      fixed++;
    }
  }
  f.close();
  
  esp_task_wdt_reset();
  
  if (fixed == 0) {
    Serial.println("\n✅ No entries needed fixing!");
    return;
  }
  
  // Backup i przepisz
  SD.remove("/data/daily.csv.before_fix");
  SD.rename("/data/daily.csv", "/data/daily.csv.before_fix");
  
  File out = SD.open("/data/daily.csv", FILE_WRITE);
  out.println(header);
  for (auto& line : fixedLines) {
    out.println(line);
    esp_task_wdt_reset();
  }
  out.flush();
  out.close();
  
  Serial.printf("\n✅ Fixed %d entries!\n", fixed);
  Serial.println("   Backup: /data/daily.csv.before_fix\n");
    } else if (cmd == "DD") {
    Serial.println("\n📊 DAILY DATA:");
    Serial.printf("├─ Production: %.3f kWh\n", daily.totalProductionToday);
    Serial.printf("├─ Peak: %.0f W\n", daily.peakPowerToday);
    Serial.printf("├─ Sun: %u min\n", daily.sunMinutes);
    Serial.printf("├─ PV Score: %u%%\n", daily.avgPVScore);
    Serial.printf("└─ Baseline: %u Wh\n\n", energyAtDayStart);


    } else if (cmd == "PV") {
    Serial.println("\n📊 PV DIAGNOSTIC:");
    Serial.printf("├─ solar.sunAngle: %.1f°\n", solar.sunAngle);
    Serial.printf("├─ solar.radiation: %.0f W/m²\n", solar.radiation);
    Serial.printf("├─ solar.clouds: %u%%\n", solar.clouds);
    Serial.printf("├─ solar.sunrise: %s\n", formatTime(solar.sunrise).c_str());
    Serial.printf("├─ solar.sunset: %s\n", formatTime(solar.sunset).c_str());
    Serial.printf("├─ isDaytime(): %s\n", isDaytime() ? "YES" : "NO");
    Serial.printf("├─ pv.currentScore: %u%%\n", pv.currentScore);
    Serial.printf("├─ pv.isOptimal: %s\n", pv.isOptimal ? "YES" : "NO");
    Serial.printf("├─ inverter.acPower: %.0f W\n", inverter.acPower);
    Serial.printf("└─ daily.sunMinutes: %u\n\n", daily.sunMinutes);

  } else if (cmd == "DELETE_DAILY") {
    Serial.println("\n🗑️ Deleting daily.csv...");
    if (sdOk && SD.exists("/data/daily.csv")) {
      // Backup
      SD.rename("/data/daily.csv", "/data/daily.csv.broken");
      Serial.println("   ✅ Renamed to daily.csv.broken");
      Serial.println("   ✅ New file will be created on next save");
    } else {
      Serial.println("   ❌ File not found");
    }
    } else if (cmd == "TEST_WDT") {
    Serial.println("\n🧪 Testing potential WDT causes...");
    Serial.println("Each test should complete in < 10 seconds.\n");
    
    unsigned long start;
    
    // Test 1: Weather update
    Serial.print("1. Weather update... ");
    start = millis();
    esp_task_wdt_reset();
    updateWeatherData();
    Serial.printf("OK (%lu ms)\n", millis() - start);
    esp_task_wdt_reset();
    
    // Test 2: Inverter read
    Serial.print("2. Inverter read... ");
    start = millis();
    esp_task_wdt_reset();
    readInverterData();
    Serial.printf("OK (%lu ms)\n", millis() - start);
    esp_task_wdt_reset();
    
    // Test 3: Load history
    Serial.print("3. Load history (7 days)... ");
    start = millis();
    esp_task_wdt_reset();
    std::vector<DayData> hist = loadDailyHistory(7);
    Serial.printf("OK (%lu ms, %d entries)\n", millis() - start, hist.size());
    esp_task_wdt_reset();
    
    // Test 4: Analyze historical
    Serial.print("4. Analyze historical... ");
    start = millis();
    esp_task_wdt_reset();
    String analysis = analyzeHistoricalData();
    Serial.printf("OK (%lu ms)\n", millis() - start);
    esp_task_wdt_reset();
    
    // Test 5: Generate startup report
    Serial.print("5. Generate startup report... ");
    start = millis();
    esp_task_wdt_reset();
    String report = generateStartupReport();
    Serial.printf("OK (%lu ms, %d chars)\n", millis() - start, report.length());
    esp_task_wdt_reset();
    
    // Test 6: Save all data
    Serial.print("6. Save all data... ");
    start = millis();
    esp_task_wdt_reset();
    saveAllData();
    Serial.printf("OK (%lu ms)\n", millis() - start);
    esp_task_wdt_reset();
    
    Serial.println("\n✅ All tests completed!");
    Serial.println("If any test takes > 60 seconds, that's the WDT cause.\n");

      } else if (cmd == "RESET_FLAGS") {
    Serial.println("\n🔄 Resetting all report flags...");
    
    time_t now = time(nullptr);
    struct tm* t = localtime(&now);
    
    morningReportSent = false;
    afternoonReportSent = false;
    eveningReportSent = false;
    lastReportDay = t->tm_mday;
    
    preferences.begin("pv-reports", false);
    preferences.putBool("morning", false);
    preferences.putBool("afternoon", false);
    preferences.putBool("evening", false);
    preferences.putInt("reportDay", t->tm_mday);
    preferences.end();
    
    Serial.printf("✅ Flags reset for day %d\n\n", t->tm_mday);

  } else if (cmd == "TEST_SLEEP") {
  Serial.println("\n🧪 TESTING DEEP SLEEP (30 seconds)...\n");
  
  prepareForSleep();
  
  Serial.println("💤 Sleeping for 30 seconds...");
  Serial.flush();
  
  esp_sleep_enable_timer_wakeup(30 * 1000000ULL);  // 30 sekund
  esp_deep_sleep_start();
  
  } else if (cmd == "SHOW_TODAY" || cmd == "TODAY") {
    Serial.println("\n╔════════════════════════════════════════════╗");
    Serial.println("║   📊 TODAY.CSV CONTENT                     ║");
    Serial.println("╚════════════════════════════════════════════╝\n");
    
    if (!sdOk || !SD.exists("/data/today.csv")) {
      Serial.println("❌ today.csv not found!");
      return;
    }
    
    loadTodayFromSD();
    
    uint8_t avgPv = (todaySD.samples > 0) ? (todaySD.avgPvScoreSum / todaySD.samples) : 0;
    
    Serial.printf("📅 Date: %s\n", todaySD.date.c_str());
    Serial.printf("⚡ Baseline: %u Wh (%.3f kWh)\n", todaySD.baselineWh, todaySD.baselineWh/1000.0);
    Serial.printf("⚡ Current:  %u Wh (%.3f kWh)\n", todaySD.currentWh, todaySD.currentWh/1000.0);
    Serial.printf("📊 Production: %.3f kWh\n", todaySD.productionKwh);
    Serial.printf("🔋 Peak Power: %.0f W\n", todaySD.peakPowerW);
    Serial.printf("🔌 Peak DC Voltage: %.1f V\n", todaySD.peakDcVoltage);
    Serial.printf("🌡️  Temp: %.1f - %.1f °C\n", todaySD.minTemp, todaySD.maxTemp);
    Serial.printf("☀️ Sun minutes: %u\n", todaySD.sunMinutes);
    Serial.printf("📈 Avg PV Score: %u%% (sum: %u, samples: %u)\n", 
                  avgPv, todaySD.avgPvScoreSum, todaySD.samples);
    Serial.printf("💰 Earned: %.2f PLN\n", todaySD.earnedPln);
    Serial.printf("⏰ Last update: %s\n", todaySD.lastUpdate.c_str());
    Serial.printf("⚡ Max VAC: A=%.1f, B=%.1f, C=%.1f V\n",
                  todaySD.maxAcVoltageA, todaySD.maxAcVoltageB, todaySD.maxAcVoltageC);
    Serial.printf("🌡️  Max inverter temp: %.1f°C\n\n", todaySD.maxInverterTemp);

} else if (cmd == "RESET_TODAY") {
    Serial.println("\n🔄 Resetting today.csv...");
    
    time_t now = time(nullptr);
    struct tm* t = localtime(&now);
    char currentDate[11];
    snprintf(currentDate, sizeof(currentDate), "%04d-%02d-%02d",
             t->tm_year + 1900, t->tm_mon + 1, t->tm_mday);
    
    // Odczytaj aktualną energię z falownika
    if (inverter.isValid && inverter.totalEnergy > 0) {
      startNewDay(currentDate, inverter.totalEnergy);
      Serial.printf("✅ Reset complete! Baseline: %u Wh\n\n", inverter.totalEnergy);
    } else {
      Serial.println("❌ Inverter not available - cannot reset");
      Serial.println("   Read inverter first with: INVERTER\n");
    }
  } else if (cmd == "RESET_PREFS") {
  Serial.println("\n🔄 Resetting preferences (keeping reports)...");
  
  // Wyczyść błędne dane
  preferences.begin("pv-daily", false);
  preferences.clear();
  preferences.end();
  
  preferences.begin("pv-energy", false);
  preferences.clear();
  preferences.end();
  
  Serial.println("   ✅ Preferences cleared!");
  Serial.println("   ⚠️ Run INVERTER to set new baseline\n");


  } else if (cmd == "HELP" || cmd == "?") {
    Serial.println("\n╔════════════════════════════════════════════╗");
    Serial.println("║        AVAILABLE COMMANDS (v4.0)          ║");
    Serial.println("╚════════════════════════════════════════════╝\n");
    
    Serial.println("📊 STATUS & INFO:");
    Serial.println("  STATUS         - System overview");
    Serial.println("  WEATHER        - Current weather & radiation");
    Serial.println("  INVERTER       - Inverter live data");
    Serial.println("  DAILY          - Today & yesterday stats");
    Serial.println("  REPORTS        - Report schedule status");
    Serial.println("  SHOW_BASELINE  - Energy baseline status");
    Serial.println("  MEMORY         - RAM usage\n");
    
    Serial.println("📧 REPORTS:");
    Serial.println("  SEND_MORNING   - Force morning report");
    Serial.println("  SEND_AFTERNOON - Force afternoon report");
    Serial.println("  SEND_EVENING   - Force evening report\n");
    
    Serial.println("⚙️  SYSTEM:");
    Serial.println("  SET_DAILY X.XX - Sync with app (e.g. SET_DAILY 3.16)");
    Serial.println("  RESTART        - Reboot ESP32");
    Serial.println("  HELP           - Show this message\n");

    Serial.println("📁 DATA INSPECTION:");
    Serial.println("  SHOW_DAILY     - Display daily.csv");
    Serial.println("  SHOW_YESTERDAY - Display yesterday.csv");
    Serial.println("  SHOW_RESTARTS  - Show restarts hitory\n");
    Serial.println("  SHOW_ERRORS    - Display errors.log");
    Serial.println("  CLEANUP_SD     - Clean old logs on SD");
    Serial.println("  LIST_FILES     - List all SD files");
    Serial.println("  CLEAN_DAILY    - Remove duplicate entries");
    Serial.println("  FIX_DAILY      - Recalculate sun_mins\n");
    
    Serial.println("🧹 CLEANUP:");
    Serial.println("  CLEAR_ERRORS   - Clear error log (keep last 20)");
    Serial.println("  CLEAR_LOGS     - Clear system log");
    Serial.println("  CLEAR_ALL_LOGS - Clear all logs\n");

    Serial.println("🔧 DIAGNOSTICS:");
    Serial.println("  DIAGNOSE       - Full system diagnostic");
    Serial.println("  RESET_FLAGS    - Reset all report flags");
    Serial.println("  FORCE_FLAG_SYNC - Sync RAM flags to preferences\n");
    Serial.println("╚════════════════════════════════════════════╝\n");
    
  } else if (cmd.length() > 0) {
    Serial.printf("❌ Unknown command: '%s'\n", cmd.c_str());
    Serial.println("   Type 'HELP' for list of available commands\n");
  }
}

// === SYSTEM MONITORING ===
void updateSystemStatus() {
  sysStatus.wifiConnected = (WiFi.status() == WL_CONNECTED);
  sysStatus.wifiRSSI = WiFi.RSSI();
  sysStatus.mqttConnected = mqttClient.connected();
  sysStatus.sdCardOK = sdOk;
  sysStatus.freeHeap = ESP.getFreeHeap();
  sysStatus.uptime = millis() / 1000;
  sysStatus.cpuTemp = (uint8_t)temperatureRead();
  
  if (sysStatus.freeHeap < 50000) {
    logError("Low memory warning", 2);
  }
  
  if (sysStatus.wifiRSSI < -80) {
    logError("Weak WiFi signal", 1);
  }
}
// === BRAKUJĄCE FUNKCJE ===
void updateBatteryControl() {
  // Pusta funkcja - do późniejszego uzupełnienia
}

void updateEVCharging() {
  // Pusta funkcja - do późniejszego uzupełnienia
}

void setBatteryMode(String mode) {
  battery.mode = mode;
  saveControlSettings();
}

void setEVMode(String mode) {
  evCharger.mode = mode;
}

void initBattery() {
  battery.connected = false;
}

// ===== DIAGNOZA SD CARD =====
void diagnosticSD() {
  Serial.println("\n╔════════════════════════════════════════════╗");
  Serial.println("║        SD CARD DIAGNOSTIC                  ║");
  Serial.println("╚════════════════════════════════════════════╝\n");
  
  // Test pinów
  Serial.println("📍 PIN CONFIGURATION:");
  Serial.printf("├─ CS:   GPIO %d\n", SD_CS);
  Serial.printf("├─ MOSI: GPIO %d\n", SD_MOSI);
  Serial.printf("├─ MISO: GPIO %d\n", SD_MISO);
  Serial.printf("└─ SCK:  GPIO %d\n\n", SD_SCK);
  
  // Test SPI
  Serial.println("🔌 SPI INITIALIZATION:");
  SPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
  Serial.println("├─ SPI.begin() - ✅\n");
  
  // Test SD Card
  Serial.println("💾 SD CARD INITIALIZATION:");
  if (!SD.begin(SD_CS)) {
    Serial.println("❌ SD.begin() FAILED!");
    Serial.println("\n⚠️  TROUBLESHOOTING:");
    Serial.println("├─ Check SD card is inserted");
    Serial.println("├─ Check wiring (CS, MOSI, MISO, SCK)");
    Serial.println("├─ Try different SD card");
    Serial.println("└─ Check if card is not corrupted\n");
    return;
  }
  
  Serial.println("├─ SD.begin() - ✅");
  
  // Card info
  uint64_t cardSize = SD.cardSize() / (1024 * 1024);
  uint64_t usedSize = SD.usedBytes() / (1024 * 1024);
  
  Serial.printf("├─ Card Size: %llu MB\n", cardSize);
  Serial.printf("├─ Used: %llu MB\n", usedSize);
  Serial.printf("└─ Free: %llu MB\n\n", cardSize - usedSize);
  
  // List files
  Serial.println("📁 FILES ON CARD:");
  File root = SD.open("/");
  File file = root.openNextFile();
  int fileCount = 0;
  
  while (file) {
    Serial.printf("├─ %s (%ld bytes)\n", file.name(), file.size());
    file = root.openNextFile();
    fileCount++;
  }
  
  if (fileCount == 0) {
    Serial.println("├─ (empty)\n");
  } else {
    Serial.printf("└─ Total: %d files\n\n", fileCount);
  }
  
  // Test credentials file
  Serial.println("🔐 CREDENTIALS CHECK:");
  if (SD.exists("/credentials.json")) {
    File f = SD.open("/credentials.json", FILE_READ);
    Serial.printf("├─ /credentials.json exists (%ld bytes)\n", f.size());
    f.close();
  } else {
    Serial.println("❌ /credentials.json NOT FOUND!");
    Serial.println("├─ Create this file on SD card first!\n");
  }
  
  Serial.println("╚════════════════════════════════════════════╝\n");
}
void cleanupMemory() {
  uint32_t before = ESP.getFreeHeap();
  uint32_t maxBlock = ESP.getMaxAllocHeap();  // ← DODAJ
  
  Serial.printf("🧹 CLEANUP:\n");
  Serial.printf("  Free RAM: %u bytes (%.1f kB)\n", before, before/1024.0);
  Serial.printf("  Max block: %u bytes (%.1f kB) ← WAŻNE!\n", maxBlock, maxBlock/1024.0);
  
  if (weatherDoc) weatherDoc->clear();
  if (forecastDoc) forecastDoc->clear();
  
  delay(50);
  yield();
  delay(50);
  
  uint32_t after = ESP.getFreeHeap();
  uint32_t maxBlockAfter = ESP.getMaxAllocHeap();
  
  Serial.printf("  After cleanup:\n");
  Serial.printf("    Free RAM: %u bytes (freed: %d)\n", after, (int)(after - before));
  Serial.printf("    Max block: %u bytes (gained: %d)\n", maxBlockAfter, (int)(maxBlockAfter - maxBlock));
}

void saveBaselineToSD() {
  if (!sdOk) return;
  
  File f = SD.open("/data/baseline.txt", FILE_WRITE);
  if (f) {
    time_t now = time(nullptr);
    struct tm* t = localtime(&now);
    
    // Format: YYYY-MM-DD,energyAtDayStart,day
    f.printf("%04d-%02d-%02d,%u,%d\n", 
             t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
             energyAtDayStart, t->tm_mday);
    f.close();
    
    Serial.printf("💾 Baseline saved to SD: %u Wh (day %d)\n", energyAtDayStart, t->tm_mday);
  }
}

void loadBaselineFromSD() {
  if (!sdOk || !SD.exists("/data/baseline.txt")) {
    Serial.println("⚠️ No baseline file - will create on first read");
    return;
  }
  
  File f = SD.open("/data/baseline.txt", FILE_READ);
  if (!f) return;
  
  String line = f.readStringUntil('\n');
  f.close();
  
  // Parse: YYYY-MM-DD,energyAtDayStart,day
  int idx1 = line.indexOf(',');
  int idx2 = line.indexOf(',', idx1 + 1);
  
  if (idx1 == -1 || idx2 == -1) return;
  
  String dateStr = line.substring(0, idx1);
  uint32_t savedBaseline = line.substring(idx1 + 1, idx2).toInt();
  int savedDay = line.substring(idx2 + 1).toInt();
  
  time_t now = time(nullptr);
  struct tm* t = localtime(&now);
  int currentDay = t->tm_mday;
  
  Serial.printf("📂 Loaded baseline from SD:\n");
  Serial.printf("   Date: %s\n", dateStr.c_str());
  Serial.printf("   Baseline: %u Wh (%.3f kWh)\n", savedBaseline, savedBaseline/1000.0);
  Serial.printf("   Saved day: %d, Current day: %d\n", savedDay, currentDay);
  
  if (savedDay == currentDay) {
    energyAtDayStart = savedBaseline;
    Serial.println("   ✅ Same day - using baseline from file");
  } else {
    Serial.println("   🔄 New day - baseline will be set on first inverter read");
  }
}

// ========== BRAKUJĄCE FUNKCJE - DODAJ PRZED setup() ==========

String analyzeHistoricalData() {
  esp_task_wdt_reset();
  
  Serial.println("\n📊 Analyzing historical data...");
  
  std::vector<DayData> data = loadDailyHistory(30);
  
  esp_task_wdt_reset();
  
  if (data.empty()) {
    return "📊 ANALIZA HISTORYCZNA:\n└─ Brak danych do analizy\n";
  }
  
  String report = "\n📊 ANALIZA HISTORYCZNA (" + String(data.size()) + " dni):\n";
  report += "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━\n";
  
  // Oblicz statystyki
  float total = 0, maxProd = 0, minProd = 999;
  uint16_t productiveDays = 0;
  
  for (size_t i = 0; i < data.size(); i++) {
    total += data[i].production;
    if (data[i].production > maxProd) maxProd = data[i].production;
    if (data[i].production > 0.01 && data[i].production < minProd) {
      minProd = data[i].production;
    }
    if (data[i].production > 0.01) productiveDays++;
  }
  
  esp_task_wdt_reset();
  
  float avg = (productiveDays > 0) ? (total / productiveDays) : 0;
  
  report += "├─ Srednia produkcja: " + String(avg, 2) + " kWh/dzien\n";
  report += "├─ Lacznie: " + String(total, 1) + " kWh\n";
  report += "├─ Maksimum: " + String(maxProd, 2) + " kWh\n";
  if (minProd < 999) {
    report += "├─ Minimum: " + String(minProd, 2) + " kWh\n";
  }
  
  esp_task_wdt_reset();
  
  // Trend
  TrendAnalysis trend = analyzeTrend(data, 7);
  report += "├─ Trend: " + trend.trend_label + " " + trend.emoji + "\n";
  report += "└─ " + trend.recommendation + "\n\n";
  
  esp_task_wdt_reset();
  
  return report;
}

bool sendEmailReport(const char* subject, const char* body) {
  Serial.println("\n📧 Sending email report...");
  Serial.printf("   Subject: %s\n", subject);
  Serial.printf("   Body length: %d bytes\n", strlen(body));
  
  // Sprawdź WiFi
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("   ❌ WiFi not connected!");
    return false;
  }
  
  if (!mailBuffer) {
    Serial.println("   ❌ Mail buffer not allocated!");
    return false;
  }
  
  esp_task_wdt_reset();
  
  // Wyczyść poprzednie dane
  mailMessage.clearRecipients();
  mailMessage.clearCc();
  mailMessage.clearBcc();
  
  // Ustaw odbiorcę
  mailMessage.addRecipient("User", EMAIL_RECIPIENT);
  
  // Ustaw temat i treść
  mailMessage.subject = subject;
  mailMessage.text.content = body;
  mailMessage.text.charSet = "utf-8";
  mailMessage.text.transfer_encoding = Content_Transfer_Encoding::enc_7bit;
  
  unsigned long emailStart = millis();
  
  esp_task_wdt_reset();
  
  // Połącz z SMTP
  Serial.println("   🔄 Connecting to SMTP...");
  
  if (!smtp.connect(&mailConfig)) {
    Serial.printf("   ❌ Connection failed: %s\n", smtp.errorReason().c_str());
    esp_task_wdt_reset();
    return false;
  }
  
  Serial.println("   ✅ Connected to SMTP");
  esp_task_wdt_reset();
  
  // ✅ Wysyłanie - callback resetuje watchdog!
  Serial.print("   📤 Sending");
  
  esp_task_wdt_reset();
  
  bool sendResult = MailClient.sendMail(&smtp, &mailMessage);
  
  esp_task_wdt_reset();
  
  Serial.println();  // Nowa linia po kropkach
  
  if (!sendResult) {
    Serial.printf("   ❌ Send failed: %s\n", smtp.errorReason().c_str());
    smtp.closeSession();
    return false;
  }
  
  Serial.printf("   ✅ Email sent in %lu ms!\n", millis() - emailStart);
  
  smtp.closeSession();
  esp_task_wdt_reset();
  
  return true;
}


String generateStartupReport() {
  esp_task_wdt_reset();
  
  String r = "=== 🚀 PV ENERGY MASTER v4.0 - STARTUP ===\n\n";
  r += "📅 " + String(getTimestamp()) + "\n\n";
  
  // === DANE SYSTEMOWE ===
  r += "📡 SYSTEM:\n";
  r += "├─ WiFi: " + WiFi.localIP().toString() + " (" + String(WiFi.RSSI()) + " dBm)\n";
  r += "├─ MQTT: " + String(mqttClient.connected() ? "✅" : "❌") + "\n";
  r += "├─ SD Card: " + String(sdOk ? "✅" : "❌") + "\n";
  r += "└─ RAM: " + String(ESP.getFreeHeap()) + " bytes\n\n";
  
  esp_task_wdt_reset();
  
 // ═══════════════════════════════════════════════════════════════════
// ✅ DZISIEJSZA PRODUKCJA - czytaj z SD jeśli preferences = 0
// ═══════════════════════════════════════════════════════════════════
r += "⚡ DZISIAJ:\n";

// 1️⃣ Jeśli RAM = 0 ale preferences może mieć dane
if (daily.totalProductionToday < 0.01) {
  preferences.begin("pv-daily", true);
  float savedProd = preferences.getFloat("totalProd", 0);
  float savedPeak = preferences.getFloat("peakPower", 0);
  uint16_t savedSun = preferences.getUShort("sunMins", 0);
  preferences.end();
  
  if (savedProd > 0.01) {
    // Odtwórz z preferences
    daily.totalProductionToday = savedProd;
    daily.peakPowerToday = savedPeak;
    daily.sunMinutes = savedSun;
    daily.earnedToday = savedProd * PRICE_PER_KWH;
  }
}

// 2️⃣ Jeśli nadal 0, spróbuj wczytać z SD (dzisiejsza data)
if (daily.totalProductionToday < 0.01 && sdOk) {
  char todayDate[11];
  time_t now = time(nullptr);
  if (now > 1700000000) {
    struct tm* t = localtime(&now);
    snprintf(todayDate, sizeof(todayDate), "%04d-%02d-%02d", 
             t->tm_year + 1900, t->tm_mon + 1, t->tm_mday);
    
    if (SD.exists("/data/daily.csv")) {
      File f = SD.open("/data/daily.csv", FILE_READ);
      while (f.available()) {
        String line = f.readStringUntil('\n');
        if (line.startsWith(todayDate)) {
          // Parsuj: Date,Production,Peak,Sun,...
          int idx1 = line.indexOf(',');
          int idx2 = line.indexOf(',', idx1 + 1);
          if (idx2 > idx1) {
            daily.totalProductionToday = line.substring(idx1 + 1, idx2).toFloat();
            daily.earnedToday = daily.totalProductionToday * PRICE_PER_KWH;
            break;
          }
        }
      }
      f.close();
    }
  }
}

// 3️⃣ Wyświetl dane
if (daily.totalProductionToday > 0.01) {
  r += "├─ Produkcja: " + String(daily.totalProductionToday, 2) + " kWh\n";
  r += "├─ Moc szczytowa: " + String(daily.peakPowerToday, 0) + " W\n";
  r += "├─ Minuty słońca: " + String(daily.sunMinutes) + " min\n";
  r += "└─ Zarobiono: " + String(daily.earnedToday, 2) + " PLN\n\n";
} else {
  // ✅ Sprawdź czy to NOC
  if (!isDaytime()) {
    r += "└─ Noc - produkcja dziś: 0 kWh (normalne)\n\n";
  } else {
    r += "└─ Brak danych (start dnia lub błąd odczytu)\n\n";
  }
}
  
  esp_task_wdt_reset();
  
  // === HISTORIA ===
  r += "📊 HISTORIA OSTATNICH DNI:\n";
  
  std::vector<DayData> history = loadDailyHistory(7);
  
  esp_task_wdt_reset();
  
  if (!history.empty()) {
    // ✅ Unikalne daty - zapobiegaj duplikatom
    std::map<String, DayData> uniqueDays;
    
    for (size_t i = 0; i < history.size(); i++) {
      if (history[i].production < 0.01 || history[i].production > 100) continue;
      
      // Zachowaj tylko jeden wpis na datę (najnowszy)
      if (uniqueDays.find(history[i].date) == uniqueDays.end()) {
        uniqueDays[history[i].date] = history[i];
      }
    }
    
    int displayed = 0;
    for (auto& entry : uniqueDays) {
      if (displayed >= 5) break;
      
      r += "├─ " + entry.second.date + ": " + 
           String(entry.second.production, 2) + " kWh, " + 
           String(entry.second.sunMinutes) + " min slonca\n";
      
      displayed++;
    }
    
    if (displayed == 0) {
      r += "├─ Brak dni z produkcja\n";
    }
  } else {
    r += "├─ Brak danych historycznych\n";
  }
  r += "\n";
  
  esp_task_wdt_reset();
  
  // === PROGNOZA ===
  r += "🌤️ PROGNOZA NA DZISIAJ:\n";
  r += "├─ Temperatura: " + String(todayForecast.tempMin, 1) + "°C - " + String(todayForecast.tempMax, 1) + "°C\n";
  r += "├─ Chmury: " + String(todayForecast.clouds) + "%\n";
  r += "├─ Przewidywana produkcja: ~" + String(forecast.today, 1) + " kWh\n";
  r += "└─ PV Score: " + String(100 - todayForecast.clouds) + "%\n\n";
  
  // === KONFIGURACJA ===
  r += "🤖 KONFIGURACJA:\n";
  r += "├─ Tryb automatyczny: " + String(control.autoMode ? "✅" : "❌") + "\n";
  r += "├─ Ogrzewanie: " + String(control.heatingEnabled ? "✅" : "❌") + "\n";
  r += "└─ Limit eksportu: " + String(control.exportLimit) + " W\n\n";
  
  r += "✅ System uruchomiony!\n";
  r += "Raporty: 05:00, 15:00 i 20:00\n";
  r += "Dashboard: http://" + WiFi.localIP().toString() + "\n";
  
  esp_task_wdt_reset();
  
  // === PODSUMOWANIE ===
  r += "\n📊 PODSUMOWANIE:\n";
  
  if (!history.empty()) {
    float total = 0;
    for (size_t i = 0; i < history.size(); i++) {
      if (history[i].production > 0.01 && history[i].production < 100) {
        total += history[i].production;
      }
    }
    r += "├─ Produkcja (ostatnie " + String(history.size()) + " dni): " + String(total, 1) + " kWh\n";
    if (history.size() > 0) {
      r += "└─ Srednia: " + String(total / history.size(), 2) + " kWh/dzien\n";
    }
  }
  
  return r;
}

// ========== DIAGNOSTIC COMMANDS ==========

void showDailyCSV() {
  if (!sdOk || !SD.exists("/data/daily.csv")) {
    Serial.println("❌ daily.csv not found!");
    return;
  }
  
  Serial.println("\n╔════════════════════════════════════════════╗");
  Serial.println("║   📄 DAILY.CSV CONTENT                     ║");
  Serial.println("╚════════════════════════════════════════════╝\n");
  
  File f = SD.open("/data/daily.csv", FILE_READ);
  if (!f) {
    Serial.println("❌ Cannot open file!");
    return;
  }
  
  int lineNum = 0;
  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    
    if (line.length() > 0) {
      // Oznacz nagłówek
      if (line.startsWith("date")) {
        Serial.printf("[HEADER] %s\n", line.c_str());
      } else {
        lineNum++;
        Serial.printf("[%2d] %s\n", lineNum, line.c_str());
      }
    }
  }
  f.close();
  
  Serial.printf("\nTotal: %d data lines\n\n", lineNum);
}

void showErrorLog() {
  if (!sdOk || !SD.exists("/logs/errors.log")) {
    Serial.println("❌ errors.log not found!");
    return;
  }
  
  Serial.println("\n╔════════════════════════════════════════════╗");
  Serial.println("║   📄 ERRORS.LOG (last 20 lines)            ║");
  Serial.println("╚════════════════════════════════════════════╝\n");
  
  File f = SD.open("/logs/errors.log", FILE_READ);
  if (!f) {
    Serial.println("❌ Cannot open file!");
    return;
  }
  
  // Zbierz ostatnie 20 linii
  String lines[20];
  int count = 0;
  
  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    
    if (line.length() > 0) {
      lines[count % 20] = line;
      count++;
    }
  }
  f.close();
  
  // Wyświetl
  int start = (count > 20) ? (count % 20) : 0;
  int total = min(count, 20);
  
  for (int i = 0; i < total; i++) {
    int idx = (start + i) % 20;
    
    // Oznacz nagłówek
    if (lines[idx].startsWith("timestamp")) {
      Serial.printf("[HEADER] %s\n", lines[idx].c_str());
    } else {
      Serial.printf("[%2d] %s\n", i + 1, lines[idx].c_str());
    }
  }
  
  Serial.printf("\nTotal errors: %d\n\n", count);
}

void showYesterdayCSV() {
  if (!sdOk || !SD.exists("/data/yesterday.csv")) {
    Serial.println("❌ yesterday.csv not found!");
    return;
  }
  
  Serial.println("\n╔════════════════════════════════════════════╗");
  Serial.println("║   📄 YESTERDAY.CSV CONTENT                 ║");
  Serial.println("╚════════════════════════════════════════════╝\n");
  
  File f = SD.open("/data/yesterday.csv", FILE_READ);
  if (!f) {
    Serial.println("❌ Cannot open file!");
    return;
  }
  
  int lineNum = 0;
  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    
    if (line.length() > 0) {
      if (line.startsWith("date")) {
        Serial.printf("[HEADER] %s\n", line.c_str());
      } else {
        lineNum++;
        Serial.printf("[%2d] %s\n", lineNum, line.c_str());
      }
    }
  }
  f.close();
  
  Serial.printf("\nTotal: %d entries\n\n", lineNum);
}

void listAllFiles() {
  if (!sdOk) {
    Serial.println("❌ SD Card not available!");
    return;
  }
  
  Serial.println("\n╔════════════════════════════════════════════╗");
  Serial.println("║   📁 ALL FILES ON SD CARD                  ║");
  Serial.println("╚════════════════════════════════════════════╝\n");
  
  listDirectory(SD, "/", 0);
  
  Serial.println("\n");
}

void listDirectory(fs::FS &fs, const char *dirname, uint8_t levels) {
  File root = fs.open(dirname);
  if (!root || !root.isDirectory()) {
    Serial.printf("Failed to open directory: %s\n", dirname);
    return;
  }
  
  File file = root.openNextFile();
  while (file) {
    // Wcięcie
    for (uint8_t i = 0; i < levels; i++) {
      Serial.print("  ");
    }
    
    if (file.isDirectory()) {
      Serial.printf("📁 %s/\n", file.name());
      if (levels < 3) {
        listDirectory(fs, file.path(), levels + 1);
      }
    } else {
      Serial.printf("📄 %s (%ld bytes)\n", file.name(), file.size());
    }
    file = root.openNextFile();
  }
}

void rotateLogs() {
  if (!sdOk) return;
  
  Serial.println("\n🔄 Checking log files...");
  
  // System log - max 5 MB
  if (SD.exists("/logs/system.log")) {
    File f = SD.open("/logs/system.log", FILE_READ);
    size_t size = f.size();
    f.close();
    
    if (size > 5000000) {  // 5 MB
      Serial.printf("   ⚠️ system.log too large (%ld bytes)\n", size);
      SD.rename("/logs/system.log", "/logs/system.log.old");
      Serial.println("   ✅ Rotated to system.log.old");
    }
  }
  
  // Error log - max 1 MB
  if (SD.exists("/logs/errors.log")) {
    File f = SD.open("/logs/errors.log", FILE_READ);
    size_t size = f.size();
    f.close();
    
    if (size > 1000000) {  // 1 MB
      Serial.printf("   ⚠️ errors.log too large (%ld bytes)\n", size);
      SD.rename("/logs/errors.log", "/logs/errors.log.old");
      Serial.println("   ✅ Rotated to errors.log.old");
    }
  }
}

// ═══════════════════════════════════════════════════════════════════
// RAPORT PORANNY - POPRAWIONY
// ═══════════════════════════════════════════════════════════════════
String generateMorningReport() {
  String r = "╔════════════════════════════════════════════╗\n";
  r += "║   🌅 RAPORT PORANNY - " + String(getDateStamp()) + "   ║\n";
  r += "╚════════════════════════════════════════════╝\n\n";
  
    // ✅✅✅ Dane wczorajsze - ZAWSZE z yesterday.csv (najpewniejsze źródło!)
  r += "🌙 WCZORAJ:\n";
  
  bool yesterdayLoaded = false;
  
  if (sdOk && SD.exists("/data/yesterday.csv")) {
      File f = SD.open("/data/yesterday.csv", FILE_READ);
      if (f) {
          // Pomiń nagłówek
          if (f.available()) f.readStringUntil('\n');
          
          // Ostatnia linia = wczoraj
          String lastLine = "";
          while (f.available()) {
              String line = f.readStringUntil('\n');
              line.trim();
              if (line.length() > 10) lastLine = line;
          }
          f.close();
          
          if (lastLine.length() > 10) {
              // Parsuj: date,production,earned,max_power,sun_minutes,efficiency
              int idx[5];
              idx[0] = lastLine.indexOf(',');
              for (int i = 1; i < 5; i++) {
                  idx[i] = lastLine.indexOf(',', idx[i-1] + 1);
                  if (idx[i] == -1) idx[i] = lastLine.length();
              }
              
              float prod = lastLine.substring(idx[0]+1, idx[1]).toFloat();
              float earned = lastLine.substring(idx[1]+1, idx[2]).toFloat();
              float peak = lastLine.substring(idx[2]+1, idx[3]).toFloat();
              uint16_t sun = lastLine.substring(idx[3]+1, idx[4]).toInt();
              
              // ✅ Waliduj dane
              if (prod > 0.01 && prod < 100 && peak < 10000) {
                  r += "├─ Produkcja: " + String(prod, 2) + " kWh\n";
                  r += "├─ Zarobione: " + String(earned, 2) + " PLN\n";
                  r += "├─ Moc szczytowa: " + String(peak, 0) + " W\n";
                  r += "└─ Słońce: " + String(sun) + " min\n\n";
                  yesterdayLoaded = true;
              }
          }
      }
  }
  
  // Fallback - RAM (może być nieaktualne)
  if (!yesterdayLoaded) {
      r += "├─ Produkcja: " + String(daily.yesterdayProduction, 2) + " kWh\n";
      r += "├─ Zarobione: " + String(daily.yesterdayEarned, 2) + " PLN\n";
      r += "├─ Moc szczytowa: " + String(daily.yesterdayMaxPower, 0) + " W\n";
      r += "└─ Słońce: " + String(daily.yesterdaySunMinutes) + " min\n";
      r += "   (⚠️ dane z RAM - yesterday.csv niedostępny)\n\n";
  }

    r += "🌤️ PROGNOZA NA DZIŚ:\n";
  r += "├─ Temperatura: " + String(todayForecast.tempMin, 1) + "°C - " + String(todayForecast.tempMax, 1) + "°C\n";
  r += "├─ Chmury: " + String(todayForecast.clouds) + "%\n";
  r += "├─ Wiatr: " + String(solar.windSpeed, 1) + " m/s\n";
  r += "├─ Wschód: " + formatTime(solar.sunrise) + "\n";
  r += "├─ Zachód: " + formatTime(solar.sunset) + "\n";
  
  // ✅ Długość dnia
  uint16_t dayLength = solar.dayMinutes;
  r += "├─ Długość dnia: " + String(dayLength / 60) + "h " + String(dayLength % 60) + "min\n";
  
  // ✅ Oszacuj produkcję na podstawie pogody
  float estimatedProd = 0;
  if (todayForecast.clouds < 30) {
      estimatedProd = 8.0 * 0.8;  // Ładny dzień: ~80% mocy przez 8h
  } else if (todayForecast.clouds < 60) {
      estimatedProd = 8.0 * 0.5;  // Średnio: ~50%
  } else {
      estimatedProd = 8.0 * 0.2;  // Pochmurno: ~20%
  }
  
  r += "├─ Szacowana produkcja: ~" + String(estimatedProd, 1) + " kWh\n";
  r += "└─ PV Score: " + String(forecast.scoreToday) + "%\n\n";
  
  // ✅ DODAJ: Ocena dnia
  if (todayForecast.clouds < 30) {
      r += "💡 Świetny dzień na produkcję! ☀️\n\n";
  } else if (todayForecast.clouds < 60) {
      r += "💡 Umiarkowana produkcja, zmienne zachmurzenie 🌤️\n\n";
  } else {
      r += "💡 Słaba produkcja, pochmurno ☁️\n\n";
  }

  r += "Miłego dnia! ☀️\n";
  
  return r;
}

// ═══════════════════════════════════════════════════════════════════
// RAPORT POPOŁUDNIOWY - POPRAWIONY
// ═══════════════════════════════════════════════════════════════════
String generateAfternoonReport() {
  // ✅ ZAWSZE czytaj aktualne dane z SD!
  loadTodayFromSD();
  
  String r = "╔════════════════════════════════════════════╗\n";
  r += "║   ☀️ RAPORT POPOŁUDNIOWY - " + String(getDateStamp()) + " ║\n";
  r += "╚════════════════════════════════════════════╝\n\n";
  
  // ✅ Użyj danych z todaySD (z SD karty)
  uint8_t avgPvScore = (todaySD.samples > 0) ? (todaySD.avgPvScoreSum / todaySD.samples) : 0;
  
  r += "📊 DZIŚ DO TEJ PORY:\n";
  r += "├─ Wyprodukowano: " + String(todaySD.productionKwh, 2) + " kWh\n";
  r += "├─ Moc szczytowa: " + String(todaySD.peakPowerW, 0) + " W\n";
  r += "├─ Zarobiono: " + String(todaySD.earnedPln, 2) + " PLN\n";
  r += "├─ Minuty słońca: " + String(todaySD.sunMinutes) + " min\n";
  r += "└─ Śr. PV Score: " + String(avgPvScore) + "%\n\n";
  
  if (inverter.isValid) {
    r += "⚡ INVERTER (LIVE):\n";
    r += "├─ Moc AC: " + String(inverter.acPower, 0) + " W\n";
    r += "├─ Napięcie DC: " + String(inverter.dcVoltage, 1) + " V\n";
    r += "├─ Max napięcie DC dziś: " + String(todaySD.peakDcVoltage, 1) + " V\n";
    r += "├─ Temperatura: " + String(inverter.temperature, 1) + "°C\n";
    r += "└─ Status: " + getInverterStatusString(inverter.status) + "\n\n";
  }
  
  r += "🌤️ POGODA:\n";
  r += "├─ Temperatura: " + String(solar.temp, 1) + "°C\n";
  r += "├─ Chmury: " + String(solar.clouds) + "%\n";
  r += "├─ Promieniowanie: " + String(solar.radiation, 0) + " W/m²\n";
  r += "└─ PV Score: " + String(pv.currentScore) + "%\n\n";
  
  // Prognoza do wieczora
  time_t now = time(nullptr);
  float hoursToSunset = (solar.sunset - now) / 3600.0;
  if (hoursToSunset < 0) hoursToSunset = 0;
  
  r += "🔮 PROGNOZA DO WIECZORA:\n";
  if (hoursToSunset > 0.5) {
    r += "├─ Przewidywana produkcja: ~" + String(forecast.next6h, 2) + " kWh\n";
    r += "├─ Pozostało do zachodu: " + String(hoursToSunset, 1) + " h\n";
    r += "└─ Score: " + String(forecast.score6h) + "%\n\n";
  } else {
    r += "└─ Zachód słońca: " + formatTime(solar.sunset) + " (już minął lub za chwilę)\n\n";
  }
  
  // ✅ DODAJ: max napięcia AC
  r += "⚡ MAX NAPIĘCIA AC DZIŚ:\n";
  r += "├─ Faza A: " + String(todaySD.maxAcVoltageA, 1) + " V\n";
  r += "├─ Faza B: " + String(todaySD.maxAcVoltageB, 1) + " V\n";
  r += "└─ Faza C: " + String(todaySD.maxAcVoltageC, 1) + " V\n\n";
  
  return r;
}

// ═══════════════════════════════════════════════════════════════════
// RAPORT WIECZORNY - POPRAWIONY
// ═══════════════════════════════════════════════════════════════════
String generateEveningReport() {
  // ✅ ZAWSZE czytaj aktualne dane z SD!
  loadTodayFromSD();
  
  String r = "╔════════════════════════════════════════════╗\n";
  r += "║   🌙 RAPORT WIECZORNY - " + String(getDateStamp()) + "  ║\n";
  r += "╚════════════════════════════════════════════╝\n\n";
  
  uint8_t avgPvScore = (todaySD.samples > 0) ? (todaySD.avgPvScoreSum / todaySD.samples) : 0;
  float co2 = todaySD.productionKwh * CO2_PER_KWH;
  
  r += "📊 PODSUMOWANIE DNIA:\n";
  r += "├─ Wyprodukowano: " + String(todaySD.productionKwh, 2) + " kWh\n";
  
  // Porównanie z wczoraj
  float diff = todaySD.peakPowerW - daily.yesterdayMaxPower;
  r += "├─ Moc szczytowa: " + String(todaySD.peakPowerW, 0) + " W (";
  if (diff > 0) r += "+";
  r += String(diff, 0) + " W vs wczoraj)\n";
  
  r += "├─ Zarobiono: " + String(todaySD.earnedPln, 2) + " PLN\n";
  r += "├─ Zaoszczędzono CO2: " + String(co2, 2) + " kg\n";
  r += "├─ Minuty słońca: " + String(todaySD.sunMinutes) + " min\n";
  r += "├─ Śr. PV Score: " + String(avgPvScore) + "%\n";
  r += "└─ Próbek: " + String(todaySD.samples) + "\n\n";
  
  r += "📈 PORÓWNANIE Z WCZORAJ:\n";
  float prodDiff = todaySD.productionKwh - daily.yesterdayProduction;
  float prodDiffPct = (daily.yesterdayProduction > 0.01) ? 
                      (prodDiff / daily.yesterdayProduction * 100) : 0;
  
  r += "├─ Produkcja: ";
  if (prodDiff > 0) r += "📈 +";
  else if (prodDiff < 0) r += "📉 ";
  r += String(prodDiff, 2) + " kWh (" + String(prodDiffPct, 1) + "%)\n";
  r += "└─ Wczoraj: " + String(daily.yesterdayProduction, 2) + " kWh\n\n";
  
  r += "🎯 PORÓWNANIE Z PROGNOZĄ:\n";
  
  float expectedProd = 0;
  if (todayForecast.clouds < 30) expectedProd = 8.0 * 0.8;
  else if (todayForecast.clouds < 60) expectedProd = 8.0 * 0.5;
  else expectedProd = 8.0 * 0.2;
  
  float forecastDiff = todaySD.productionKwh - expectedProd;
  float forecastDiffPct = (expectedProd > 0.01) ? (forecastDiff / expectedProd * 100) : 0;
  
  r += "├─ Prognoza: " + String(expectedProd, 1) + " kWh\n";
  r += "├─ Rzeczywista: " + String(todaySD.productionKwh, 2) + " kWh\n";
  r += "└─ Różnica: ";
  if (forecastDiff > 0) r += "📈 +";
  else if (forecastDiff < 0) r += "📉 ";
  r += String(forecastDiff, 2) + " kWh (" + String(forecastDiffPct, 1) + "%)\n\n";
  
  r += "├─ Prognoza: " + String(expectedProd, 1) + " kWh\n";
  r += "├─ Rzeczywista: " + String(todaySD.productionKwh, 2) + " kWh\n";
  r += "└─ Różnica: ";
  if (forecastDiff > 0) r += "📈 +";
  else if (forecastDiff < 0) r += "📉 ";
  r += String(forecastDiff, 2) + " kWh (" + String(forecastDiffPct, 1) + "%)\n\n";

  r += "💰 FINANSE:\n";
  r += "├─ Dziś: " + String(todaySD.earnedPln, 2) + " PLN\n";
  r += "├─ Wczoraj: " + String(daily.yesterdayEarned, 2) + " PLN\n";
  r += "└─ Prognoza na miesiąc: ~" + String(todaySD.earnedPln * 30, 2) + " PLN\n\n";
  
  r += "🌡️ POGODA:\n";
  r += "├─ Min/Max temp: " + String(todaySD.minTemp, 1) + "°C / " + String(todaySD.maxTemp, 1) + "°C\n";
  r += "└─ Śr. chmury: " + String(100 - avgPvScore) + "%\n\n";
  
  r += "⚡ PARAMETRY TECHNICZNE:\n";
  r += "├─ Max napięcie DC: " + String(todaySD.peakDcVoltage, 1) + " V\n";
  r += "├─ Max temp. falownika: " + String(todaySD.maxInverterTemp, 1) + "°C\n";
  r += "├─ Max VAC A/B/C: " + String(todaySD.maxAcVoltageA, 1) + "/" + 
       String(todaySD.maxAcVoltageB, 1) + "/" + String(todaySD.maxAcVoltageC, 1) + " V\n";
  r += "└─ Baseline: " + String(todaySD.baselineWh) + " Wh (";
  r += String(todaySD.baselineWh / 1000.0, 3) + " kWh)\n\n";
  
  // Analiza historyczna
  r += analyzeHistoricalData();
  
  r += "\nDobranoc! 🌙\n";
  
  return r;
}

String generateManualReport() {
  String r = "╔════════════════════════════════════════════╗\n";
  r += "║   📊 RAPORT MANUALNY - " + String(getTimestamp()) + " ║\n";
  r += "╚════════════════════════════════════════════╝\n\n";
  
  r += "⚡ INVERTER:\n";
  if (inverter.isValid) {
    r += "├─ Status: ✅ Online\n";
    r += "├─ Moc AC: " + String(inverter.acPower, 0) + " W\n";
    r += "├─ Napięcie DC: " + String(inverter.dcVoltage, 1) + " V\n";
    r += "├─ Dziś: " + String(daily.totalProductionToday, 2) + " kWh\n";
    r += "└─ Łącznie: " + String(inverter.totalEnergy / 1000.0, 1) + " kWh\n\n";
  } else {
    r += "└─ Status: ❌ Offline\n\n";
  }
  
  r += "🌤️ POGODA:\n";
  r += "├─ Temperatura: " + String(solar.temp, 1) + "°C\n";
  r += "├─ Chmury: " + String(solar.clouds) + "%\n";
  r += "├─ Promieniowanie: " + String(solar.radiation, 0) + " W/m²\n";
  r += "└─ PV Score: " + String(pv.currentScore) + "%\n\n";
  
  r += analyzeHistoricalData();
  
  return r;
}

// ═══════════════════════════════════════════════════════════════════
// 🌙 DEEP SLEEP FUNCTIONS
// ═══════════════════════════════════════════════════════════════════

/**
 * Sprawdza czy można wejść w deep sleep
 * Returns: true jeśli powinien spać
 */
bool shouldSkipSleep() {
  time_t now = time(nullptr);
  
  // 1. Brak zsynchronizowanego czasu
  if (now < 1700000000) {
    Serial.println("   ⏭️ Time not synced - skipping sleep");
    return true;
  }
  
  struct tm* t = localtime(&now);
  int currentHour = t->tm_hour;
  int currentMin = t->tm_min;
  int currentMins = currentHour * 60 + currentMin;
  
  // 2. Sprawdź czy < 30 min do raportu
  int minsToMorning = (MORNING_REPORT_HOUR * 60) - currentMins;
  if (minsToMorning < 0) minsToMorning += 1440;
  
  int minsToAfternoon = (AFTERNOON_REPORT_HOUR * 60) - currentMins;
  if (minsToAfternoon < 0) minsToAfternoon += 1440;
  
  int minsToEvening = (EVENING_REPORT_HOUR * 60) - currentMins;
  if (minsToEvening < 0) minsToEvening += 1440;
  
  if (minsToMorning < 30) {
    Serial.printf("   ⏭️ Morning report in %d min - skipping sleep\n", minsToMorning);
    return true;
  }
  if (minsToAfternoon < 30) {
    Serial.printf("   ⏭️ Afternoon report in %d min - skipping sleep\n", minsToAfternoon);
    return true;
  }
  if (minsToEvening < 30) {
    Serial.printf("   ⏭️ Evening report in %d min - skipping sleep\n", minsToEvening);
    return true;
  }
  
  // 3. Sprawdź czy < 30 min do północy (rollover)
  int minsToMidnight = (24 * 60) - currentMins;
  if (minsToMidnight < 30) {
    Serial.printf("   ⏭️ Midnight rollover in %d min - skipping sleep\n", minsToMidnight);
    return true;
  }
  
  // 4. Sprawdź czy to już noc (po zachodzie + 30 min)
  time_t sleepStart = solar.sunset + 1800;  // Zachód + 30 min
  if (now < sleepStart) {
    Serial.printf("   ⏭️ Too early (sunset+30min = %s)\n", formatTime(sleepStart).c_str());
    return true;
  }
  
  // 5. Sprawdź czy nie za późno (przed wschodem - 30 min)
  time_t wakeLimit = solar.sunrise - 1800;  // Wschód - 30 min
  if (now > wakeLimit) {
    Serial.printf("   ⏭️ Too late (sunrise-30min = %s)\n", formatTime(wakeLimit).c_str());
    return true;
  }
  
  return false;  // Można spać!
}

/**
 * Przygotowuje system do deep sleep
 */
void prepareForSleep() {
  Serial.println("\n💾 Preparing for sleep...");
  
  esp_task_wdt_reset();
  
  // 1. Zapisz WSZYSTKIE dane
  Serial.println("   └─ Saving all data...");
  saveAllData();
  delay(500);
  esp_task_wdt_reset();
  
  // 2. Zapisz daily summary
  if (daily.totalProductionToday > 0.1) {
    Serial.println("   └─ Saving daily summary...");
    saveDailySummary();
    delay(500);
    esp_task_wdt_reset();
  }
  
  // 3. Emergency backup (na wypadek problemów z deep sleep)
  if (sdOk && daily.totalProductionToday > 0.1) {
    Serial.println("   └─ Creating emergency backup...");
    File f = SD.open("/data/today_backup.txt", FILE_WRITE);
    if (f) {
      f.printf("%s,%.3f,%.0f,%u,%u,%.2f\n",
        getDateStamp(),
        daily.totalProductionToday,
        daily.peakPowerToday,
        daily.sunMinutes,
        daily.avgPVScore,
        daily.earnedToday);
      f.flush();
      f.close();
    }
    esp_task_wdt_reset();
  }
  
  // 4. Zapisz stan sleep do preferences
  time_t now = time(nullptr);
  time_t wakeTime = solar.sunrise - 1800;  // Wschód - 30 min
  
  preferences.begin("pv-sleep", false);
  preferences.putULong("sleepTime", now);
  preferences.putULong("wakeTime", wakeTime);
  preferences.putInt("sleepDay", localtime(&now)->tm_mday);
  preferences.end();
  
  Serial.println("   ✅ All data saved");
  esp_task_wdt_reset();
  
  // 5. Zamknij MQTT
  if (mqttClient.connected()) {
    Serial.println("   └─ Disconnecting MQTT...");
    mqttClient.publish("pv_master/status/availability", "sleep", true);
    mqttClient.disconnect();
    delay(100);
  }
  
  // 6. Zamknij WiFi
  Serial.println("   └─ Disconnecting WiFi...");
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  delay(100);
  
  Serial.println("   ✅ System ready for sleep");
}

/**
 * Obsługa wakeup z deep sleep
 */
void handleWakeup() {
  Serial.println("\n╔════════════════════════════════════════════╗");
  Serial.println("║   🌅 WAKEUP FROM DEEP SLEEP                ║");
  Serial.println("╚════════════════════════════════════════════╝");
  
  preferences.begin("pv-sleep", true);
  unsigned long sleepTime = preferences.getULong("sleepTime", 0);
  unsigned long wakeTime = preferences.getULong("wakeTime", 0);
  int sleepDay = preferences.getInt("sleepDay", -1);
  preferences.end();
  
  if (sleepTime > 0) {
    Serial.printf("💤 Sleep time: %s\n", formatTime(sleepTime).c_str());
    Serial.printf("⏰ Expected wake: %s\n", formatTime(wakeTime).c_str());
    Serial.printf("📅 Sleep day: %d\n", sleepDay);
    
    unsigned long sleepDuration = wakeTime - sleepTime;
    Serial.printf("⏱️  Sleep duration: %lu seconds (%.1f hours)\n\n", 
                  sleepDuration, sleepDuration / 3600.0);
  }
  
  logMessage("Wakeup from deep sleep");
  
  // Wyczyść backup file jeśli istnieje (znaczy że sleep zadziałał OK)
  if (sdOk && SD.exists("/data/today_backup.txt")) {
    // Sprawdź czy backup jest z dnia kiedy zasnęliśmy
    File f = SD.open("/data/today_backup.txt", FILE_READ);
    if (f) {
      String line = f.readStringUntil('\n');
      f.close();
      
      String backupDate = line.substring(0, line.indexOf(','));
      
      time_t sleepTimeT = (time_t)sleepTime;
      struct tm* st = localtime(&sleepTimeT);
      char sleepDateStr[11];
      snprintf(sleepDateStr, sizeof(sleepDateStr), "%04d-%02d-%02d",
               st->tm_year + 1900, st->tm_mon + 1, st->tm_mday);
      
      if (backupDate == String(sleepDateStr)) {
        SD.remove("/data/today_backup.txt");
        Serial.println("🗑️ Removed pre-sleep backup (sleep OK)\n");
      }
    }
  }
}

/**
 * Główna funkcja deep sleep - wywoływana w loop()
 */
void checkAndEnterDeepSleep() {
  #ifndef ENABLE_DEEP_SLEEP
    return;  // Deep sleep wyłączony
  #endif
  // Sprawdzaj tylko co 5 minut (oszczędzaj CPU)
  static unsigned long lastSleepCheck = 0;
  if (millis() - lastSleepCheck < 300000) return;
  lastSleepCheck = millis();
  
  // Sprawdź warunki
  if (shouldSkipSleep()) {
    return;
  }
  
  // ═══════════════════════════════════════════════════════════════════
  // OBLICZ CZAS SNU
  // ═══════════════════════════════════════════════════════════════════
  time_t now = time(nullptr);
  time_t wakeupTime = solar.sunrise - 1800;  // Wschód - 30 min
  
  // Jeśli wschód jest "dzisiaj" ale już minął - weź jutrzejszy
  if (wakeupTime < now) {
    wakeupTime += 86400;  // +24h
  }
  
  uint64_t sleepSeconds = wakeupTime - now;
  
  // Safety limits
  if (sleepSeconds > 43200) {  // Max 12h
    Serial.printf("⚠️ Sleep time too long (%llu s) - limiting to 12h\n", sleepSeconds);
    sleepSeconds = 43200;
    wakeupTime = now + 43200;
  }
  
  if (sleepSeconds < 1800) {  // Min 30 min
    Serial.printf("⏭️ Sleep time too short (%llu s) - skipping\n", sleepSeconds);
    return;
  }
  
  // ═══════════════════════════════════════════════════════════════════
  // WYŚWIETL INFO
  // ═══════════════════════════════════════════════════════════════════
  Serial.println("\n╔════════════════════════════════════════════╗");
  Serial.println("║   🌙 ENTERING DEEP SLEEP MODE              ║");
  Serial.println("╚════════════════════════════════════════════╝");
  
  Serial.printf("⏰ Current time: %s\n", getTimestamp());
  Serial.printf("🌅 Wakeup time: %s\n", formatTime(wakeupTime).c_str());
  Serial.printf("💤 Sleep duration: %llu seconds (%.1f hours)\n\n", 
                sleepSeconds, sleepSeconds / 3600.0);
  
  // ═══════════════════════════════════════════════════════════════════
  // PRZYGOTUJ SYSTEM
  // ═══════════════════════════════════════════════════════════════════
  prepareForSleep();
  
  // ═══════════════════════════════════════════════════════════════════
  // WEJDŹ W DEEP SLEEP
  // ═══════════════════════════════════════════════════════════════════
  Serial.println("\n💤 Entering deep sleep NOW...");
  Serial.flush();
  delay(100);
  
  esp_sleep_enable_timer_wakeup(sleepSeconds * 1000000ULL);  // Mikrosekundy
  esp_deep_sleep_start();
  
  // Nigdy tu nie dojdzie - ESP32 się zrestartuje po wakeup
}


// === SETUP ===
void setup() {
  Serial.begin(115200);
  delay(2000);
  
  // ===================================================================
  // 🌅 SPRAWDŹ CZY TO WAKEUP Z DEEP SLEEP
  // ===================================================================
  esp_sleep_wakeup_cause_t wakeup_reason = esp_sleep_get_wakeup_cause();
  esp_reset_reason_t resetReason = esp_reset_reason();
  
  bool isWakeup = (wakeup_reason == ESP_SLEEP_WAKEUP_TIMER);
  
  Serial.println("\n\n╔════════════════════════════════════════════════════╗");
  if (isWakeup) {
    Serial.println("║   🌅 PV MASTER v4.0 - WAKEUP FROM SLEEP            ║");
  } else {
    Serial.println("║   🚀 PV MASTER v4.0 - STARTUP                      ║");
  }
  Serial.println("╚════════════════════════════════════════════════════════════════╝\n");
  
  // Obsłuż wakeup PRZED inicjalizacją SD
  if (isWakeup) {
    handleWakeup();
  }

  Serial.print("🔄 Reset reason: ");
  switch (resetReason) {
    case ESP_RST_POWERON:  Serial.println("Power-on"); break;
    case ESP_RST_EXT:      Serial.println("External reset"); break;
    case ESP_RST_SW:       Serial.println("Software reset (ESP.restart)"); break;
    case ESP_RST_PANIC:    Serial.println("⚠️  PANIC/Exception!"); break;
    case ESP_RST_INT_WDT:  Serial.println("⚠️  INTERRUPT WATCHDOG!"); break;
    case ESP_RST_TASK_WDT: Serial.println("⚠️  TASK WATCHDOG TIMEOUT!"); break;
    case ESP_RST_WDT:      Serial.println("⚠️  OTHER WATCHDOG!"); break;
    case ESP_RST_DEEPSLEEP: Serial.println("Deep sleep wake"); break;
    case ESP_RST_BROWNOUT: Serial.println("⚠️  BROWNOUT (low voltage)!"); break;
    case ESP_RST_SDIO:     Serial.println("SDIO reset"); break;
    default:               Serial.printf("Unknown (%d)\n", resetReason); break;
  }
  
  // Jeśli to był watchdog lub panic - zapisz do logów później
  if (resetReason == ESP_RST_PANIC || 
      resetReason == ESP_RST_INT_WDT || 
      resetReason == ESP_RST_TASK_WDT || 
      resetReason == ESP_RST_WDT ||
      resetReason == ESP_RST_BROWNOUT) {
    // Zapisz do bufora - będzie zapisane do SD po inicjalizacji
    sysStatus.lastError = "Abnormal reset: " + String((int)resetReason);
    sysStatus.errorCount++;
  }
  
  Serial.println();

  // WATCHDOG - naprawiona konfiguracja
  Serial.println("⏱️ Configuring watchdog...");
  
  // ✅ KLUCZOWE: Najpierw usuń istniejący watchdog!
  esp_task_wdt_deinit();
  delay(100);
  
  esp_task_wdt_config_t wdt_config = {
    .timeout_ms = 180 * 1000,  // 180 sekund
    .idle_core_mask = 0,
    .trigger_panic = true
  };
  
  esp_err_t err = esp_task_wdt_init(&wdt_config);
  if (err == ESP_OK) {
    Serial.println("✅ Watchdog initialized (180 sec)");
  } else {
    Serial.printf("⚠️ WDT init error: %d - using reconfigure\n", err);
    esp_task_wdt_reconfigure(&wdt_config);
  }
  
  esp_task_wdt_add(NULL);
  esp_task_wdt_reset();
  Serial.println();
    
  // SD CARD
  Serial.println("💾 Initializing SD Card...");
  setupSD();
  rotateLogs();
  esp_task_wdt_reset();
  
  if (sdOk) {
    File f = SD.open("/logs/restarts.log", FILE_APPEND);
    if (f) {
      // ✅ NAPRAWIONE: Dodaj timestamp!
      time_t now = time(nullptr);
      
      // Jeśli czas nie jest jeszcze zsynchronizowany, użyj millis
      if (now < 1700000000) {
        f.printf("%lu,BOOT,%d,%s\n", millis(), (int)resetReason, 
                 resetReason == ESP_RST_TASK_WDT ? "task_wdt" : 
                 resetReason == ESP_RST_POWERON ? "power_on" : "other");
      } else {
        // Czas zsynchronizowany - użyj prawdziwego timestampa
        struct tm* t = localtime(&now);
        f.printf("%04d-%02d-%02d %02d:%02d:%02d,%d,%s\n",
                 t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
                 t->tm_hour, t->tm_min, t->tm_sec,
                 (int)resetReason, 
                 resetReason == ESP_RST_TASK_WDT ? "task_wdt" : 
                 resetReason == ESP_RST_POWERON ? "power_on" : 
                 resetReason == ESP_RST_PANIC ? "panic" :
                 resetReason == ESP_RST_BROWNOUT ? "brownout" : 
                 resetReason == ESP_RST_SW ? "software" : "other");
      }
      f.close();
      
      // ===================================================================
      // WCZYTAJ DANE DZISIEJSZE Z SD
      // ===================================================================
      Serial.println("\n📂 Loading today's data from SD...");
      if (loadTodayFromSD()) {
        time_t now = time(nullptr);
        struct tm* t = localtime(&now);
        char currentDate[11];
        snprintf(currentDate, sizeof(currentDate), "%04d-%02d-%02d",
                 t->tm_year + 1900, t->tm_mon + 1, t->tm_mday);
        
        if (todaySD.date == String(currentDate)) {
          Serial.printf("   ✅ Resuming day: %s\n", todaySD.date.c_str());
          Serial.printf("      Production: %.3f kWh, Peak: %.0f W\n", 
                        todaySD.productionKwh, todaySD.peakPowerW);
          
          // Synchronizuj RAM
          daily.totalProductionToday = todaySD.productionKwh;
          daily.peakPowerToday = todaySD.peakPowerW;
          daily.sunMinutes = todaySD.sunMinutes;
          daily.minTemp = todaySD.minTemp;
          daily.maxTemp = todaySD.maxTemp;
          daily.samples = todaySD.samples;
          daily.earnedToday = todaySD.earnedPln;
          energyAtDayStart = todaySD.baselineWh;
          
        } else {
          Serial.printf("   🔄 New day - archiving %s\n", todaySD.date.c_str());
          archiveTodayToDaily();
          // Nowy dzień zostanie utworzony przy pierwszym odczycie falownika
          todaySD = TodayData();
        }
      } else {
        Serial.println("   ℹ️ No today.csv - will create on first inverter read");
      }
      
      esp_task_wdt_reset();

      // Zapisz też do errors.log z timestampem
      if (resetReason == ESP_RST_TASK_WDT || resetReason == ESP_RST_PANIC) {
        File e = SD.open("/logs/errors.log", FILE_APPEND);
        if (e) {
          if (now > 1700000000) {
            struct tm* t = localtime(&now);
            e.printf("%04d-%02d-%02d %02d:%02d:%02d,4,Task WDT reset detected\n",
                     t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
                     t->tm_hour, t->tm_min, t->tm_sec);
          } else {
            e.printf("BOOT,%lu,4,Task WDT reset detected\n", millis());
          }
          e.close();
        }
      }
    }
  }
  esp_task_wdt_reset();


// ═══════════════════════════════════════════════════════════════════
// ✅ DEDUPLIKACJA daily.csv - USUŃ DUPLIKATY DAT
// ═══════════════════════════════════════════════════════════════════
if (sdOk && SD.exists("/data/daily.csv")) {
  Serial.println("\n🧹 Checking for duplicates in daily.csv...");
  
  std::map<String, String> uniqueEntries;
  
  File f = SD.open("/data/daily.csv", FILE_READ);
  if (f) {
    String header = f.readStringUntil('\n');
    header.trim();
    
    int totalLines = 0;
    int duplicates = 0;
    
    while (f.available()) {
      String line = f.readStringUntil('\n');
      line.trim();
      totalLines++;
      
      if (line.length() > 10 && !line.startsWith("date")) {
        String date = line.substring(0, 10);  // Pierwsze 10 znaków = YYYY-MM-DD
        
        // Jeśli data już istnieje - nadpisz (zachowaj ostatni wpis)
        if (uniqueEntries.count(date)) {
          duplicates++;
          Serial.printf("   🗑️ Duplicate found: %s (overwriting)\n", date.c_str());
        }
        
        uniqueEntries[date] = line;
      }
    }
    f.close();
    
    Serial.printf("   📊 Total lines: %d, Duplicates: %d, Unique: %d\n", 
                  totalLines, duplicates, uniqueEntries.size());
    
    // Przepisz plik TYLKO jeśli znaleziono duplikaty
    if (duplicates > 0 && uniqueEntries.size() > 0 && uniqueEntries.size() < 1000) {
      Serial.println("   🔄 Rewriting file...");
      
      // Backup
      SD.remove("/data/daily.csv.bak");
      SD.rename("/data/daily.csv", "/data/daily.csv.bak");
      
      // Nowy plik
      File out = SD.open("/data/daily.csv", FILE_WRITE);
      if (out) {
        out.println(header);
        
        for (auto& entry : uniqueEntries) {
          out.println(entry.second);
        }
        
        out.flush();
        out.close();
        
        Serial.printf("   ✅ Cleaned! %d unique entries saved\n", uniqueEntries.size());
        Serial.println("   💾 Backup: /data/daily.csv.bak");
      } else {
        Serial.println("   ❌ Cannot create new file!");
      }
    } else if (duplicates == 0) {
      Serial.println("   ✅ No duplicates found - file OK!");
    } else {
      Serial.println("   ⚠️ Sanity check failed - skipping cleanup");
    }
  } else {
    Serial.println("   ❌ Cannot open daily.csv");
  }
} else {
  Serial.println("   ℹ️ daily.csv not found - will be created on first save");
}

esp_task_wdt_reset();
  
  // CREDENTIALS
  Serial.println("\n📄 Loading credentials...");
  if (!loadCredentials()) {
    Serial.println("❌ FATAL: Cannot load credentials!");
    while(1) { delay(1000); esp_task_wdt_reset(); }
  }
  esp_task_wdt_reset();
  
  // WiFi
  Serial.println("📡 Connecting to WiFi...");
  setupWiFi();
  esp_task_wdt_reset();
  
  // TIME
  Serial.println("\n🕐 Synchronizing time...");
  setupTime();
  loadBaselineFromSD();
  esp_task_wdt_reset();

  // ═══════════════════════════════════════════════════════════════════
  // DAY TRACKING - NAPRAWIONE
  // ═══════════════════════════════════════════════════════════════════
  Serial.println("\n📅 Initializing day tracking...");
  time_t now = time(nullptr);
  struct tm* t = localtime(&now);
  int currentDay = t->tm_mday;

  // Wczytaj baseline z preferences
  preferences.begin("pv-energy", true);
  uint32_t savedBaseline = preferences.getUInt("dayStart", 0);
  int savedBaselineDay = preferences.getInt("dayStartDay", -1);
  preferences.end();
  
  Serial.printf("   Current day: %d\n", currentDay);
  Serial.printf("   Saved baseline day: %d\n", savedBaselineDay);
  Serial.printf("   Saved baseline: %u Wh (%.3f kWh)\n", savedBaseline, savedBaseline/1000.0);
  
  // ✅ NAPRAWIONA LOGIKA:
  if (savedBaselineDay == currentDay && savedBaseline > 0) {
    // Ten sam dzień - użyj zapisanego baseline
    energyAtDayStart = savedBaseline;
    lastReportDay = currentDay;
    Serial.println("   ✅ Same day - using saved baseline");
  } else if (savedBaselineDay == -1) {
    // Pierwszy run ever - ustaw na dzisiaj, baseline będzie ustawiony przy pierwszym odczycie
    lastReportDay = currentDay;
    energyAtDayStart = 0;
    Serial.println("   📌 First run - baseline will be set on first inverter read");
  } else {
    lastReportDay = savedBaselineDay;
    energyAtDayStart = 0;
    
    Serial.printf("   🔄 Day changed (%d→%d) - rollover will trigger in checkDailyTasks\n",
                  savedBaselineDay, currentDay);
 
    // Zapisz nowy dzień do preferences
    preferences.begin("pv-energy", false);
    preferences.putInt("dayStartDay", currentDay);
    preferences.end();
  }
  
  Serial.printf("   → lastReportDay = %d\n", lastReportDay);
  Serial.printf("   → energyAtDayStart = %u Wh\n", energyAtDayStart);
  
  esp_task_wdt_reset();
  
  // ═══════════════════════════════════════════════════════════════════
  // REPORT FLAGS - NAPRAWIONE
  // ═══════════════════════════════════════════════════════════════════
  Serial.println("\n📧 Loading report flags...");
  preferences.begin("pv-reports", true);
  int savedReportDay = preferences.getInt("reportDay", -1);
  
  Serial.printf("   Saved report day: %d\n", savedReportDay);
  
  if (savedReportDay == currentDay) {
    // Ten sam dzień - wczytaj flagi
    morningReportSent = preferences.getBool("morning", false);
    afternoonReportSent = preferences.getBool("afternoon", false);
    eveningReportSent = preferences.getBool("evening", false);
    Serial.println("   ✅ Same day - loaded saved flags");
  } else {
    // Inny dzień - resetuj flagi
    morningReportSent = false;
    afternoonReportSent = false;
    eveningReportSent = false;
    Serial.println("   🔄 New day - flags reset to false");
  }
  preferences.end();
  
  Serial.printf("   → morning: %s\n", morningReportSent ? "SENT" : "pending");
  Serial.printf("   → afternoon: %s\n", afternoonReportSent ? "SENT" : "pending");
  Serial.printf("   → evening: %s\n", eveningReportSent ? "SENT" : "pending");
  
  esp_task_wdt_reset();
  
  // EMAIL
  Serial.println("\n📧 Configuring email...");
  setupMail();
  esp_task_wdt_reset();
  
  // MQTT
Serial.println("🔄 Setting up MQTT...");
buildClientId();
mqttClient.setServer(cred.mqttServer.c_str(), MQTT_PORT);
mqttClient.setCallback(mqttCallback);
mqttClient.setBufferSize(2048);
mqttClient.setSocketTimeout(5);  // ← KLUCZOWE!
mqttClient.setKeepAlive(60);

Serial.println("   Attempting initial MQTT connection...");
connectMQTT();  // OK, ale z timeoutem
if (!mqttClient.connected()) {
  Serial.println("   ⏭️ MQTT failed - will retry in loop()");
}
esp_task_wdt_reset();

  // THINGSPEAK
  Serial.println("☁️ Configuring ThingSpeak...");
  ThingSpeak.begin(wifiClient);
  esp_task_wdt_reset();
  
  // OTA
  Serial.println("🔄 Configuring OTA Updates...");
  setupOTA();
  esp_task_wdt_reset();
  
  // WEB SERVER
  Serial.println("🌐 Starting Web Server...");
  setupWebServer();
  Serial.printf("✅ Web Server: http://%s\n\n", WiFi.localIP().toString().c_str());
  esp_task_wdt_reset();

    // SETTINGS
  Serial.println("⚙️ Loading system settings...");
  loadControlSettings();
  loadYesterdayData();

// SETTINGS
Serial.println("⚙️ Loading system settings...");
loadControlSettings();
loadYesterdayData();

// ═══════════════════════════════════════════════════════════════════
// ✅ RECOVERY: Sprawdź czy był restart przed zapisem daily.csv
// ═══════════════════════════════════════════════════════════════════
Serial.println("🔍 Checking for emergency backup...");

if (sdOk && SD.exists("/data/today_backup.txt")) {
  File f = SD.open("/data/today_backup.txt", FILE_READ);
  if (f) {
    String line = f.readStringUntil('\n');
    f.close();
    
    Serial.printf("   Found backup: %s\n", line.c_str());
    
    // Parsuj: date,prod,peak,sun,pv,earned
    int idx[6];
    idx[0] = line.indexOf(',');
    for (int i = 1; i < 6; i++) {
      idx[i] = line.indexOf(',', idx[i-1] + 1);
      if (idx[i] == -1) idx[i] = line.length();
    }
    
    if (idx[0] > 0) {
      String backupDate = line.substring(0, idx[0]);
      bool shouldRemoveBackup = false;  // ✅ Flaga do usunięcia
      
      // Sprawdź czy to WCZORAJ
      time_t now = time(nullptr);
      if (now > 1700000000) {
        time_t yesterday = now - 86400;
        struct tm* yt = localtime(&yesterday);
        char yesterdayStr[12];
        snprintf(yesterdayStr, sizeof(yesterdayStr), "%04d-%02d-%02d",
                 yt->tm_year + 1900, yt->tm_mon + 1, yt->tm_mday);
        
        Serial.printf("   Backup date: %s\n", backupDate.c_str());
        Serial.printf("   Yesterday: %s\n", yesterdayStr);
        
        if (backupDate == String(yesterdayStr)) {
          // To backup z wczoraj - sprawdź czy daily.csv ma ten wpis
          bool existsInDaily = false;
          
          if (SD.exists("/data/daily.csv")) {
            File df = SD.open("/data/daily.csv", FILE_READ);
            while (df.available()) {
              String dline = df.readStringUntil('\n');
              if (dline.startsWith(backupDate)) {
                existsInDaily = true;
                Serial.println("   ✅ Entry exists in daily.csv - skipping recovery");
                break;
              }
            }
            df.close();
          }
          
          if (!existsInDaily) {
            // BRAK W daily.csv - odtwórz z backup!
            float prod = line.substring(idx[0]+1, idx[1]).toFloat();
            float peak = line.substring(idx[1]+1, idx[2]).toFloat();
            uint16_t sun = line.substring(idx[2]+1, idx[3]).toInt();
            uint8_t pv = line.substring(idx[3]+1, idx[4]).toInt();
            float earned = line.substring(idx[4]+1).toFloat();
            
            Serial.println("\n╔════════════════════════════════════════════╗");
            Serial.println("║   🔄 DATA RECOVERY IN PROGRESS             ║");
            Serial.println("╚════════════════════════════════════════════╝");
            Serial.printf("   Date: %s\n", backupDate.c_str());
            Serial.printf("   Production: %.3f kWh\n", prod);
            Serial.printf("   Peak: %.0f W\n", peak);
            Serial.printf("   Sun: %u min\n", sun);
            
            // Dopisz do daily.csv
            File out = SD.open("/data/daily.csv", FILE_APPEND);
            if (out) {
              out.printf("%s,%.3f,%.0f,%u,%u,0,0,0,%.2f,0\n",
                backupDate.c_str(), prod, peak, sun, pv, earned);
              out.flush();
              out.close();
              Serial.println("   ✅ Data recovered to daily.csv!");
              
              logMessage("Data recovered from emergency backup");
            } else {
              Serial.println("   ❌ Cannot open daily.csv for recovery!");
            }
          }
          
          // ✅ Oznacz do usunięcia (wewnątrz scope gdzie yesterdayStr istnieje!)
          shouldRemoveBackup = true;
          
        } else {
          Serial.println("   ⏭️ Backup date mismatch - keeping file");
        }
      } else {
        Serial.println("   ⏭️ Time not synced - skipping recovery");
      }
      
      // ✅ Usuń backup używając flagi (poza blokiem if)
      if (shouldRemoveBackup) {
        SD.remove("/data/today_backup.txt");
        Serial.println("   🗑️ Backup file removed");
      }
    }
  }
} else {
  Serial.println("   ✅ No emergency backup found");
}

Serial.println();
esp_task_wdt_reset();

resetDailyStats();
  
   // ═══════════════════════════════════════════════════════════════════
  // ✅✅✅ ODTWÓRZ DANE DZIENNE Z PREFERENCES PO RESTARCIE ✅✅✅
  // ═══════════════════════════════════════════════════════════════════
  Serial.println("📊 Restoring daily stats from preferences...");
  
  preferences.begin("pv-daily", true);  // READ-ONLY
  int savedStatsDay = preferences.getInt("day", -1);
  
  time_t nowTime = time(nullptr);
  struct tm* nowTm = localtime(&nowTime);
  
  Serial.printf("   Current day: %d, Saved day: %d\n", nowTm->tm_mday, savedStatsDay);
  
  if (savedStatsDay == nowTm->tm_mday) {
    // ✅ TEN SAM DZIEŃ - odtwórz WSZYSTKIE dane!
    daily.peakPowerToday = preferences.getFloat("peakPower", 0);
    daily.totalProductionToday = preferences.getFloat("totalProd", 0);  // ✅ KLUCZOWE!
    daily.sunMinutes = preferences.getUShort("sunMins", 0);
    daily.avgPVScore = preferences.getUChar("avgPV", 0);
    daily.samples = preferences.getUShort("samples", 0);
    daily.minTemp = preferences.getFloat("minTemp", 999);
    daily.maxTemp = preferences.getFloat("maxTemp", -999);
    daily.avgEfficiency = preferences.getFloat("avgEff", 0);
    daily.earnedToday = preferences.getFloat("earned", 0);
    daily.savedCO2 = daily.totalProductionToday * CO2_PER_KWH;
    
    Serial.println("   ✅ RESTORED from preferences:");
    Serial.printf("      prod=%.3f kWh, peak=%.0f W, sun=%u min, score=%u%%\n",
                  daily.totalProductionToday, daily.peakPowerToday, 
                  daily.sunMinutes, daily.avgPVScore);
  } else {
    Serial.printf("   ℹ️ Different day (saved=%d, current=%d) - starting fresh\n",
                  savedStatsDay, nowTm->tm_mday);
    // NIE wywołuj resetDailyStats() tutaj - zrobi to checkDailyTasks()
  }
  preferences.end();
  
  esp_task_wdt_reset();

  // BATTERY & ML
  initBattery();
  initMLModel();
  esp_task_wdt_reset();
  
  // INITIAL DATA
  Serial.println("\n📊 Fetching initial data...");
  updateWeatherData();
  delay(1000);
  esp_task_wdt_reset();
  
  Serial.println("📡 Reading inverter...");
  if (readInverterData()) {
    Serial.println("   ✅ Inverter online");
    
    // ✅ NAPRAWKA: Jeśli baseline jest 0, ustaw teraz
    if (energyAtDayStart == 0 && inverter.totalEnergy > 0) {
      energyAtDayStart = inverter.totalEnergy;
      
      preferences.begin("pv-energy", false);
      preferences.putUInt("dayStart", energyAtDayStart);
      preferences.putInt("dayStartDay", currentDay);
      preferences.end();
      
      saveBaselineToSD();
      
      Serial.printf("   🔋 Baseline set: %u Wh (%.3f kWh)\n", 
                    energyAtDayStart, energyAtDayStart/1000.0);
    }
  } else {
    Serial.println("   ⚠️ Inverter offline - will retry");
  }
  esp_task_wdt_reset();

// ═══════════════════════════════════════════════════════════════════
// ✅ BACKUP: Zapisz dane poprzedniego dnia jeśli nie zostały zapisane
// ═══════════════════════════════════════════════════════════════════
if (sdOk && daily.totalProductionToday > 0.1) {
  Serial.println("\n💾 Checking if previous data needs saving...");
  
  // Sprawdź czy dzisiejszy wpis już istnieje
  bool todayExists = false;
  char todayDate[11];
  time_t now = time(nullptr);
  struct tm* t = localtime(&now);
  snprintf(todayDate, sizeof(todayDate), "%04d-%02d-%02d", 
           t->tm_year + 1900, t->tm_mon + 1, t->tm_mday);
  
  if (SD.exists("/data/daily.csv")) {
    File f = SD.open("/data/daily.csv", FILE_READ);
    while (f.available()) {
      String line = f.readStringUntil('\n');
      if (line.startsWith(todayDate)) {
        todayExists = true;
        break;
      }
    }
    f.close();
  }
  
  if (!todayExists && daily.totalProductionToday > 0.1) {
    Serial.printf("   📝 Saving unsaved data: %.3f kWh\n", daily.totalProductionToday);
    saveDailySummary();
  } else {
    Serial.println("   ✅ Data already saved or nothing to save");
  }
}

  Serial.println("\n✅ SYSTEM READY\n");
  Serial.println("⌨️ TYPE 'HELP' FOR COMMANDS\n");
  
  logMessage("System started - PV Energy Master v4.0");
}

// === LOOP ===
void loop() {
  esp_task_wdt_reset();

// W loop(), sekcja REAL-TIME TRACKING MINUT SŁOŃCA:

// ═══════════════════════════════════════════════════════════════════
// ✅ TRACKING MINUT SŁOŃCA - zapisuje na SD
// ═══════════════════════════════════════════════════════════════════
static uint8_t lastTrackedMinute = 99;
{
  time_t now = time(nullptr);
  if (now > 1700000000) {
    struct tm* t = localtime(&now);
    
    if (t->tm_min != lastTrackedMinute) {
      lastTrackedMinute = t->tm_min;
      
      bool countSunMinute = false;
      
      if (isDaytime()) {
  // ✅ FIX: Bardziej rygorystyczne warunki
  if (pv.currentScore > 25 && solar.radiation > 100) {
    countSunMinute = true;
  }
  // ALBO jeśli jest realna produkcja > 200W
  else if (inverter.isValid && inverter.acPower > 200) {
    countSunMinute = true;
  }
}
      
      if (countSunMinute && todaySD.sunMinutes < 1440) {
        todaySD.sunMinutes++;
        daily.sunMinutes = todaySD.sunMinutes;  // Sync RAM
        
        // Zapisz na SD co 5 minut
        if (todaySD.sunMinutes % 5 == 0) {
          saveTodayToSD();
          
          if (todaySD.sunMinutes % 30 == 0) {
            Serial.printf("☀️ Sun minutes: %u (score=%u%%, power=%.0f W)\n",
                          todaySD.sunMinutes, pv.currentScore, inverter.acPower);
          }
        }
      }
    }
  }
}

  // ═══════════════════════════════════════════════════════════════════
// 🌙 TRYB NOCNY - minimalna aktywność
// ═══════════════════════════════════════════════════════════════════
if (!isDaytime()) {
  static bool nightMsgPrinted = false;
  static unsigned long lastNightLog = 0;
  static int lastCheckedDay = -1;
  
  if (!nightMsgPrinted) {
    Serial.println("🌙 Night mode - minimal activity");
    nightMsgPrinted = true;
  }
  
  // Loguj co 30 minut
  if (millis() - lastNightLog > 1800000) {
    Serial.printf("🌙 Night mode. RAM: %u bytes\n", ESP.getFreeHeap());
    lastNightLog = millis();
  }
  
  esp_task_wdt_reset();
  handleSerialCommands();
  
  if (WiFi.status() == WL_CONNECTED) {
    ArduinoOTA.handle();
  }
  
  // ═══════════════════════════════════════════════════════════════════
  // ✅ SPRAWDŹ ZMIANĘ DNIA I RAPORTY
  // ═══════════════════════════════════════════════════════════════════
  time_t now = time(nullptr);
  struct tm* t = localtime(&now);
  int currentDay = t->tm_mday;
  int currentHour = t->tm_hour;
  int currentMin = t->tm_min;
  
  // ✅ Reset flag o północy
  if (lastCheckedDay != -1 && lastCheckedDay != currentDay) {
    Serial.println("🌅 New day! Resetting report flags...");
    
    morningReportSent = false;
    afternoonReportSent = false;
    eveningReportSent = false;
    lastReportDay = currentDay;
    
    preferences.begin("pv-reports", false);
    preferences.putBool("morning", false);
    preferences.putBool("afternoon", false);
    preferences.putBool("evening", false);
    preferences.putInt("reportDay", currentDay);
    preferences.end();
    
    Serial.printf("   ✅ Flags reset for day %d\n", currentDay);
  }
  lastCheckedDay = currentDay;
  
  // ✅ Raport poranny o 05:00-05:02
  if (currentHour == MORNING_REPORT_HOUR && currentMin < 2 && !morningReportSent) {
    Serial.println("📧 Sending morning report...");
    morningReportSent = true;
    
    preferences.begin("pv-reports", false);
    preferences.putBool("morning", true);
    preferences.putInt("reportDay", currentDay);
    preferences.end();
    
    esp_task_wdt_reset();
    loadYesterdayData();
    esp_task_wdt_reset();
    updateWeatherData();
    esp_task_wdt_reset();
    generateAndSendReport(REPORT_TYPE_MORNING);
  }
  
  // ═══════════════════════════════════════════════════════════════════
  // ✅✅✅ DODANE: Raport popołudniowy o 15:00-15:02
  // ═══════════════════════════════════════════════════════════════════
  if (currentHour == AFTERNOON_REPORT_HOUR && currentMin < 2 && !afternoonReportSent) {
    Serial.println("📧 Sending afternoon report (night mode)...");
    afternoonReportSent = true;
    
    preferences.begin("pv-reports", false);
    preferences.putBool("afternoon", true);
    preferences.putInt("reportDay", currentDay);
    preferences.end();
    
    esp_task_wdt_reset();
    
    // W trybie nocnym i tak nie ma produkcji, ale wyślij raport
    updateWeatherData();
    esp_task_wdt_reset();
    generateAndSendReport(REPORT_TYPE_AFTERNOON);
  }
  
  // ✅ Raport wieczorny o 20:00-20:02
  if (currentHour == EVENING_REPORT_HOUR && currentMin < 2 && !eveningReportSent) {
    Serial.println("📧 Sending evening report...");
    eveningReportSent = true;
    
    preferences.begin("pv-reports", false);
    preferences.putBool("evening", true);
    preferences.putInt("reportDay", currentDay);
    preferences.end();
    
    esp_task_wdt_reset();
    generateAndSendReport(REPORT_TYPE_EVENING);
  }
    
    // ═══════════════════════════════════════════════════════════════════
    // ✅ STARTUP EMAIL - nawet nocą!
    // ═══════════════════════════════════════════════════════════════════
    if (!startupEmailSent && millis() > 30000 && time(nullptr) > 1700000000) {
      Serial.println("\n📧 Sending startup email...");
      
      esp_task_wdt_reset();
      updateWeatherData();
      esp_task_wdt_reset();
      
      bool emailSent = generateAndSendReport(REPORT_TYPE_STARTUP);
      
      if (emailSent) {
        Serial.println("✅ Startup email sent!");
        preferences.begin("pv-startup", false);
        preferences.putULong("lastReboot", time(nullptr));
        preferences.end();
        logMessage("Startup email sent");
      } else {
        Serial.println("⚠️ Startup email failed");
        logError("Startup email failed", 2);
      }
      
      startupEmailSent = true;
    }
    
    esp_task_wdt_reset();
    delay(1000);
    return;  // ✅ Wyjdź - nie rób nic więcej nocą!
  }
  
  // ═══════════════════════════════════════════════════════════════════
  // ☀️ DZIEŃ - normalna praca
  // ═══════════════════════════════════════════════════════════════════
  static bool dayMsgPrinted = false;
  if (!dayMsgPrinted) {
    Serial.println("☀️ Daytime mode - normal operation");
    dayMsgPrinted = true;
  }

  // STARTUP EMAIL - tylko raz, po 30 sekundach
  if (!startupEmailSent && millis() > 30000 && time(nullptr) > 1700000000) {
    Serial.println("\n📧 Sending startup email...");
    
    // Aktualizuj dane przed wysłaniem
    updateWeatherData();
    delay(1000);
    esp_task_wdt_reset();
    
    bool emailSent = generateAndSendReport(REPORT_TYPE_STARTUP);
    
    if (emailSent) {
      Serial.println("✅ Startup email sent!");
      preferences.begin("pv-startup", false);
      preferences.putULong("lastReboot", time(nullptr));
      preferences.end();
      logMessage("Startup email sent");
    } else {
      Serial.println("⚠️ Startup email failed - will not retry");
      logError("Startup email failed", 2);
    }
    
    // ✅ ZAWSZE ustaw flagę (nie próbuj w nieskończoność)
    startupEmailSent = true;
  }

  // ═══════════════════════════════════════════════════════════════════
// ✅ RETRY TIME SYNC jeśli nie zsynchronizowany
// ═══════════════════════════════════════════════════════════════════
static unsigned long lastTimeRetry = 0;
time_t now = time(nullptr);

if (now < 1700000000 && millis() - lastTimeRetry > 60000) {
  lastTimeRetry = millis();
  Serial.println("🕐 Retrying time sync...");
  
  if (sysStatus.wifiConnected) {
    configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", "pool.ntp.org", "time.nist.gov");
    delay(2000);
    esp_task_wdt_reset();
    
    now = time(nullptr);
    if (now > 1700000000) {
      Serial.printf("✅ Time synchronized: %s\n", getTimestamp());
      logMessage("Time synchronized (retry)");
    }
  }
}

  // ═══════════════════════════════════════════════════════════════════
  // CONNECTIONS - NAPRAWIONE (bez restartów!)
  // ═══════════════════════════════════════════════════════════════════
  static unsigned long lastWiFiCheck = 0;
  static unsigned long lastMqttAttempt = 0;
  static uint8_t wifiRetryCount = 0;
  
  // ✅ Sprawdzaj WiFi co 10 sekund (nie w każdej iteracji!)
  if (millis() - lastWiFiCheck > 10000) {
    lastWiFiCheck = millis();
    
    if (WiFi.status() != WL_CONNECTED) {
      wifiRetryCount++;
      sysStatus.wifiConnected = false;
      
      // Loguj tylko co 6 prób (co minutę)
      if (wifiRetryCount % 6 == 1) {
        Serial.printf("📡 WiFi disconnected - retry #%d...\n", wifiRetryCount);
      }
      
      // Jeśli długo nie działa - spróbuj od nowa
      if (wifiRetryCount >= 30) {  // 5 minut bez WiFi
        Serial.println("📡 WiFi long disconnect - forcing reconnect...");
        WiFi.disconnect();
        delay(1000);
        esp_task_wdt_reset();
        WiFi.begin(cred.wifiSSID.c_str(), cred.wifiPass.c_str());
        wifiRetryCount = 0;
      }
      
    } else if (!sysStatus.wifiConnected) {
      // ✅ WiFi właśnie się połączyło!
      sysStatus.wifiConnected = true;
      sysStatus.wifiRSSI = WiFi.RSSI();
      wifiRetryCount = 0;
      
      Serial.printf("✅ WiFi reconnected! IP: %s, Signal: %d dBm\n", 
                    WiFi.localIP().toString().c_str(), sysStatus.wifiRSSI);
      logMessage("WiFi reconnected");
    }
  }
  
  // ✅ MQTT - tylko gdy WiFi działa, próbuj co 30 sekund
  if (sysStatus.wifiConnected && !mqttClient.connected()) {
    if (millis() - lastMqttAttempt > 30000) {
      connectMQTT();
      lastMqttAttempt = millis();
    }
  } else if (mqttClient.connected()) {
    mqttClient.loop();
  }
  
  // OTA - tylko gdy WiFi działa
  if (sysStatus.wifiConnected) {
    ArduinoOTA.handle();
  }  

// ═══════════════════════════════════════════════════════════════════
// HOURLY BACKUP - zapisz dane co godzinę (na wypadek restartu)
// ═══════════════════════════════════════════════════════════════════
static uint8_t lastBackupHour = 99;
{
  time_t now = time(nullptr);
  struct tm* t = localtime(&now);
  
  // Zapisuj backup co godzinę między 8:00 a 22:00 (gdy jest produkcja)
  if (t->tm_hour != lastBackupHour && t->tm_hour >= 8 && t->tm_hour <= 22) {
    if (daily.totalProductionToday > 0.1) {
      // Zapisz do pliku tymczasowego (nie do daily.csv!)
      File f = SD.open("/data/today_backup.csv", FILE_WRITE);
      if (f) {
        f.printf("%04d-%02d-%02d,%u,%u,%.1f,%.3f,%.2f,%.2f,%.2f,%.2f\n",
          t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
          daily.sunMinutes,
          daily.avgPVScore,
          daily.peakPowerToday,
          daily.totalProductionToday,
          daily.earnedToday,
          daily.savedCO2,
          daily.gridImport,
          daily.gridExport);
        f.close();
        Serial.printf("💾 Hourly backup saved (%.3f kWh)\n", daily.totalProductionToday);
      }
    }
    lastBackupHour = t->tm_hour;
  }
}

  // ═══════════════════════════════════════════════════════════════════
  // WEATHER (15 MIN) - TYLKO GDY WIFI DZIAŁA
  // ═══════════════════════════════════════════════════════════════════
  if (millis() - lastWeatherUpdate >= UPDATE_INTERVAL) {
    if (sysStatus.wifiConnected) {
      updateWeatherData();
    } else {
      Serial.println("⏭️ Skipping weather update - no WiFi");
    }
    updateDailyStats();  // To nie wymaga WiFi
    lastWeatherUpdate = millis();
  }

 // ═══════════════════════════════════════════════════════════════════
// INVERTER (30 SEC) - TYLKO W DZIEŃ!
// ═══════════════════════════════════════════════════════════════════
if (millis() - lastInverterRead >= INVERTER_INTERVAL) {
  if (isDaytime()) {  // ✅ DODANE!
    if (readInverterData()) {
      updateDailyStats();
    }
  } else {
    // Nocą ustaw na 0
    inverter.acPower = 0;
    inverter.dcPower = 0;
  }
  lastInverterRead = millis();
}

  // ═══════════════════════════════════════════════════════════════════
  // SAVE DATA (5 MIN)
  // ═══════════════════════════════════════════════════════════════════
  static unsigned long lastSaveTime = 0;
  if (millis() - lastSaveTime >= 900000) {
    saveAllData();
    lastSaveTime = millis();
  }

  // ═══════════════════════════════════════════════════════════════════
  // THINGSPEAK (1 MIN)
  // ═══════════════════════════════════════════════════════════════════
   if (millis() - lastThingSpeakUpdate >= TS_UPDATE_INTERVAL) {
    if (sysStatus.wifiConnected) {
      sendToThingSpeak();
    }
    lastThingSpeakUpdate = millis();
  }

  // ═══════════════════════════════════════════════════════════════════
  // MQTT (10 SEC)
  // ═══════════════════════════════════════════════════════════════════
 // ═══════════════════════════════════════════════════════════════════
  // MQTT (10 SEC) - TYLKO GDY MQTT POŁĄCZONY
  // ═══════════════════════════════════════════════════════════════════
  if (millis() - lastMqttUpdate >= MQTT_UPDATE_INTERVAL) {
    if (mqttClient.connected()) {
      sendToHA();
    }
    updateSystemStatus();  // To nie wymaga WiFi
    lastMqttUpdate = millis();
  }

  // ═══════════════════════════════════════════════════════════════════
  // BACKUP (24H)
  // ═══════════════════════════════════════════════════════════════════
  if (millis() - lastBackup >= 86400000) {
    createBackup();
    lastBackup = millis();
  }

  // ═══════════════════════════════════════════════════════════════════
  // DAILY TASKS (RAPORTY) - ✅ KLUCZOWE!
  // ═══════════════════════════════════════════════════════════════════
  checkDailyTasks();

    // ═══════════════════════════════════════════════════════════════════
  // SERIAL COMMANDS - ✅ PRIORYTET!
  // ═══════════════════════════════════════════════════════════════════
  handleSerialCommands();

    // WEBSOCKET
  notifyClients();

  // ═══════════════════════════════════════════════════════════════════
  // 🌙 DEEP SLEEP CHECK
  // ═══════════════════════════════════════════════════════════════════
  checkAndEnterDeepSleep();

  delay(50);
}