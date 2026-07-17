# ESP32-C3 Temperature & Humidity Sensor

ESP-IDF firmware (built with PlatformIO) for an ESP32-C3 that reads temperature and humidity from an **SHT31-D** or **DHT22/AM2302** sensor, posts the readings to **InfluxDB v2**, and keeps itself up to date via **HTTP OTA** from a simple file server.

## Features

- **Sensor auto-detection at boot** — probes I2C for an SHT31-D (SDA=GPIO6, SCL=GPIO7); if none answers, falls back to a bit-banged DHT22 on GPIO3. Either sensor can also be forced at compile time (see build environments below).
- **InfluxDB v2 reporting** — posts temperature (°F), humidity, IP address, Wi-Fi RSSI, and firmware version every 30 seconds using line protocol.
- **OTA updates** — polls `<OTA_BASE_URL>/<DEVICE_NAME>.version` every 30 seconds and flashes `<DEVICE_NAME>.bin` when the published version differs from the running one, using a two-slot OTA partition layout.
- **Device identity from one place** — `DEVICE_NAME` is set once in `platformio.ini` and used as the InfluxDB measurement name, the DHCP hostname, and the OTA filename.

## Hardware

- ESP32-C3 dev board (targets `esp32-c3-devkitc-02`; 4 MB flash, e.g. ESP32-C3 SuperMini)
- SHT31-D on I2C (SDA=GPIO6, SCL=GPIO7) **or** DHT22/AM2302 (data on GPIO3)

## Setup

1. **Create your local config** (both files are gitignored):

   ```powershell
   Copy-Item include\secrets.h.example include\secrets.h
   Copy-Item publish.config.example.ps1 publish.config.local.ps1
   ```

   Edit `include/secrets.h` with your Wi-Fi credentials, InfluxDB endpoint/token, and OTA server base URL. Edit `publish.config.local.ps1` with the SMB share and HTTP URL of your OTA file server.

2. **Set the device name** in `platformio.ini`:

   ```ini
   build_flags = -DDEVICE_NAME=\"LivingRoom-SHT31\"
   ```

3. **Build and flash** over USB the first time:

   ```powershell
   pio run -e esp32-c3-devkitc-02 -t upload
   ```

## Build environments

| Environment | Sensor selection |
|---|---|
| `esp32-c3-devkitc-02` (default) | Auto-detect at boot: SHT31-D, else DHT22 |
| `sht31` | Force SHT31-D (skips the boot probe) |
| `dht22` | Force DHT22 (skips the boot probe) |

## Releasing an OTA update

1. Bump `CURRENT_VERSION` in `include/version.h` (single source of truth).
2. Run the publish script:

   ```powershell
   .\build_and_publish.ps1
   ```

   It builds the firmware, copies `<DEVICE_NAME>.bin` and `<DEVICE_NAME>.version` to your file server share, and verifies the published files over HTTP. Devices pick up the new version within about 30 seconds.

## InfluxDB schema

Readings are written as one line-protocol point per cycle:

```
<DEVICE_NAME>,device=<DEVICE_NAME> temperature=72.5,humidity=41.3,ip="192.168.x.x",rssi=-58,firmware="1.1.0"
```

On boot the device also writes a `type=fw` point recording the source version and the version embedded in the running image.
