# ESP32 Ultrasonic Water Tank Monitor

This repository contains the ESP32 firmware and GitHub Pages dashboard for the JSN-SR04T water-level monitor.

## Current hardware

- ESP32 DevKit V1 / ESP32-WROOM-32
- JSN-SR04T waterproof ultrasonic transducer and control board
- 20x4 character LCD with I2C backpack (address `0x27`)
- BSS138 bidirectional I2C level shifter
- 1kΩ and 2kΩ resistors for the JSN-SR04T ECHO voltage divider
- Optional wired CAT5e extension between the JSN-SR04T control board and the indoor ESP32

The former four conductive probes, BC547 LED stages, and LED GPIO assignments are no longer part of the current design.

## Firmware

Two sketches are available:

| File | Purpose |
|---|---|
| `firmware/jsn_sr04t_lcd.ino` | Local sensor and LCD test; no Wi-Fi or ThingSpeak |
| `firmware/jsn_sr04t_thingspeak.ino` | Main version; reads the sensor, updates the LCD, and uploads to ThingSpeak |

Use `jsn_sr04t_thingspeak.ino` for the complete ESP32 → ThingSpeak → GitHub Pages setup.

### Configure the cloud firmware

Before uploading, open `firmware/jsn_sr04t_thingspeak.ino` and edit these three settings near the top:

- `WIFI_SSID`: your home Wi-Fi network name.
- `WIFI_PASSWORD`: your home Wi-Fi password.
- `THINGSPEAK_WRITE_API_KEY`: the **Write API Key** for ThingSpeak channel `3567261`.

Do not commit your real Wi-Fi password or ThingSpeak Write API Key to this public repository. Keep your configured copy locally.

The ESP32 uses Wi-Fi for the Internet upload to ThingSpeak. The JSN-SR04T can remain physically wired to the indoor ESP32; the sensor-to-ESP32 connection does not depend on Wi-Fi.

### Pin map

| Function | ESP32 GPIO | Notes |
|---|---:|---|
| JSN-SR04T TRIG | GPIO18 | Connect to the sensor control board TRIG pin |
| JSN-SR04T ECHO | GPIO34 | Must pass through the 1kΩ/2kΩ voltage divider |
| LCD SDA | GPIO21 | Through BSS138 low-voltage channel 1 |
| LCD SCL | GPIO22 | Through BSS138 low-voltage channel 2 |

### Power and signal wiring

- JSN-SR04T VCC: regulated 5V.
- JSN-SR04T GND: common GND.
- LCD backpack VCC: 5V.
- LCD backpack GND: common GND.
- BSS138 LV: ESP32 3V3.
- BSS138 HV: 5V.
- BSS138 GND: common GND.
- ESP32 GPIO21 -> BSS138 LV1; BSS138 HV1 -> LCD SDA.
- ESP32 GPIO22 -> BSS138 LV2; BSS138 HV2 -> LCD SCL.
- All grounds must be common.

### ECHO voltage divider

The JSN-SR04T ECHO signal can be 5V. Do not connect it directly to the ESP32.

```text
JSN-SR04T ECHO
      |
     1kΩ
      |
      +---------- GPIO34
      |
     2kΩ
      |
     GND
```

The junction between the two resistors connects to GPIO34. The 2kΩ resistor connects from that junction to GND. Keep this divider near the ESP32 end of a long cable.

### Tank calibration

The cloud firmware starts with:

```cpp
constexpr float SENSOR_TO_BOTTOM_CM = 180.0f;
constexpr float MIN_DISTANCE_CM = 25.0f;
constexpr float FULL_DISTANCE_CM = 30.0f;
constexpr float TANK_FULL_HEIGHT_CM =
  SENSOR_TO_BOTTOM_CM - FULL_DISTANCE_CM;
constexpr float NEAR_FULL_DISTANCE_CM =
  SENSOR_TO_BOTTOM_CM - (TANK_FULL_HEIGHT_CM * 0.90f);
constexpr uint8_t FULL_NO_ECHO_CONFIRM_COUNT = 3;
```

- `SENSOR_TO_BOTTOM_CM` is the measured distance from the front face of the installed transducer to the tank bottom.
- `MIN_DISTANCE_CM` is the estimated minimum reliable distance for your JSN-SR04T revision. Verify it with your actual module.
- `FULL_DISTANCE_CM` is the distance at which the firmware declares the tank full. It defaults to 30 cm, above the assumed 25 cm blind-zone boundary, so FULL is detected while the sensor should still be measuring.
- `TANK_FULL_HEIGHT_CM` is calculated from the sensor-to-bottom distance minus the configured FULL distance.

A valid measurement at or below `FULL_DISTANCE_CM` reports `FULL` and 100%. Other valid readings at 90–99% report `NEAR FULL`.

If echoes stop after the last valid measurement was already in the near-full range (90% or higher), the firmware holds that last reading for two missed measurements and reports `FULL` on the third consecutive missed echo. If echoes stop before the tank was near full, it reports `CHECK SENSOR`.

**Limitation:** The standard JSN-SR04T interface cannot distinguish a disconnected probe from a water surface entering its blind zone. A disconnection while the last valid reading was already near full can therefore also be interpreted as FULL. This fallback is a practical inference, not direct cable-continuity detection.

### LCD layout

The 20x4 LCD uses these four rows:

| LCD row | Display |
|---|---|
| 1 | `Fill: 75%` |
| 2 | `Status: NORMAL` |
| 3 | `Height: 1.16m` |
| 4 | `WiFi: <network name>` |

Status labels are `FULL`, `NEAR FULL`, `NORMAL`, `LOW`, `EMPTY`, and `CHECK SENSOR`. The height row shows the calculated water height in meters, or `Height: CHECK SENSOR` when no reading is available. The cloud firmware limits the Wi-Fi name to the remaining LCD width (14 characters after `WiFi: `); the local-only test sketch displays `WiFi: DISABLED`.

### Arduino IDE

- Board: ESP32 Dev Module
- Upload speed: 115200
- Flash mode: DIO
- Flash frequency: 40 MHz
- Serial Monitor: 115200 baud
- Libraries: `Wire` and a compatible `LiquidCrystal_I2C` library (ESP32 Wi-Fi and HTTP libraries are included with the ESP32 Arduino core).

The cloud sketch takes measurements once per second and sends an update to ThingSpeak every 20 seconds. This stays above the 15-second minimum interval for free ThingSpeak channels.

## ThingSpeak channel schema

The dashboard in `index.html` reads channel `3567261` and expects:

| ThingSpeak field | Name | Value |
|---|---|---|
| Field 1 | Water height (cm) | Calculated water height |
| Field 2 | Sensor distance (cm) | Measured transducer-to-water distance |
| Field 3 | Water level (%) | Calculated fill percentage, 0–100 |
| Field 4 | Sensor status | 10 = normal, 11 = check sensor, 12 = full |

Set these field names in the channel settings for clarity. The field numbers and status codes must stay as shown because the dashboard uses them to interpret readings. The numeric codes are for the data link; the LCD and dashboard show simpler labels such as `FULL` and `CHECK SENSOR`.

The dashboard currently leaves `READ_API_KEY` blank, so channel `3567261` must be **public** for GitHub Pages to read it without a key. Do not put the Write API Key in `index.html`.

## Data flow

1. The ESP32 measures the JSN-SR04T and updates the 20x4 LCD.
2. The ESP32 sends the latest values to ThingSpeak over HTTPS using the channel's Write API Key.
3. The public GitHub Pages dashboard reads the channel using the ThingSpeak read API and refreshes every 10 seconds.

GitHub Pages does not receive a direct connection from the ESP32. ThingSpeak is the cloud intermediary.

## Dashboard history

The GitHub Pages dashboard includes a date-range selector for historical water-level graphs. The selected time range is read directly from the ThingSpeak channel using the `start`, `end`, and `timezone=Asia/Manila` parameters.

- Select a start and end date, then click **Load graph**.
- The dashboard supports ranges of up to 31 days per request.
- A single day is loaded at full resolution (about 4,320 entries at the 20-second upload interval).
- For longer ranges, the dashboard uses ThingSpeak time-scale sampling to keep the graph within the API's 8,000-entry response limit.
- Current tank readings continue refreshing every 10 seconds independently of the selected historical graph.

## GitHub Pages

Expected site URL:

`https://kyoseia.github.io/esp32-water-level-dashboard/`
