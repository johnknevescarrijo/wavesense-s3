# WaveSense S3

**WaveSense S3** is an ESP32-S3 Wi-Fi Channel State Information (CSI) motion and presence sensing system with an embedded, zero-dependency real-time web telemetry dashboard.

---

## Overview

Standard Wi-Fi RSSI only measures aggregate signal strength, which is noisy and insensitive to subtle human movement. **WaveSense S3** captures fine-grained **Wi-Fi CSI** subcarrier amplitudes on the ESP32-S3, filters and tracks a dynamic baseline, and classifies the RF environment into four states:

- `CALIBRATING` — Gathering initial baseline CSI samples
- `IDLE` — Environment stable, no significant perturbation
- `PRESENCE` — Subtle or sustained CSI perturbation detected
- `MOTION` — Active movement exceeding the configured energy threshold

The ESP32-S3 hosts a lightweight HTTP + WebSocket server (`esp_http_server`) that streams live telemetry at ~10 Hz directly to an embedded single-file HTML5 Canvas dashboard.

---

## Architecture

```text
+-------------------------------------------------------------------+
|                            ESP32-S3                               |
|                                                                   |
|  Wi-Fi RX (CSI) ---> Signal Filtering & ---> Motion Classifier    |
|                      Baseline Tracker        (CALIBRATING/IDLE/   |
|                                               PRESENCE/MOTION)    |
|                                                     |             |
|                                                     v             |
|  Embedded Dashboard <--- WebSocket /ws (~10 Hz) <--+             |
|  (web/index.html)        REST /api/status                         |
|                          REST /api/config (POST threshold)        |
+-------------------------------------------------------------------+
```

### Repository Layout

```text
wavesense-s3/
├── .gitignore
├── README.md
├── firmware/                 # ESP-IDF project (target: esp32s3)
│   ├── CMakeLists.txt
│   ├── sdkconfig.defaults
│   └── main/
│       ├── CMakeLists.txt    # Embeds ../../web/index.html into flash
│       ├── main.c
│       ├── web_server.c/.h
│       └── ...               # CSI receiver, filters, motion detector
└── web/
    └── index.html            # Self-contained offline dashboard (< 60 KB)
```

---

## Building & Flashing (`distrobox enter ubuntu-esp`)

This project is configured for **ESP-IDF** targeting `esp32s3` inside the `ubuntu-esp` Distrobox container.

1. Enter the container and load the ESP-IDF environment:
   ```bash
   distrobox enter ubuntu-esp
   source ~/esp/esp-idf/export.sh
   ```

2. Navigate to the firmware directory and set the target:
   ```bash
   cd /home/john/Estudos/wavesense-s3/firmware
   idf.py set-target esp32s3
   ```

3. Build the firmware (this automatically embeds `web/index.html` into flash):
   ```bash
   idf.py build
   ```

4. Flash and monitor over USB (replace `/dev/ttyACM0` with your ESP32-S3 port if different):
   ```bash
   idf.py -p /dev/ttyACM0 flash monitor
   ```

---

## Wi-Fi Configuration

Before building, configure your Wi-Fi credentials via `menuconfig` or `main/config.h` (never commit real SSIDs or passwords):

```bash
idf.py menuconfig
```

Look for the **WaveSense S3** / Wi-Fi configuration menu to set your STA SSID and password. If STA connection is unconfigured or fails, the firmware can fall back to SoftAP mode (`WaveSense-S3`) so you can connect directly to `http://192.168.4.1/`.

---

## Using the Dashboard

### Live Mode (Hosted on ESP32-S3)
1. Connect to the same network as the ESP32-S3 (or to the `WaveSense-S3` SoftAP).
2. Open `http://<esp32-ip>/` in any modern browser.
3. The dashboard automatically connects to `ws://<window.location.host>/ws` and streams live radar ripples, signal timeline, 32-subcarrier CSI spectrum, and event logs.
4. Use the **Sensitivity / Threshold** slider to tune motion detection live via `POST /api/config`.

### Demo / Offline Mode (Local Laptop)
1. Open `web/index.html` directly in your browser (`file://...`).
2. **Demo Mode** starts automatically with a clear **DEMO MODE** banner and simulated CSI telemetry.
3. Use the quick simulation buttons (**Idle**, **Presence**, **Motion Burst**, **Calibrate**) and the **Threshold** slider to preview how the radar and charts react.
4. To connect from a local file to a running ESP32-S3 on your network, enter the device IP in the host field and click **Connect**.

---

## WebSocket & REST API Schema

### Endpoints
| Method / Protocol | Path | Description |
| :--- | :--- | :--- |
| `GET` | `/` | Serves the embedded `web/index.html` dashboard |
| `GET` | `/api/status` | Returns the latest telemetry JSON snapshot |
| `POST` | `/api/config` | Updates detector threshold (`{"threshold": <float>}`) |
| `WS` | `/ws` | Streams JSON telemetry at ~10 Hz and on state transitions |

### Telemetry JSON Payload (`WS /ws` & `GET /api/status`)
```json
{
  "ts": 123456,
  "motion": true,
  "state": "MOTION",
  "energy": 2.45,
  "baseline": 0.62,
  "threshold": 1.80,
  "rssi": -48,
  "csi_rate": 42,
  "confidence": 0.87,
  "subcarriers": [
    12.4, 14.1, 15.8, 13.2, 11.9, 16.5, 18.2, 17.0,
    14.6, 13.8, 15.1, 19.4, 21.0, 18.7, 16.2, 14.9,
    13.5, 15.4, 17.8, 20.1, 19.3, 16.8, 14.2, 12.9,
    11.7, 13.1, 14.8, 16.0, 15.2, 13.7, 12.1, 11.4
  ]
}
```

| Field | Type | Description |
| :--- | :--- | :--- |
| `ts` | integer | Device timestamp in milliseconds |
| `motion` | boolean | `true` when active motion is detected |
| `state` | string | `"CALIBRATING"`, `"IDLE"`, `"PRESENCE"`, or `"MOTION"` |
| `energy` | float | Current filtered CSI motion energy |
| `baseline` | float | Adaptive background energy baseline |
| `threshold` | float | Active motion detection threshold |
| `rssi` | integer | Wi-Fi RSSI in dBm |
| `csi_rate` | integer | CSI packets processed per second (Hz) |
| `confidence` | float | Detection confidence in `[0.0, 1.0]` |
| `subcarriers` | float[32] | 32 representative CSI subcarrier amplitudes |

### Configuration Payload (`POST /api/config`)
```json
{
  "threshold": 1.80
}
```
