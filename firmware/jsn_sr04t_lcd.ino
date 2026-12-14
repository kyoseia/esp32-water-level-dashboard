#include <Wire.h>
#include <LiquidCrystal_I2C.h>

// Hardware:
// JSN-SR04T: TRIG -> GPIO18, ECHO -> GPIO34 through a 1k/2k divider.
// 20x4 I2C LCD: SDA -> GPIO21 and SCL -> GPIO22 through a BSS138 shifter.
// LCD and sensor use 5V; all grounds are common.

LiquidCrystal_I2C lcd(0x27, 20, 4);

constexpr uint8_t TRIG_PIN = 18;
constexpr uint8_t ECHO_PIN = 34;

constexpr float SENSOR_TO_BOTTOM_CM = 180.0f; // Calibrate after mounting.
constexpr float MIN_DISTANCE_CM = 25.0f;       // Confirm for your JSN-SR04T revision.
constexpr float TANK_FULL_HEIGHT_CM = SENSOR_TO_BOTTOM_CM - MIN_DISTANCE_CM;
constexpr float EMPTY_THRESHOLD_CM = 5.0f;
constexpr unsigned long ECHO_TIMEOUT_US = 30000UL;
constexpr unsigned long MEASUREMENT_INTERVAL_MS = 250UL;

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

  // Approximate HC-SR04/JSN-SR04T conversion: microseconds / 58 = cm.
  return static_cast<float>(duration) / 58.0f;
}

WaterReading measureWaterLevel() {
  WaterReading reading = { READING_SENSOR_ERROR, -1.0f, -1.0f, -1 };

  const float distance = readDistanceCm();

  if (distance < 0.0f) {
    return reading;
  }

  reading.distanceCm = distance;

  if (distance < MIN_DISTANCE_CM) {
    reading.status = READING_FULL;
    reading.waterLevelCm = TANK_FULL_HEIGHT_CM;
    reading.fillPercent = 100;
    return reading;
  }

  reading.status = READING_VALID;
  reading.waterLevelCm = SENSOR_TO_BOTTOM_CM - distance;

  if (reading.waterLevelCm < 0.0f) {
    reading.waterLevelCm = 0.0f;
  } else if (reading.waterLevelCm > SENSOR_TO_BOTTOM_CM) {
    reading.waterLevelCm = SENSOR_TO_BOTTOM_CM;
  }

  reading.fillPercent = static_cast<int>(
    (reading.waterLevelCm / TANK_FULL_HEIGHT_CM) * 100.0f + 0.5f
  );

  if (reading.fillPercent < 0) reading.fillPercent = 0;
  if (reading.fillPercent > 100) reading.fillPercent = 100;

  return reading;
}

void displayReading(const WaterReading &reading) {
  char line[21];

  printLcdLine(0, "WATER TANK MONITOR");

  if (reading.status == READING_SENSOR_ERROR) {
    printLcdLine(1, "Distance: --");
    printLcdLine(2, "Water: --");
    printLcdLine(3, "Status: CHECK SENSOR");
    return;
  }

  if (reading.status == READING_FULL) {
    snprintf(line, sizeof(line), "Distance: %5.1f cm", reading.distanceCm);
    printLcdLine(1, line);
    printLcdLine(2, "Water: FULL");
    printLcdLine(3, "Fill: 100% FULL");
    return;
  }

  snprintf(line, sizeof(line), "Distance: %5.1f cm", reading.distanceCm);
  printLcdLine(1, line);

  snprintf(line, sizeof(line), "Water: %6.1f cm", reading.waterLevelCm);
  printLcdLine(2, line);

  if (reading.waterLevelCm <= EMPTY_THRESHOLD_CM) {
    printLcdLine(3, "Fill:  0%  EMPTY/LOW");
  } else if (reading.fillPercent >= 80) {
    snprintf(line, sizeof(line), "Fill: %3d%%  NEAR FULL", reading.fillPercent);
    printLcdLine(3, line);
  } else {
    snprintf(line, sizeof(line), "Fill: %3d%%  NORMAL", reading.fillPercent);
    printLcdLine(3, line);
  }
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
  Serial.print(" cm | Water level: ");
  Serial.print(reading.waterLevelCm, 1);
  Serial.print(" cm | Fill: ");
  Serial.print(reading.fillPercent);
  Serial.println("%");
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

  printLcdLine(0, "WATER TANK MONITOR");
  printLcdLine(1, "Initializing...");
  printLcdLine(2, "JSN-SR04T");
  printLcdLine(3, "ESP32 ready");
  delay(1200);

  Serial.println();
  Serial.println("ESP32 JSN-SR04T + 20x4 I2C LCD");
  Serial.println("Wi-Fi and ThingSpeak are not enabled in this test sketch.");
}

void loop() {
  const WaterReading reading = measureWaterLevel();

  displayReading(reading);
  printSerialReading(reading);

  delay(MEASUREMENT_INTERVAL_MS);
}
