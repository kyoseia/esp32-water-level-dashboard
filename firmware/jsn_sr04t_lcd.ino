#include <Wire.h>
#include <LiquidCrystal_I2C.h>

// Hardware:
// JSN-SR04T: TRIG -> GPIO18, ECHO -> GPIO34 through a 1k/2k divider.
// 20x4 I2C LCD: SDA -> GPIO21 and SCL -> GPIO22 through a BSS138 shifter.
// LCD and sensor use 5V; all grounds are common.

LiquidCrystal_I2C lcd(0x27, 20, 4);

constexpr uint8_t TRIG_PIN = 18;
constexpr uint8_t ECHO_PIN = 34;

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

float lastValidDistanceCm = -1.0f;
uint8_t consecutiveNoEchoCount = 0;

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

void displayReading(const WaterReading &reading) {
  char line[21];

  if (reading.status == READING_SENSOR_ERROR) {
    printLcdLine(0, "Fill: --");
    printLcdLine(1, "Status: CHECK SENSOR");
    printLcdLine(2, "Height: CHECK SENSOR");
    printLcdLine(3, "WiFi: DISABLED");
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
  printLcdLine(3, "WiFi: DISABLED");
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

  printLcdLine(0, "Fill: --");
  printLcdLine(1, "Status: STARTING");
  printLcdLine(2, "Height: STARTING");
  printLcdLine(3, "WiFi: DISABLED");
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
