# ESP32 HTTP configuration demo

Based on [instructions.md](instructions.md). MQTT heartbeat, ACK, `resync`,
retained status, Last Will and LED behavior are reused from `led_interface`.
HTTP adds registration and a configurable heartbeat interval (5000–60000 ms).

## Start the server

Use Python 3.10 or newer. From `api-demo`:

```bash
python -m venv .venv
source .venv/bin/activate
python -m pip install 'fastapi[standard]' 'paho-mqtt>=2,<3'
cd server
python -m uvicorn main:app --host 0.0.0.0 --port 8000
```

Open <http://127.0.0.1:8000/docs> to try the endpoints.
The server saves records in `server/devices.json`, relative to `main.py`.
Run one server process; the JSON store has no concurrency or recovery support.

## Flash the ESP32

1. Open `firmware/firmware.ino` in Arduino IDE with an ESP32 board selected.
2. Install **PubSubClient** and **ArduinoJson 7** from Library Manager.
   `WiFi`, `HTTPClient` and `Preferences` come with the ESP32 board package.
3. Edit `firmware/config.h`: set Wi-Fi credentials, a unique `DEVICE_ID`,
   and `API_BASE_URL` to your server computer's LAN address, for example
   `http://192.168.1.50:8000`. Allow port 8000 through its firewall.
   `127.0.0.1` on ESP32 refers to the ESP32 itself.
4. Wire LEDs with individual resistors to GND: red GPIO 4, blue GPIO 3,
   green GPIO 2 (or change the pins in `config.h`). Upload the sketch.
5. Open Serial Monitor at 115200 baud to see HTTP results and applied settings.

On boot, the sketch loads its saved interval and applied revision from NVS.
Without saved settings, it uses 5000 ms. Once Wi-Fi connects, and then every
60 seconds, it registers, fetches the desired configuration, validates and
applies a newer revision, and reports the applied revision. Registration never
resets an existing device's configuration.

NVS is written only for a new valid revision. Failed application reports stay
pending until a later poll; after reboot, the saved applied revision is reported
again. If the API is unavailable, MQTT continues with the last saved interval.
HTTP calls are synchronous with 1500 ms connection/read timeouts, so they can
briefly delay MQTT handling and LED updates. There are no waiting loops.

## Start the MQTT monitor

In another terminal, activate the same virtual environment. Match `DEVICE_ID`
in `client/mqtt_sync_client.py` to `firmware/config.h`, then run from `api-demo`:

```bash
python client/mqtt_sync_client.py
python client/mqtt_sync_client.py --no-ack
python client/mqtt_sync_client.py --resync
```

Red blinks without Wi-Fi and stays on without MQTT. Blue pulses on heartbeat
publication. Green indicates a current MQTT application ACK; HTTP success
does not affect it. The monitor is copied unchanged from the previous lesson.

## Try configuration changes

The firmware registers automatically; to test without hardware:

```bash
curl -X POST http://127.0.0.1:8000/api/v1/devices/register \
  -H 'Content-Type: application/json' \
  -d '{"device_id":"iot-course-node-01-18","firmware_version":"0.3.0"}'

curl -X PATCH http://127.0.0.1:8000/api/v1/admin/devices/iot-course-node-01-18/config \
  -H 'Content-Type: application/json' \
  -d '{"heartbeat_interval_ms":20000}'

curl http://127.0.0.1:8000/api/v1/devices/iot-course-node-01-18/config
curl http://127.0.0.1:8000/api/v1/devices/iot-course-node-01-18
```

The last endpoint shows both desired `config.revision` and `applied_revision`
(initially 0 until the device reports). With hardware, wait for the next poll
and observe heartbeat spacing and the reported revision. To simulate its report:

```bash
curl -X POST http://127.0.0.1:8000/api/v1/devices/iot-course-node-01-18/config-applied \
  -H 'Content-Type: application/json' -d '{"applied_revision":2}'
```

Repeat registration: the revision and interval stay unchanged. Repeat the same
PATCH: no new revision is created. Try an interval of `-1000`: the API returns
422 without changing settings. Restart the server to check JSON persistence.
Power-cycle ESP32 with the API stopped to check NVS persistence and MQTT operation.

This lesson keeps validation and basic HTTP result checks only. Authentication,
HTTPS, storage recovery and more extensive error handling are left for later.
The demo uses an unauthenticated public MQTT broker and a plain HTTP API.
