#include <Wire.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <LiquidCrystal_I2C.h>
#include <string.h>

// ---------- USER SETTINGS ----------
// Enter your home Wi-Fi details here. The ESP32 uses Wi-Fi only for cloud
// uploads; the JSN-SR04T remains connected by wire.
const char *WIFI_SSID = "YOUR_WIFI_NAME";
const char *WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";

// Use the WRITE API key for ThingSpeak channel 3567261.
// Do not publish your real key in a public GitHub repository.
const char *THINGSPEAK_WRITE_API_KEY = "YOUR_WRITE_API_KEY";

// ---------- HARDWARE PINS ----------
LiquidCrystal_I2C lcd(0x27, 20, 4);

constexpr uint8_t TRIG_PIN = 18;
constexpr uint8_t ECHO_PIN = 34;

// ---------- TANK CALIBRATION ----------
constexpr float SENSOR_TO_BOTTOM_CM = 180.0f; // Measure transducer face to tank bottom.
constexpr float MIN_DISTANCE_CM = 25.0f;      // Estimated blind-zone boundary; verify by testing.
constexpr float FULL_DISTANCE_CM = 30.0f;     // Declare FULL before reaching the blind zone.
constexpr float TANK_FULL_HEIGHT_CM =
  SENSOR_TO_BOTTOM_CM - FULL_DISTANCE_CM;
constexpr float NEAR_FULL_DISTANCE_CM =
  SENSOR_TO_BOTTOM_CM - (TANK_FULL_HEIGHT_CM * 0.90f);
constexpr uint8_t FULL_NO_ECHO_CONFIRM_COUNT = 3;

static_assert(FULL_DISTANCE_CM > MIN_DISTANCE_CM,
              "FULL_DISTANCE_CM must be greater than MIN_DISTANCE_CM.");

constexpr float EMPTY_THRESHOLD_CM = 5.0f;

// ---------- TIMING ----------
constexpr unsigned long ECHO_TIMEOUT_US = 30000UL;
constexpr unsigned long MEASUREMENT_INTERVAL_MS = 1000UL;
constexpr unsigned long THINGSPEAK_INTERVAL_MS = 20000UL; // Free ThingSpeak: >= 15 s.
constexpr unsigned long WIFI_CONNECT_TIMEOUT_MS = 20000UL;
constexpr unsigned long WIFI_RETRY_DELAY_MS = 2000UL;
constexpr unsigned long HTTP_TIMEOUT_MS = 10000UL;

const char *THINGSPEAK_UPDATE_URL = "https://api.thingspeak.com/update";

enum ReadingStatus {
  READING_VALID,
  READING_SENSOR_ERROR,
  READING_FULL
};

struct WaterReading {
  ReadingStatus status;
  float distanceCm;
  float waterLevelCm;
  int fillPercent;
};

WaterReading currentReading = {
  READING_SENSOR_ERROR, -1.0f, -1.0f, -1
};

bool hasReading = false;
bool firstUploadPending = true;

// Remember the last trustworthy distance. This allows the firmware to infer
// FULL if echoes disappear after the tank was already in the near-full range.
float lastValidDistanceCm = -1.0f;
uint8_t consecutiveNoEchoCount = 0;

unsigned long lastMeasurementMs = 0;
unsigned long lastUploadAttemptMs = 0;
unsigned long wifiConnectStartedMs = 0;
unsigned long wifiRetryAtMs = 0;
bool wifiConnecting = false;
bool wifiRetryWaiting = false;
bool wifiHasConnected = false;

void printLcdLine(uint8_t row, const char *text) {
  lcd.setCursor(0, row);

  uint8_t column = 0;
  while (column < 20 && text[column] != '\0') {
    lcd.print(text[column]);
    column++;
  }

  while (column < 20) {
    lcd.print(' ');
    column++;
  }
}

float readDistanceCm() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);

  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);

  digitalWrite(TRIG_PIN, LOW);

  const unsigned long duration = pulseIn(
    ECHO_PIN,
    HIGH,
    ECHO_TIMEOUT_US
  );

  if (duration == 0) {
    return -1.0f;
  }

  return static_cast<float>(duration) / 58.0f;
}

WaterReading calculateReadingFromDistance(float distance) {
  WaterReading reading = {
    READING_VALID, distance, -1.0f, -1
  };

  // Keep the measured water height tied to the actual echo distance, even
  // after the tank crosses the configured FULL threshold.
  reading.waterLevelCm = SENSOR_TO_BOTTOM_CM - distance;

  if (reading.waterLevelCm < 0.0f) {
    reading.waterLevelCm = 0.0f;
  } else if (reading.waterLevelCm > SENSOR_TO_BOTTOM_CM) {
    reading.waterLevelCm = SENSOR_TO_BOTTOM_CM;
  }

  if (distance <= FULL_DISTANCE_CM) {
    reading.status = READING_FULL;
    reading.fillPercent = 100;
    return reading;
  }

  float percentage = 0.0f;
  if (TANK_FULL_HEIGHT_CM > 0.0f) {
    percentage = (reading.waterLevelCm / TANK_FULL_HEIGHT_CM) * 100.0f;
  }

  if (percentage < 0.0f) percentage = 0.0f;
  if (percentage > 99.0f) percentage = 99.0f;

  reading.fillPercent = static_cast<int>(percentage + 0.5f);
  return reading;
}

WaterReading measureWaterLevel() {
  const float distance = readDistanceCm();

  if (distance >= 0.0f) {
    lastValidDistanceCm = distance;
    consecutiveNoEchoCount = 0;
    return calculateReadingFromDistance(distance);
  }

  // Only infer FULL after a valid reading already reached the near-full zone.
  // Hold the last reading for two missed echoes, then declare FULL on the third.
  if (lastValidDistanceCm >= 0.0f &&
      lastValidDistanceCm <= NEAR_FULL_DISTANCE_CM) {
    if (consecutiveNoEchoCount < FULL_NO_ECHO_CONFIRM_COUNT) {
      consecutiveNoEchoCount++;
    }

    if (consecutiveNoEchoCount >= FULL_NO_ECHO_CONFIRM_COUNT) {
      const float lastValidWaterHeight =
        SENSOR_TO_BOTTOM_CM - lastValidDistanceCm;
      return {
        READING_FULL,
        lastValidDistanceCm,
        lastValidWaterHeight,
        100
      };
    }

    return calculateReadingFromDistance(lastValidDistanceCm);
  }

  return { READING_SENSOR_ERROR, -1.0f, -1.0f, -1 };
}

void displayWiFiName() {
  char line[21];

  if (WIFI_SSID[0] == '\0' ||
      strcmp(WIFI_SSID, "YOUR_WIFI_NAME") == 0) {
    snprintf(line, sizeof(line), "WiFi: NOT SET");
  } else {
    // Six characters for "WiFi: " leaves fourteen for the SSID.
    snprintf(line, sizeof(line), "WiFi: %.14s", WIFI_SSID);
  }

  printLcdLine(3, line);
}

void displayReading(const WaterReading &reading) {
  char line[21];

  if (reading.status == READING_SENSOR_ERROR) {
    printLcdLine(0, "Fill: --");
    printLcdLine(1, "Status: CHECK SENSOR");
    printLcdLine(2, "Height: CHECK SENSOR");
    displayWiFiName();
    return;
  }

  snprintf(line, sizeof(line), "Fill: %d%%", reading.fillPercent);
  printLcdLine(0, line);

  if (reading.status == READING_FULL) {
    printLcdLine(1, "Status: FULL");
  } else if (reading.waterLevelCm <= EMPTY_THRESHOLD_CM) {
    printLcdLine(1, "Status: EMPTY");
  } else if (reading.fillPercent <= 20) {
    printLcdLine(1, "Status: LOW");
  } else if (reading.fillPercent >= 90) {
    printLcdLine(1, "Status: NEAR FULL");
  } else {
    printLcdLine(1, "Status: NORMAL");
  }

  snprintf(line, sizeof(line), "Height: %.1f/%.0fcm",
           reading.waterLevelCm, TANK_FULL_HEIGHT_CM);
  printLcdLine(2, line);
  displayWiFiName();
}
void printSerialReading(const WaterReading &reading) {
  if (reading.status == READING_SENSOR_ERROR) {
    Serial.println("Status: CHECK SENSOR");
    return;
  }

  if (reading.status == READING_FULL) {
    Serial.println("Status: FULL");
    return;
  }

  Serial.print("Distance: ");
  Serial.print(reading.distanceCm, 1);
  Serial.print(" cm | Water: ");
  Serial.print(reading.waterLevelCm, 1);
  Serial.print(" cm | Fill: ");
  Serial.print(reading.fillPercent);
  Serial.println("%");
}

bool wifiSettingsConfigured() {
  return strlen(WIFI_SSID) > 0 &&
         strcmp(WIFI_SSID, "YOUR_WIFI_NAME") != 0 &&
         strlen(WIFI_PASSWORD) > 0 &&
         strcmp(WIFI_PASSWORD, "YOUR_WIFI_PASSWORD") != 0;
}

bool thingSpeakKeyConfigured() {
  return strlen(THINGSPEAK_WRITE_API_KEY) > 0 &&
         strcmp(THINGSPEAK_WRITE_API_KEY, "YOUR_WRITE_API_KEY") != 0;
}

void beginWiFiConnection() {
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  wifiConnecting = true;
  wifiConnectStartedMs = millis();

  Serial.print("Connecting to Wi-Fi: ");
  Serial.println(WIFI_SSID);
}

void startWiFi() {
  if (!wifiSettingsConfigured()) {
    Serial.println("Wi-Fi settings missing. Edit WIFI_SSID and WIFI_PASSWORD.");
    return;
  }

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);

  // Start only one connection attempt. Do not call WiFi.begin() again while
  // the station is still connecting.
  beginWiFiConnection();
}

void scheduleWiFiRetry(unsigned long now) {
  WiFi.disconnect(false, false);
  wifiConnecting = false;
  wifiRetryWaiting = true;
  wifiRetryAtMs = now + WIFI_RETRY_DELAY_MS;
}

void maintainWiFi() {
  if (!wifiSettingsConfigured()) {
    return;
  }

  const unsigned long now = millis();

  if (WiFi.status() == WL_CONNECTED) {
    wifiConnecting = false;
    wifiRetryWaiting = false;

    if (!wifiHasConnected) {
      wifiHasConnected = true;
      Serial.print("Wi-Fi connected. IP address: ");
      Serial.println(WiFi.localIP());
    }
    return;
  }

  if (wifiConnecting) {
    if (now - wifiConnectStartedMs >= WIFI_CONNECT_TIMEOUT_MS) {
      Serial.println("Wi-Fi connection timed out. Disconnecting before retry.");
      wifiHasConnected = false;
      scheduleWiFiRetry(now);
    }
    return;
  }

  if (wifiHasConnected) {
    Serial.println("Wi-Fi connection lost. Scheduling reconnect.");
    wifiHasConnected = false;
    scheduleWiFiRetry(now);
    return;
  }

  if (wifiRetryWaiting &&
      static_cast<long>(now - wifiRetryAtMs) >= 0) {
    wifiRetryWaiting = false;
    Serial.println("Retrying Wi-Fi connection...");
    beginWiFiConnection();
  }
}

bool uploadToThingSpeak(const WaterReading &reading) {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("ThingSpeak upload skipped: Wi-Fi is not connected.");
    return false;
  }

  if (!thingSpeakKeyConfigured()) {
    Serial.println("ThingSpeak upload skipped: Write API key is not configured.");
    return false;
  }

  String payload = "api_key=";
  payload += THINGSPEAK_WRITE_API_KEY;

  // Keep these fields aligned with index.html:
  // field1 = water height (cm)
  // field2 = sensor-to-water distance (cm)
  // field3 = fill percentage (0-100)
  // field4 = status: 10 normal, 11 check sensor, 12 full
  if (reading.status == READING_VALID) {
    payload += "&field1=" + String(reading.waterLevelCm, 1);
    payload += "&field2=" + String(reading.distanceCm, 1);
    payload += "&field3=" + String(reading.fillPercent);
    payload += "&field4=10";
  } else if (reading.status == READING_FULL) {
    payload += "&field1=" + String(reading.waterLevelCm, 1);
    payload += "&field2=" + String(reading.distanceCm, 1);
    payload += "&field3=100";
    payload += "&field4=12";
  } else {
    payload += "&field4=11";
  }

  // HTTPS encrypts the request. setInsecure() skips certificate-chain
  // verification; use setCACert() with a trusted root CA for strict validation.
  WiFiClientSecure secureClient;
  secureClient.setInsecure();
  secureClient.setTimeout(HTTP_TIMEOUT_MS);

  HTTPClient http;
  http.setConnectTimeout(HTTP_TIMEOUT_MS);
  http.setTimeout(HTTP_TIMEOUT_MS);

  if (!http.begin(secureClient, THINGSPEAK_UPDATE_URL)) {
    Serial.println("ThingSpeak: could not start HTTPS connection.");
    return false;
  }

  http.addHeader("Content-Type", "application/x-www-form-urlencoded");

  Serial.println("Uploading latest reading to ThingSpeak...");
  const int httpCode = http.POST(payload);
  const String response = http.getString();

  http.end();
  secureClient.stop();

  if (httpCode != HTTP_CODE_OK) {
    Serial.print("ThingSpeak HTTP error: ");
    Serial.println(httpCode);
    if (response.length() > 0) {
      Serial.print("Response: ");
      Serial.println(response);
    }
    return false;
  }

  String result = response;
  result.trim();

  // ThingSpeak returns the new entry ID on success, or 0 if it rejects it.
  const long entryId = result.toInt();

  if (entryId > 0) {
    Serial.print("ThingSpeak upload successful. Entry ID: ");
    Serial.println(entryId);
    return true;
  }

  Serial.print("ThingSpeak did not accept the update. Response: ");
  Serial.println(result);
  return false;
}

void setup() {
  Serial.begin(115200);

  Wire.begin(21, 22);
  Wire.setClock(100000);

  lcd.init();
  lcd.backlight();
  lcd.clear();

  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  digitalWrite(TRIG_PIN, LOW);

  printLcdLine(0, "Fill: --");
  printLcdLine(1, "Status: STARTING");
  printLcdLine(2, "Height: STARTING");
  displayWiFiName();

  Serial.println();
  Serial.println("ESP32 JSN-SR04T + LCD + ThingSpeak");
  Serial.println("Target ThingSpeak channel: 3567261");
  Serial.println("Sensor link remains wired; Wi-Fi is used for cloud uploads.");
  if (!thingSpeakKeyConfigured()) {
    Serial.println("ThingSpeak Write API Key missing. Edit THINGSPEAK_WRITE_API_KEY.");
  }

  startWiFi();
}

void loop() {
  const unsigned long now = millis();

  maintainWiFi();

  if (!hasReading ||
      now - lastMeasurementMs >= MEASUREMENT_INTERVAL_MS) {
    currentReading = measureWaterLevel();
    hasReading = true;
    lastMeasurementMs = now;

    displayReading(currentReading);
    printSerialReading(currentReading);
  }

  const bool uploadDue =
    firstUploadPending ||
    (now - lastUploadAttemptMs >= THINGSPEAK_INTERVAL_MS);

  if (hasReading &&
      uploadDue &&
      WiFi.status() == WL_CONNECTED &&
      thingSpeakKeyConfigured()) {
    firstUploadPending = false;
    lastUploadAttemptMs = now;
    uploadToThingSpeak(currentReading);
  }

  delay(10);
}
