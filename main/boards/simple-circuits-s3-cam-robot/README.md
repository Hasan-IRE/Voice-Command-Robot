# Simple Circuits S3 CAM Robot (Jolly AI Robot on ESP32-S3-CAM N16R8)

Board variant of `simple-circuits-s3-robot` adapted for the standard 44-pin **ESP32-S3-WROOM-1 N16R8 CAM** module (16 MB Flash, 8 MB Octal PSRAM, onboard OV2640 camera, onboard WS2812 RGB LED on GPIO 48).

## Pin Mapping

| Peripheral | Signal | ESP32-S3-CAM GPIO | Notes |
|---|---|---|---|
| **OLED (0.96" 128x64 I2C)** | SDA | `GPIO 1` | I2C0 (SSD1306, `0x3C`/`0x3D`) |
| **OLED (0.96" 128x64 I2C)** | SCL | `GPIO 2` | I2C0 (SSD1306, `0x3C`/`0x3D`) |
| **I2S Audio** | BCLK / SCK | `GPIO 41` | Shared INMP441 SCK + MAX98357A BCLK |
| **I2S Audio** | WS / LRC | `GPIO 42` | Shared INMP441 WS + MAX98357A LRC |
| **I2S Audio** | DIN (Mic SD) | `GPIO 40` | INMP441 SD (keep MicroSD slot empty) |
| **I2S Audio** | DOUT (Spk DIN) | `GPIO 45` | MAX98357A DIN |
| **Motor Driver (L298N)** | `IN1` (Left Forward) | `GPIO 14` | Keep `ENA` jumper installed |
| **Motor Driver (L298N)** | `IN2` (Left Reverse) | `GPIO 21` | |
| **Motor Driver (L298N)** | `IN3` (Right Forward) | `GPIO 47` | Keep `ENB` jumper installed |
| **Motor Driver (L298N)** | `IN4` (Right Reverse) | `GPIO 3` | |
| **IR Sensors** | Front Obstacle (Active) | `GPIO 39` | Active LOW, keep MicroSD slot empty (`ROBOT_HAS_FLOOR_SENSOR=0`, `ROBOT_IR_DIRECT_CONTROL=1`) |
| **IR Sensors** | Floor / Edge (Reserved) | `GPIO 38` | Disabled while testing single IR sensor; keep MicroSD slot empty |
| **Touch Sensor** | TTP223 OUT | `GPIO 46` | Single click toggles motor roaming, double click switches OLED page |
| **BOOT Button** | BOOT | `GPIO 0` | Onboard |
| **RGB LED** | WS2812 Data | `GPIO 48` | Onboard WS2812 RGB LED |
| **Camera (OV2640)** | D0..D7, XCLK, PCLK, VSYNC, HREF, SIOC, SIOD | `11,9,8,10,12,18,17,16, 15, 13, 6, 7, 5, 4` | Onboard FPC connector (`sccb_i2c_port = 1`) |

> **Important**:
> - Keep the onboard MicroSD card slot empty (`GPIO 38`, `39`, `40` are shared with SD).
> - Native USB (`GPIO 19`, `20`) and UART0 (`GPIO 43`, `44`) remain free for flashing and serial monitor.
> - **L298N wiring**: Keep the `ENA` and `ENB` 5V jumper caps installed on the L298N, connect battery `+` to L298N `12V/VCC`, and share a common `GND` between battery, L298N `GND`, and ESP32-S3-CAM `GND` (never power motors from the ESP32-S3 `3.3V` pin).
> - Test IR sensors and motor directions with wheels lifted off the desk before letting the robot roam. If a wheel spins backward, toggle `ROBOT_REVERSE_LEFT` / `ROBOT_REVERSE_RIGHT` in `config.h` or swap that motor's two wires on `OUT1/OUT2` or `OUT3/OUT4`.

## Build

```bash
python scripts/build.py simple-circuits-s3-cam-robot
```

## Camera Web Dashboard

When connected to Wi-Fi, open `http://<ESP32-IP>/` in a browser (printed in the serial log as `Camera Web Dashboard running at: http://<ip>/`) to view the live OV3660 camera snapshot, capture & analyze objects, and control the robot motors.
