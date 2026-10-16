# Lyrion Touch

Custom touchscreen firmware for controlling a [Lyrion Music Server](https://lyrion.org/) from a Guition ESP32-4848S040 / ESP32-S3 panel.

The ESP32 is a network controller. It does not decode or play audio; playback remains on the selected LMS player.

## Features

- Current playback status, player selection, play/pause, next/previous, volume, and seek
- Artist, album, and track browsing
- Lazy-loaded artist portraits and album covers
- Search with separate **Künstler**, **Album**, and **Titel** categories
- LMS applications and Spotty browsing through generic menu/action responses
- Radio menus, favorites, and radio-station search
- Back navigation with a screen stack and Home navigation to the main screen
- Dark 480 × 480 interface with German text
- Idle dimming after 60 seconds and standby after 5 minutes
- Reconnecting LMS status subscription and retrying slow browse requests

## Hardware

- Guition ESP32-4848S040 / related 4848S040C_I board
- ESP32-S3
- 480 × 480 RGB display with ST7701S controller
- GT911 capacitive touch controller
- LovyanGFX display driver and LVGL interface

The current hardware configuration is defined in [`src/hardware/guition_4848.cpp`](src/hardware/guition_4848.cpp). The project uses 12 MHz RGB pixel clock and display rotation 3. Verify PSRAM and flash size on the physical board at startup; the PlatformIO board profile may report 8 MB/no PSRAM even when the project requests OPI PSRAM and 16 MB flash.

## Project layout

```text
platformio.ini       PlatformIO environment and dependencies
partitions.csv       Flash partition layout
lv_conf.h            LVGL configuration
include/
  secrets.h.example  Wi-Fi and LMS configuration template
src/
  main.cpp            Startup, LVGL loop, connection upkeep, dimming
  ui.cpp / ui.h       Screens, navigation, controls, and event handlers
  lyrion/             LMS CLI/HTTP client and status subscription
  hardware/           Display, touch, and backlight configuration
  fonts/              Protected Liberation Sans 16 px font
```

## Configuration

Copy the example secrets file and fill in the local network values:

```powershell
Copy-Item include/secrets.h.example include/secrets.h
```

Edit `include/secrets.h` with the Wi-Fi SSID/password and LMS server address. The real `include/secrets.h` is excluded by `.gitignore`; only `include/secrets.h.example` belongs in Git.

## Build and upload

Run these commands from the project directory:

```powershell
pio run
pio run -t upload --upload-port COM3
pio device monitor --port COM3 --baud 115200
```

If the user-level PlatformIO directory is not writable, use a project-local PlatformIO cache:

```powershell
$env:PLATFORMIO_CORE_DIR = (Join-Path (Get-Location) '.platformio-core')
pio run
```

The expected PlatformIO environment is `guition-4848s040`. Serial output uses `115200` baud and reports display initialization and PSRAM detection during startup.

## Development status

The current source baseline is **0.5.51**. The radio/favorites/search path is the main area awaiting hardware confirmation. Before releasing a new version, verify:

1. The project builds to a final `SUCCESS` result.
2. The device starts, connects to Wi-Fi/LMS, and reports its actual PSRAM state.
3. Radios, favorites, and radio search return usable entries and play correctly.
4. Spotty browsing remains stable over a longer session.
5. Covers, current playback, navigation, scrolling, dimming, and German characters still work.

Do not change the Liberation Sans font or cover decoder while investigating radio behavior unless the task specifically requires it.

## Screenshots

Real hardware screenshots are not included in this source snapshot yet. Add captures from the 480 × 480 device under `docs/screenshots/` and link them here, for example:

```markdown
![Main screen](docs/screenshots/main-screen.png)
![Radio screen](docs/screenshots/radio-screen.png)
![Album grid](docs/screenshots/album-grid.png)
```

Recommended captures are the main screen, player selection, album grid, now-playing screen, radio/favorites screen, and radio search results. Images should be taken from the physical display and labeled with the tested firmware version.

## Security and repository hygiene

Never commit:

- `include/secrets.h`
- Wi-Fi credentials, LMS credentials, tokens, or private network details
- `.pio/` or `.platformio-core/` build caches

Review `git status` and the staged diff before every commit or push.

## License

No license has been selected for this project yet.
