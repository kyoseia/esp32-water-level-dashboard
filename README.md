# ESP32 Ultrasonic Water Tank Monitor

This repository contains the GitHub Pages dashboard and the current local-test firmware for the ESP32 water-level monitor.

## Current hardware

- ESP32 DevKit V1 / ESP32-WROOM-32
- JSN-SR04T waterproof ultrasonic transducer and control board
- 20x4 character LCD with I2C backpack (address \`0x27\`)
- BSS138 bidirectional I2C level shifter
- 1kΩ and 2kΩ resistors for the JSN-SR04T ECHO voltage divider
- Optional CAT5e extension between the JSN-SR04T control board and the indoor ESP32

The former four conductive probes, BC547 LED stages, and LED GPIO assignments are no longer part of the current design.

## Firmware

Current sketch: \`firmware/jsn_sr04t_lcd.ino\`

This sketch is a local hardware test. It reads the JSN-SR04T, calculates water height and fill percentage, and displays the results on the 20x4 LCD. **Wi-Fi and ThingSpeak upload code are intentionally not included yet.**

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

\`\`\`text
JSN-SR04T ECHO
      |
     1kΩ
      |
      +---------- GPIO34
      |
     2kΩ
      |
     GND
\`\`\`

The junction between the two resistors connects to GPIO34. The 2kΩ resistor connects from that junction to GND. Keep this divider near the ESP32 end of a long cable.

### Tank calibration

The sketch starts with:

\`\`\`cpp
constexpr float SENSOR_TO_BOTTOM_CM = 180.0f;
\`\`\`

This must be the measured distance from the front face of the installed ultrasonic transducer to the tank bottom. Do not assume the tank's advertised height is exactly the sensor-to-bottom distance.

The sketch also starts with a 25cm minimum measurable distance. Confirm the minimum range for your exact JSN-SR04T revision and installation. When the water surface is closer than the configured minimum, the LCD reports \`TOO CLOSE / NEAR FULL\` rather than claiming an exact measurement.

A missing echo is reported as a sensor error; it is not treated as an empty tank.

### Arduino IDE

- Board: ESP32 Dev Module
- Upload speed: 115200
- Flash mode: DIO
- Flash frequency: 40 MHz
- Serial Monitor: 115200 baud
- Libraries: \`Wire\` and a compatible \`LiquidCrystal_I2C\` library

The sketch uses GPIO21/22 for I2C and GPIO18/34 for the ultrasonic sensor.

## Dashboard and ThingSpeak schema

The dashboard in \`index.html\` is prepared for the ultrasonic data format below. It continues to use the existing water-level channel ID \`3567261\` and leaves the public-channel read API key blank.

| ThingSpeak field | Name | Value |
|---|---|---|
| Field 1 | Water height (cm) | Calculated water height |
| Field 2 | Sensor distance (cm) | Measured transducer-to-water distance |
| Field 3 | Water level (%) | Calculated fill percentage, 0–100 |
| Field 4 | Sensor status | 10 = valid, 11 = no echo, 12 = too close |

Status codes 10–12 distinguish the ultrasonic format from the old four-probe 0/1 entries. The dashboard ignores old probe-format entries.

**Important:** The current firmware does not upload to ThingSpeak yet. Until Wi-Fi and ThingSpeak upload logic are added to the firmware and the channel fields are configured for this schema, the dashboard will show that it is waiting for ultrasonic-format readings.

Do not put a ThingSpeak Write API Key in this public repository or in \`index.html\`. The eventual ESP32 firmware should keep the Write API Key locally or use a server-side service.

## GitHub Pages

The existing workflow deploys the repository root to GitHub Pages whenever changes are pushed to \`main\`.

Expected site URL:

\`https://kyoseia.github.io/esp32-water-level-dashboard/\`

After changing the ThingSpeak schema, ensure the channel is public or configure a read-only key in the dashboard. Never expose the channel Write API Key.
