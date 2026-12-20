# Jolly AI Robot — start here

This folder contains the Xiaozhi ESP32 project at commit `aef367f23bea76b31ba5e95ce29efd8ed9a81a8c`, with Jolly’s board files and changes already included. It contains source code, not Wi-Fi passwords or Xiaozhi account settings.

## Open and edit

1. Extract the ZIP completely.
2. Install VS Code, the Espressif IDF extension and ESP-IDF 6.1 with the ESP32-S3 tools.
3. In VS Code choose **File → Open Folder**, and select this `Jolly-Xiaozhi` folder. Configure the extension to use your ESP-IDF installation.
4. Edit `main/boards/simple-circuits-s3-robot/`: `robot.h` controls motion; `nimo_face.h` draws expressions; `jolly_rgb.h` controls the RGB LED; `config.h` lists pins.
5. From an ESP-IDF terminal in this folder run `idf.py build`, then select the correct USB port and run `idf.py -p PORT flash` (replace PORT with your port). The first build downloads managed dependencies and needs internet.

The provided `sdkconfig` is the build configuration for the 4 MB flash, 2 MB quad-PSRAM board used for Jolly, and selects the Hi Jolly wake word. The components and their licenses remain subject to their original terms.

A copy of the Hi Jolly wake-word model is in `jolly-wake-model`. ESP-SR 2.4.7 normally supplies its models through the component manager. If the model is unavailable in your downloaded component, compare the model directory with `managed_components/espressif__esp-sr/model/wakenet_model/` and the component’s licensing and configuration before using it.

The device clock uses a stored fixed UTC offset if one is present, or the server’s offset otherwise. The website installer writes the selected offset into fresh settings; a regular build and flash is separate from that installer and does not offer its time-zone selector.

## Important testing

Jolly’s sensor thresholds and motor directions were adjusted for one physical robot. Set and verify both IR sensors and wheel directions with wheels lifted before allowing any robot near an edge. Sensors and surfaces vary.

The source bundle is assembled from the firmware project used for Jolly, but a clean build on another computer and the custom wake-word setup have not yet been verified.
