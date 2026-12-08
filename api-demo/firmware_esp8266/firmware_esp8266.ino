#include <ESP8266WiFi.h>
#include <PubSubClient.h>
#include <string.h>
#include <stdlib.h>

#include <ESP8266HTTPClient.h>
#include <ArduinoJson.h>
#include <EEPROM.h>
#include "config.h"

// ============================================================
// Runtime state
// ============================================================

WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);

char statusTopic[MQTT_TOPIC_BUFFER_SIZE];
char heartbeatTopic[MQTT_TOPIC_BUFFER_SIZE];
char ackTopic[MQTT_TOPIC_BUFFER_SIZE];
char commandTopic[MQTT_TOPIC_BUFFER_SIZE];

unsigned long lastWifiAttemptAt = 0;
unsigned long lastMqttAttemptAt = 0;
unsigned long lastHeartbeatAt = 0;
unsigned long lastBlueFlashAt = 0;
unsigned long lastAckAt = 0;

uint32_t lastSentSeq = 0;
bool blueFlashStarted = false;
bool synced = false;
bool resyncRequested = false;

constexpr uint32_t CONFIG_MAGIC = 0x41504931; // EEPROM layout version: API1
struct SavedConfiguration {
  uint32_t magic;
  unsigned long interval;
  uint32_t revision;
};
unsigned long heartbeatIntervalMs = HEARTBEAT_INTERVAL_MS;
uint32_t appliedRevision = 0;
bool configReportPending = false;
unsigned long lastApiPollAt = 0;

// ============================================================
// Hardware indicators
// ============================================================

void setLed(uint8_t pin, bool enabled) {
  digitalWrite(pin, (enabled == LED_ACTIVE_HIGH) ? HIGH : LOW);
}

void updateIndicators(unsigned long now) {
  const bool wifiConnected = WiFi.status() == WL_CONNECTED;
  const bool mqttConnected = wifiConnected && mqttClient.connected();

  // RED: blink if Wi-Fi is missing; steady if MQTT is missing.
  bool redOn = false;
  if (!wifiConnected) {
    redOn = (now / RED_BLINK_HALF_PERIOD_MS) % 2 == 0;
  } else if (!mqttConnected) {
    redOn = true;
  }

  // BLUE: short pulse each time a heartbeat is published.
  const bool blueOn = mqttConnected && blueFlashStarted &&
                      (now - lastBlueFlashAt < BLUE_FLASH_MS);

  // GREEN: current heartbeat was acknowledged by a Python app.
  const bool greenOn = mqttConnected && synced &&
                       (now - lastAckAt < SYNC_ACK_MAX_AGE_MS);

  setLed(RED_LED_PIN, redOn);
  setLed(BLUE_LED_PIN, blueOn);
  setLed(GREEN_LED_PIN, greenOn);
}

// ============================================================
// MQTT application protocol
// ============================================================

void publishHeartbeat(unsigned long now) {
  if (!mqttClient.connected()) return;

  const uint32_t nextSeq = lastSentSeq + 1;
  char payload[MQTT_PAYLOAD_BUFFER_SIZE];
  snprintf(payload, sizeof(payload),
           "{\"device_id\":\"%s\",\"seq\":%lu,\"uptime_s\":%lu}",
           DEVICE_ID,
           static_cast<unsigned long>(nextSeq),
           static_cast<unsigned long>(now / 1000));

  // The telemetry itself is NOT retained (only status is retained).
  if (mqttClient.publish(heartbeatTopic, payload, false)) {
    lastSentSeq = nextSeq;
    lastHeartbeatAt = now;
    lastBlueFlashAt = now;
    blueFlashStarted = true;

    // A NEW message needs a NEW acknowledgment.
    synced = false;
    Serial.print("Heartbeat published: ");
    Serial.println(payload);
  } else {
    synced = false;
    Serial.println("Heartbeat publish failed");
  }
}

void mqttCallback(char* topic, byte* payload, unsigned int length) {
  if (length == 0 || length >= MQTT_INCOMING_BUFFER_SIZE) return;

  char text[MQTT_INCOMING_BUFFER_SIZE];
  memcpy(text, payload, length);
  text[length] = '\0';

  if (strcmp(topic, ackTopic) == 0) {
    // Application-level ACK is a decimal seq of the last heartbeat.
    char* end = nullptr;
    const unsigned long ackSeq = strtoul(text, &end, 10);
    if (text[0] != '\0' && *end == '\0' && lastSentSeq != 0 &&
        ackSeq == lastSentSeq) {
      synced = true;
      lastAckAt = millis();
      Serial.print("Heartbeat acknowledged, seq=");
      Serial.println(ackSeq);
    } else {
      Serial.print("Ignored stale/invalid ACK: ");
      Serial.println(text);
    }
  } else if (strcmp(topic, commandTopic) == 0) {
    if (strcmp(text, MQTT_RESYNC_COMMAND) == 0) {
      // Process outside the callback, after mqttClient.loop().
      resyncRequested = true;
      Serial.println("Remote resync requested");
    }
  }
}

// ============================================================
// Network connection/reconnection
// ============================================================

void tryReconnectWiFi(unsigned long now) {
  if (now - lastWifiAttemptAt < WIFI_RETRY_MS) return;
  lastWifiAttemptAt = now;
  Serial.println("Wi-Fi disconnected; trying to reconnect...");
  WiFi.reconnect();
}

void tryConnectMQTT(unsigned long now) {
  if (now - lastMqttAttemptAt < MQTT_RETRY_MS) return;
  lastMqttAttemptAt = now;

  Serial.print("Connecting to MQTT... ");
  const bool connected = mqttClient.connect(
      DEVICE_ID,
      statusTopic,
      0,                   // Last Will QoS
      true,                // Retain Last Will
      MQTT_OFFLINE_MESSAGE // Last Will content
  );

  if (!connected) {
    Serial.print("failed, state=");
    Serial.println(mqttClient.state());
    return;
  }

  Serial.println("connected");
  mqttClient.subscribe(ackTopic);
  mqttClient.subscribe(commandTopic);
  mqttClient.publish(statusTopic, MQTT_ONLINE_MESSAGE, true);

  synced = false;
  resyncRequested = false;
  publishHeartbeat(millis());
}

// ============================================================
// HTTP configuration (independent of MQTT and its LEDs)
// ============================================================

void pollConfiguration() {
  // Keep HTTP connections separate from the persistent MQTT connection.
  WiFiClient httpClient;
  HTTPClient http;
  http.setTimeout(HTTP_TIMEOUT_MS);
  const String deviceUrl = String(API_BASE_URL) + "/api/v1/devices/" + DEVICE_ID;

  // Re-registering is safe: the server preserves the existing settings.
  JsonDocument registration;
  registration["device_id"] = DEVICE_ID;
  registration["firmware_version"] = FIRMWARE_VERSION;
  String body;
  serializeJson(registration, body);
  Serial.println("[API] Registering device...");
  if (!http.begin(httpClient, String(API_BASE_URL) + "/api/v1/devices/register")) return;
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(body);
  Serial.printf("[API] Registration HTTP %d\n", code);
  http.end();
  if (code != 200) return;

  Serial.println("[API] Requesting configuration...");
  if (!http.begin(httpClient, deviceUrl + "/config")) return;
  code = http.GET();
  Serial.printf("[API] Configuration HTTP %d\n", code);
  String response;
  if (code == 200) response = http.getString();
  http.end();

  if (code == 200) {
    JsonDocument config;
    if (!deserializeJson(config, response) &&
        config["revision"].is<uint32_t>() &&
        config["heartbeat_interval_ms"].is<unsigned long>()) {
      const uint32_t revision = config["revision"];
      const unsigned long interval = config["heartbeat_interval_ms"];
      Serial.printf("[API] Desired revision: %lu\n", static_cast<unsigned long>(revision));
      if (revision > appliedRevision &&
          interval >= MIN_HEARTBEAT_INTERVAL_MS &&
          interval <= MAX_HEARTBEAT_INTERVAL_MS) {
        // Save only when a new valid revision is applied.
        const SavedConfiguration saved = {CONFIG_MAGIC, interval, revision};
        EEPROM.put(0, saved);
        if (!EEPROM.commit()) {
          Serial.println("[CONFIG] EEPROM commit failed; retrying next poll");
          return;
        }
        heartbeatIntervalMs = interval;
        appliedRevision = revision;
        configReportPending = true;
        Serial.printf("[CONFIG] Applied revision: %lu, interval: %lu ms\n",
                      static_cast<unsigned long>(appliedRevision), heartbeatIntervalMs);
      }
    }
  }

  // Keep this pending after a failed POST; retry on the next poll.
  // At boot it is restored from the saved applied revision.
  if (configReportPending) {
    JsonDocument report;
    report["applied_revision"] = appliedRevision;
    body = "";
    serializeJson(report, body);
    Serial.println("[API] Reporting applied configuration...");
    if (!http.begin(httpClient, deviceUrl + "/config-applied")) return;
    http.addHeader("Content-Type", "application/json");
    code = http.POST(body);
    Serial.printf("[API] Config-applied HTTP %d\n", code);
    http.end();
    if (code == 200) configReportPending = false;
  }
}

// ============================================================
// Arduino entry points
// ============================================================

void setup() {
  Serial.begin(SERIAL_BAUD_RATE);

  EEPROM.begin(sizeof(SavedConfiguration));
  SavedConfiguration saved = {};
  EEPROM.get(0, saved);
  if (saved.magic == CONFIG_MAGIC &&
      saved.interval >= MIN_HEARTBEAT_INTERVAL_MS &&
      saved.interval <= MAX_HEARTBEAT_INTERVAL_MS) {
    heartbeatIntervalMs = saved.interval;
    appliedRevision = saved.revision;
  }
  configReportPending = appliedRevision > 0;
  lastApiPollAt = millis() - API_POLL_INTERVAL_MS;
  Serial.printf("[CONFIG] Loaded revision: %lu, interval: %lu ms\n",
                static_cast<unsigned long>(appliedRevision), heartbeatIntervalMs);

  pinMode(RED_LED_PIN, OUTPUT);
  pinMode(BLUE_LED_PIN, OUTPUT);
  pinMode(GREEN_LED_PIN, OUTPUT);
  setLed(RED_LED_PIN, false);
  setLed(BLUE_LED_PIN, false);
  setLed(GREEN_LED_PIN, false);

  snprintf(statusTopic, sizeof(statusTopic), "%s/%s/status", MQTT_TOPIC_PREFIX, DEVICE_ID);
  snprintf(heartbeatTopic, sizeof(heartbeatTopic), "%s/%s/heartbeat", MQTT_TOPIC_PREFIX, DEVICE_ID);
  snprintf(ackTopic, sizeof(ackTopic), "%s/%s/sync/ack", MQTT_TOPIC_PREFIX, DEVICE_ID);
  snprintf(commandTopic, sizeof(commandTopic), "%s/%s/command", MQTT_TOPIC_PREFIX, DEVICE_ID);

  mqttClient.setServer(MQTT_HOST, MQTT_PORT);
  mqttClient.setCallback(mqttCallback);

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  lastWifiAttemptAt = millis();
  lastMqttAttemptAt = millis() - MQTT_RETRY_MS;

  Serial.println("IoT course, stage 3: MQTT LEDs + HTTP configuration");
  Serial.print("Device: ");
  Serial.println(DEVICE_ID);
}

void loop() {
  const unsigned long now = millis();

  if (WiFi.status() != WL_CONNECTED) {
    synced = false;
    tryReconnectWiFi(now);

  } else if (!mqttClient.connected()) {
    synced = false;
    tryConnectMQTT(now);

  } else {
    mqttClient.loop();

    const unsigned long current = millis();

    if (resyncRequested) {
      resyncRequested = false;
      publishHeartbeat(current);

    } else if (current - lastHeartbeatAt >= heartbeatIntervalMs) {
      publishHeartbeat(current);
    }
  }

  if (WiFi.status() == WL_CONNECTED &&
      millis() - lastApiPollAt >= API_POLL_INTERVAL_MS) {
    pollConfiguration();
    lastApiPollAt = millis();
  }

  // Update hardware indicators once per iteration.
  updateIndicators(millis());
}
