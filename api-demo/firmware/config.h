#pragma once

// Wi-Fi
const char* WIFI_SSID = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";

// MQTT
const char* DEVICE_ID = "iot-course-node-01-18";
const char* MQTT_HOST = "broker.emqx.io";
constexpr uint16_t MQTT_PORT = 1883;
const char* MQTT_TOPIC_PREFIX = "iot-course";
const char* MQTT_ONLINE_MESSAGE = "online";
const char* MQTT_OFFLINE_MESSAGE = "offline";
const char* MQTT_RESYNC_COMMAND = "resync";

// Hardware: 3 separate LEDs with individual resistors to GND
constexpr uint8_t RED_LED_PIN = 4;
constexpr uint8_t BLUE_LED_PIN = 3;
constexpr uint8_t GREEN_LED_PIN = 2;
constexpr bool LED_ACTIVE_HIGH = true;

// Intervals and buffers
constexpr unsigned long SERIAL_BAUD_RATE = 115200;
constexpr unsigned long WIFI_RETRY_MS = 7000;
constexpr unsigned long MQTT_RETRY_MS = 3000;
constexpr unsigned long HEARTBEAT_INTERVAL_MS = 5000;
constexpr unsigned long RED_BLINK_HALF_PERIOD_MS = 350;
constexpr unsigned long BLUE_FLASH_MS = 150;
constexpr unsigned long SYNC_ACK_MAX_AGE_MS = 10000;
constexpr size_t MQTT_TOPIC_BUFFER_SIZE = 128;
constexpr size_t MQTT_PAYLOAD_BUFFER_SIZE = 160;
constexpr size_t MQTT_INCOMING_BUFFER_SIZE = 40;

// HTTP API and runtime configuration defaults
const char* API_BASE_URL = "http://192.168.1.50:8000";
const char* FIRMWARE_VERSION = "0.3.0";
constexpr unsigned long API_POLL_INTERVAL_MS = 60000;
constexpr uint16_t HTTP_TIMEOUT_MS = 1500;
constexpr unsigned long MIN_HEARTBEAT_INTERVAL_MS = 5000;
constexpr unsigned long MAX_HEARTBEAT_INTERVAL_MS = 60000;
