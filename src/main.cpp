// ESP32-C6 door sensor fw 1.2 for TIQN ERP (/door_control).
//
// Reads one magnetic contact + up to 3 PIR sensors, posts state to ERP via HTTPS,
// controls 4 LEDs + onboard RGB LED + buzzer. Identified by MAC address.
//
// Two tasks:
//   loop()   : reads + debounces contact & PIRs, queues changes/motions, drives LEDs + buzzer.
//   netTask  : keeps Wi-Fi up, sends reports, parses alarm/pirs/ota from server response.

#include <Arduino.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <Update.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_ota_ops.h>
#include <driver/gpio.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <esp_timer.h>
#include <math.h>

#include "config.h"
#include "root_ca.h"

#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "Copy include/secrets.example.h to include/secrets.h and fill it in"
#endif

// ---------------------------------------------------------------------------------------------
// shared state
// ---------------------------------------------------------------------------------------------

static String g_mac;  // "AA:BB:CC:DD:EE:FF", set once in setup()

enum Link : uint8_t { LINK_STARTING, LINK_OK, LINK_NO_WIFI, LINK_SERVER_ERROR, LINK_REJECTED };
static volatile Link g_link = LINK_STARTING;

static volatile bool g_otaInProgress = false;
static volatile bool g_doorOpen = false;        // debounced door state (written by loop only)
static volatile bool g_alarmArmed = false;      // true = outside working hours (from ERP)
static volatile uint32_t g_alarmUpdateMs = 0;   // millis() of last response with alarm field
static volatile bool g_pirBuzzer = false;       // true = buzzer on PIR motion (from ERP)
static volatile uint32_t g_lastMotionMs = 0;    // millis() of last PIR motion (any slot, for buzzer)
static volatile bool g_forceHeartbeat = false;  // PIR went quiet -> send heartbeat immediately
static volatile uint8_t g_pirPendingMotion = 0; // bitmask: bit i = slot i+1 has pending motion event
static volatile uint32_t g_pirLastSendMs = 0;   // millis() of last PIR-triggered send (5s throttle)
static volatile uint32_t g_reportFlashMs = 0; // millis() when a report send starts (status LED flash)
static volatile uint32_t g_wifiDrops = 0;     // WiFi connected→lost transitions since boot
static const char *g_resetReason = "other";    // set once in setup()
static bool g_bootOpen = false;
static uint32_t g_bootAtMs = 0;

// PIR slots enabled by server (indexes 0-2 for slots 1-3)
static const uint8_t PIR_PINS[PIR_SLOT_COUNT] = {PIN_PIR_1, PIN_PIR_2, PIN_PIR_3};
static volatile bool g_pirSlotEnabled[PIR_SLOT_COUNT] = {false, false, false};
static bool g_pirState[PIR_SLOT_COUNT] = {};  // debounced PIR state (used by LEDs + buzzer)

static void initResetReason() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:  g_resetReason = "power_on"; break;
    case ESP_RST_BROWNOUT: g_resetReason = "brownout"; break;
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:     g_resetReason = "watchdog"; break;
    case ESP_RST_PANIC:   g_resetReason = "panic"; break;
    case ESP_RST_SW:      g_resetReason = "software"; break;
    default:              g_resetReason = "other"; break;
  }
}

// ---------------------------------------------------------------------------------------------
// event queue (door changes only; PIR uses a separate non-queued path)
// ---------------------------------------------------------------------------------------------

struct Change {
  uint32_t seq;
  uint32_t atMs;
  bool open;
};

static Change g_queue[QUEUE_LEN];
static uint8_t g_qHead = 0, g_qCount = 0;
static uint32_t g_qSeq = 0;
static SemaphoreHandle_t g_qLock;

static void queuePush(bool open, uint32_t atMs) {
  xSemaphoreTake(g_qLock, portMAX_DELAY);
  if (g_qCount == QUEUE_LEN) {
    g_qHead = (g_qHead + 1) % QUEUE_LEN;
    g_qCount--;
  }
  g_queue[(g_qHead + g_qCount) % QUEUE_LEN] = {++g_qSeq, atMs, open};
  g_qCount++;
  xSemaphoreGive(g_qLock);
}

static bool queuePeek(Change &out) {
  xSemaphoreTake(g_qLock, portMAX_DELAY);
  bool any = g_qCount > 0;
  if (any) out = g_queue[g_qHead];
  xSemaphoreGive(g_qLock);
  return any;
}

static void queuePopIf(uint32_t seq) {
  xSemaphoreTake(g_qLock, portMAX_DELAY);
  if (g_qCount && g_queue[g_qHead].seq == seq) {
    g_qHead = (g_qHead + 1) % QUEUE_LEN;
    g_qCount--;
  }
  xSemaphoreGive(g_qLock);
}

// ---------------------------------------------------------------------------------------------
// LEDs (4 external via LEDC + on-board WS2812 RGB on GPIO8)
//
// PIN_LED_CLOSED (18, green)  = door closed
// PIN_LED_OPEN   (19, red)    = door open
// PIN_LED_STATUS (20, blue)   = link status / report flash
// PIN_LED_MOTION (11, white)  = PIR motion blink
//
// All driven from ledsUpdate(), called every 5 ms from loop().
// No delay() — patterns computed from millis().
// ---------------------------------------------------------------------------------------------

static void ledSet(uint8_t pin, bool on) { ledcWrite(pin, on ? LED_DUTY : 0); }

// Only write WS2812 when colour actually changes (spec requirement)
static uint32_t g_lastRgbPacked = 0xFFFFFFFF; // force first write
static void rgbSet(uint8_t r, uint8_t g, uint8_t b) {
#ifdef RGB_BUILTIN
  uint32_t packed = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
  if (packed != g_lastRgbPacked) {
    rgbLedWrite(RGB_BUILTIN, r, g, b);
    g_lastRgbPacked = packed;
  }
#endif
}

static void ledsBegin() {
  for (uint8_t pin : {PIN_LED_CLOSED, PIN_LED_OPEN, PIN_LED_STATUS, PIN_LED_MOTION}) {
    ledcAttach(pin, LED_PWM_HZ, LED_PWM_BITS);
    ledSet(pin, false);
  }
  // Lamp test: green → red → blue → white, 300 ms each, RGB mirrors
  struct { uint8_t pin; uint8_t r, g, b; } seq[] = {
    {PIN_LED_CLOSED, 0, ONBOARD_RGB_DIM, 0},                                   // green
    {PIN_LED_OPEN,   ONBOARD_RGB_DIM, 0, 0},                                   // red
    {PIN_LED_STATUS, 0, 0, ONBOARD_RGB_DIM},                                   // blue
    {PIN_LED_MOTION, ONBOARD_RGB_DIM, ONBOARD_RGB_DIM, ONBOARD_RGB_DIM},       // white
  };
  for (auto &s : seq) {
    ledSet(s.pin, true);
    rgbSet(s.r, s.g, s.b);
    delay(300);
    ledSet(s.pin, false);
  }
  rgbSet(0, 0, 0);
}

// Status LED pattern (blue LED on pin 20)
static bool statusPattern(Link link, uint32_t now) {
  switch (link) {
    case LINK_OK: return false;
    case LINK_STARTING: return true;                      // steady on
    case LINK_NO_WIFI: return (now / 100) % 2 == 0;      // 5 Hz
    case LINK_SERVER_ERROR: return (now / 500) % 2 == 0;  // 1 Hz
    case LINK_REJECTED: {
      uint32_t t = now % 2600;                            // double blink, 2 s pause
      return t < 150 || (t >= 300 && t < 450);
    }
  }
  return false;
}

// Is any enabled PIR slot in debounced-motion state?
static bool anyPirMotion() {
  for (int i = 0; i < PIR_SLOT_COUNT; i++)
    if (g_pirSlotEnabled[i] && g_pirState[i]) return true;
  return false;
}

static void ledsUpdate() {
  uint32_t now = millis();

  // --- OTA: cycle closed(green) → open(red) → status(blue), 300 ms each, motion off ---
  if (g_otaInProgress) {
    uint32_t phase = (now / OTA_STEP_MS) % 3;
    ledSet(PIN_LED_CLOSED, phase == 0);
    ledSet(PIN_LED_OPEN,   phase == 1);
    ledSet(PIN_LED_STATUS, phase == 2);
    ledSet(PIN_LED_MOTION, false);
    uint8_t r = 0, g = 0, b = 0;
    if      (phase == 0) g = ONBOARD_RGB_DIM;  // green
    else if (phase == 1) r = ONBOARD_RGB_DIM;  // red
    else                 b = ONBOARD_RGB_DIM;  // blue
    rgbSet(r, g, b);
    return;
  }

  // --- Normal operation ---
  bool doorOpen = g_doorOpen;

  // Door LEDs: always reflect local sensor
  ledSet(PIN_LED_CLOSED, !doorOpen);
  ledSet(PIN_LED_OPEN,   doorOpen);

  // Status LED: error pattern OR 150 ms flash per report send (when link OK)
  bool statusOn;
  Link link = g_link;
  if (link != LINK_OK) {
    statusOn = statusPattern(link, now);
  } else {
    uint32_t flashMs = g_reportFlashMs;
    statusOn = (flashMs != 0 && now - flashMs < REPORT_FLASH_MS);
  }
  ledSet(PIN_LED_STATUS, statusOn);

  // Motion LED: blink 250/250 when any enabled PIR slot has debounced motion
  bool motionOn = anyPirMotion() && (now / MOTION_BLINK_MS) % 2 == 0;
  ledSet(PIN_LED_MOTION, motionOn);

  // RGB: priority: status blink > motion blink > door colour
  // When status/motion is in "off" phase, fall through to door colour
  uint8_t r = 0, g = 0, b = 0;
  if (statusOn) {
    b = ONBOARD_RGB_DIM;  // blue
  } else if (motionOn) {
    r = ONBOARD_RGB_DIM; g = ONBOARD_RGB_DIM; b = ONBOARD_RGB_DIM;  // white
  } else if (doorOpen) {
    r = ONBOARD_RGB_DIM;  // red
  } else {
    g = ONBOARD_RGB_DIM;  // green
  }
  rgbSet(r, g, b);
}

// ---------------------------------------------------------------------------------------------
// buzzer (MH-FMD module: active LOW, VCC from 3.3V)
// ---------------------------------------------------------------------------------------------

static void buzzerOn()  { digitalWrite(PIN_BUZZER, LOW); }
static void buzzerOff() { digitalWrite(PIN_BUZZER, HIGH); }

static void buzzerBegin() {
  // Use IDF gpio API: on Arduino-ESP32 4.x, digitalWrite() before pinMode() is ignored
  // (IO not set as GPIO), so the pin floats LOW and triggers the active-LOW buzzer.
  gpio_reset_pin((gpio_num_t)PIN_BUZZER);
  gpio_set_level((gpio_num_t)PIN_BUZZER, 1);          // HIGH before output = no beep
  gpio_set_direction((gpio_num_t)PIN_BUZZER, GPIO_MODE_OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);                         // sync Arduino HAL for digitalWrite()
  // test beep
  buzzerOn(); delay(100); buzzerOff();
}

static bool buzzerShouldBeep() {
  if (!g_alarmArmed) return false;
  if (g_doorOpen) return true;
  if (g_pirBuzzer && g_lastMotionMs && millis() - g_lastMotionMs < PIR_MOTION_LINGER_MS)
    return true;
  return false;
}

static void buzzerUpdate() {
  // timeout: no alarm field from server for 5 min -> disable
  if (g_alarmArmed && g_alarmUpdateMs &&
      millis() - g_alarmUpdateMs > ALARM_TIMEOUT_MS) {
    g_alarmArmed = false;
    Serial.println("[alarm] timeout, disabled");
  }

  if (buzzerShouldBeep()) {
    uint32_t t = millis() % (ALARM_BEEP_MS + ALARM_PAUSE_MS);
    if (t < ALARM_BEEP_MS) buzzerOn(); else buzzerOff();
  } else {
    buzzerOff();
  }
}

// ---------------------------------------------------------------------------------------------
// door contact
// ---------------------------------------------------------------------------------------------

static bool readOpenRaw() { return digitalRead(PIN_SENSOR) == SENSOR_LEVEL_OPEN; }

static bool g_lastRaw = false;
static uint32_t g_rawSinceMs = 0;

static void sensorBegin() {
  pinMode(PIN_SENSOR, INPUT_PULLUP);
  delay(20);
  bool v = readOpenRaw();
  for (int same = 0; same < 5;) {
    delay(10);
    bool r = readOpenRaw();
    same = (r == v) ? same + 1 : 0;
    v = r;
  }
  g_doorOpen = g_lastRaw = g_bootOpen = v;
  g_rawSinceMs = g_bootAtMs = millis();
}

static void sensorPoll() {
  uint32_t now = millis();
  bool raw = readOpenRaw();
  if (raw != g_lastRaw) {
    g_lastRaw = raw;
    g_rawSinceMs = now;
    return;
  }
  if (raw != g_doorOpen && now - g_rawSinceMs >= DEBOUNCE_MS) {
    g_doorOpen = raw;
    queuePush(raw, g_rawSinceMs);
    Serial.printf("[door] %s\n", raw ? "OPEN" : "CLOSED");
  }
}

// ---------------------------------------------------------------------------------------------
// PIR sensors (up to 3 slots, only read slots enabled by server via "pirs" response)
//
// Asymmetric debounce:
//   quiet → motion: PIR_DEBOUNCE_MS (200ms)
//   motion → quiet: PIR_OFF_DELAY_MS (10s) — person walking keeps PIR flickering < 10s
//
// PIR events use a separate path (not the door queue):
//   - g_pirPendingMotion bitmask: set by pirPoll, cleared by netTask after sending
//   - Min 5s between PIR-triggered sends (motion event or quiet heartbeat)
//   - Only the latest state matters, no queuing individual events
// ---------------------------------------------------------------------------------------------

static bool g_pirLastRaw[PIR_SLOT_COUNT] = {};
static uint32_t g_pirRawSinceMs[PIR_SLOT_COUNT] = {};
// g_pirState[] declared in shared state section (needed by ledsUpdate before this section)

static void pirBegin() {
  for (int i = 0; i < PIR_SLOT_COUNT; i++) {
    // TODO: change to INPUT when external 10kΩ pullup is installed
    pinMode(PIR_PINS[i], INPUT_PULLUP);
    g_pirLastRaw[i] = digitalRead(PIR_PINS[i]) == PIR_LEVEL_MOTION;
    g_pirRawSinceMs[i] = millis();
    g_pirState[i] = g_pirLastRaw[i];
  }
}

static void pirPoll() {
  uint32_t now = millis();
  for (int i = 0; i < PIR_SLOT_COUNT; i++) {
    if (!g_pirSlotEnabled[i]) continue;

    bool raw = digitalRead(PIR_PINS[i]) == PIR_LEVEL_MOTION;
    if (raw != g_pirLastRaw[i]) {
      g_pirLastRaw[i] = raw;
      g_pirRawSinceMs[i] = now;
      continue;
    }
    if (raw == g_pirState[i]) continue;

    // Asymmetric debounce: 200ms for quiet→motion, 10s for motion→quiet
    uint32_t threshold = raw ? PIR_DEBOUNCE_MS : PIR_OFF_DELAY_MS;
    if (now - g_pirRawSinceMs[i] < threshold) continue;

    g_pirState[i] = raw;

    if (raw) {
      // quiet → motion
      g_lastMotionMs = now;
      Serial.printf("[pir] slot %d motion\n", i + 1);
      g_pirPendingMotion |= (1 << i);  // netTask will send when 5s throttle allows
    } else {
      // motion → quiet (after 10s of silence)
      Serial.printf("[pir] slot %d quiet\n", i + 1);
      g_forceHeartbeat = true;  // netTask sends heartbeat with pir:{} showing false
    }
  }
}

// ---------------------------------------------------------------------------------------------
// network globals
// ---------------------------------------------------------------------------------------------

static WiFiClientSecure g_tls;
static HTTPClient g_http;

// ---------------------------------------------------------------------------------------------
// HTTP OTA
// ---------------------------------------------------------------------------------------------

struct OtaInfo { String version; String url; String md5; int size = 0; };

static String g_otaSkipVer;
static uint32_t g_otaFailMs = 0;

static void otaNvsInit() {
  Preferences prefs;
  prefs.begin("ota", false);
  if (prefs.isKey("pending")) {
    String pending = prefs.getString("pending", "");
    if (pending == FW_VERSION) {
      Serial.printf("[ota] booted new firmware %s, awaiting validation\n", FW_VERSION);
    } else {
      Serial.printf("[ota] rollback detected: %s failed, will skip\n", pending.c_str());
      prefs.putString("skip", pending);
      prefs.remove("pending");
    }
  }
  if (prefs.isKey("skip")) {
    g_otaSkipVer = prefs.getString("skip", "");
    if (g_otaSkipVer.length() > 0)
      Serial.printf("[ota] skipping version %s (previous rollback)\n", g_otaSkipVer.c_str());
  }
  prefs.end();
}

static void otaNvsClearPending() {
  Preferences prefs;
  prefs.begin("ota", false);
  if (prefs.isKey("pending")) prefs.remove("pending");
  prefs.end();
}

static bool otaShouldAttempt(const OtaInfo &ota) {
  if (ota.version == g_otaSkipVer) {
    Serial.printf("[ota] %s skipped (rollback)\n", ota.version.c_str());
    return false;
  }
  if (g_otaFailMs && millis() - g_otaFailMs < OTA_FAIL_RETRY_MS) {
    Serial.printf("[ota] in cooldown, %lu min left\n",
                  (OTA_FAIL_RETRY_MS - (millis() - g_otaFailMs)) / 60000UL);
    return false;
  }
  return true;
}

static bool otaDownloadAndFlash(const OtaInfo &ota) {
  g_tls.setCACert(ROOT_CA_PEM);
  g_tls.setHandshakeTimeout(TLS_HANDSHAKE_S);

  HTTPClient http;
  http.setConnectTimeout(HTTP_CONNECT_MS);
  http.setTimeout(OTA_HTTP_TIMEOUT_MS);

  if (!http.begin(g_tls, ota.url)) {
    Serial.println("[ota] http begin failed");
    return false;
  }
  http.addHeader("Authorization", "token " API_TOKEN);
  const char *hdrs[] = {"x-MD5"};
  http.collectHeaders(hdrs, 1);

  int code = http.GET();
  if (code != 200) {
    Serial.printf("[ota] download HTTP %d\n", code);
    http.end();
    return false;
  }

  int contentLen = http.getSize();
  if (contentLen <= 0 && ota.size > 0) contentLen = ota.size;
  if (contentLen <= 0) {
    Serial.println("[ota] unknown firmware size");
    http.end();
    return false;
  }
  Serial.printf("[ota] firmware size: %d bytes\n", contentLen);

  // Check firmware fits in OTA partition
  const esp_partition_t *part = esp_ota_get_next_update_partition(nullptr);
  if (part && (size_t)contentLen > part->size) {
    Serial.printf("[ota] too large: %d > partition %lu\n", contentLen, (unsigned long)part->size);
    http.end();
    return false;
  }

  // Verify x-MD5 header matches JSON md5 if both present
  if (ota.md5.length() > 0) {
    String headerMd5 = http.header("x-MD5");
    if (headerMd5.length() > 0) {
      headerMd5.toLowerCase();
      String jsonMd5 = ota.md5;
      jsonMd5.toLowerCase();
      if (headerMd5 != jsonMd5) {
        Serial.printf("[ota] MD5 mismatch: header=%s json=%s\n",
                      headerMd5.c_str(), jsonMd5.c_str());
        http.end();
        return false;
      }
    }
  }

  if (!Update.begin(contentLen)) {
    Serial.printf("[ota] Update.begin failed: %s\n", Update.errorString());
    http.end();
    return false;
  }
  if (ota.md5.length() > 0) Update.setMD5(ota.md5.c_str());

  WiFiClient *stream = http.getStreamPtr();
  uint8_t buf[1024];
  size_t written = 0;
  while (written < (size_t)contentLen) {
    esp_task_wdt_reset();
    size_t avail = stream->available();
    if (avail == 0) {
      if (!stream->connected()) break;
      vTaskDelay(pdMS_TO_TICKS(10));
      continue;
    }
    size_t toRead = avail < sizeof(buf) ? avail : sizeof(buf);
    size_t got = stream->read(buf, toRead);
    if (got == 0) break;
    if (Update.write(buf, got) != got) {
      Serial.printf("\n[ota] flash write failed: %s\n", Update.errorString());
      Update.abort();
      http.end();
      return false;
    }
    written += got;
    Serial.printf("[ota] %d/%d (%d%%)\r", (int)written, contentLen, (int)(written * 100 / contentLen));
  }
  Serial.println();
  http.end();

  if (written != (size_t)contentLen) {
    Serial.printf("[ota] incomplete: %d/%d\n", (int)written, contentLen);
    Update.abort();
    return false;
  }
  if (!Update.end()) {
    Serial.printf("[ota] verify failed: %s\n", Update.errorString());
    return false;
  }
  return true;
}

static void performHttpOta(const OtaInfo &ota) {
  Serial.printf("[ota] updating to %s from %s\n", ota.version.c_str(), ota.url.c_str());
  g_otaInProgress = true;  // ledsUpdate() in loop() will show OTA cycling animation

  g_http.end();
  g_tls.stop();
  vTaskDelay(pdMS_TO_TICKS(500));

  buzzerOff();

  {
    Preferences prefs;
    prefs.begin("ota", false);
    prefs.putString("pending", ota.version);
    prefs.end();
  }

  bool ok = otaDownloadAndFlash(ota);

  if (ok) {
    Serial.printf("[ota] success, rebooting to %s\n", ota.version.c_str());
    delay(100);
    ESP.restart();
  }

  Serial.println("[ota] update failed");
  {
    Preferences prefs;
    prefs.begin("ota", false);
    prefs.remove("pending");
    prefs.end();
  }
  g_otaFailMs = millis();
  g_otaInProgress = false;
  g_tls.stop();
  g_tls.setCACert(ROOT_CA_PEM);
  g_tls.setHandshakeTimeout(TLS_HANDSHAKE_S);
}

static void parseOtaInfo(const String &reply, OtaInfo &ota) {
  int idx = reply.indexOf("\"ota\":");
  if (idx < 0) return;
  int vIdx = reply.indexOf("\"version\":\"", idx);
  if (vIdx >= 0) {
    vIdx += 11;
    int vEnd = reply.indexOf('"', vIdx);
    if (vEnd > vIdx) ota.version = reply.substring(vIdx, vEnd);
  }
  int uIdx = reply.indexOf("\"url\":\"", idx);
  if (uIdx >= 0) {
    uIdx += 7;
    int uEnd = reply.indexOf('"', uIdx);
    if (uEnd > uIdx) ota.url = reply.substring(uIdx, uEnd);
  }
  int mIdx = reply.indexOf("\"md5\":\"", idx);
  if (mIdx >= 0) {
    mIdx += 7;
    int mEnd = reply.indexOf('"', mIdx);
    if (mEnd > mIdx) ota.md5 = reply.substring(mIdx, mEnd);
  }
  int sIdx = reply.indexOf("\"size\":", idx);
  if (sIdx >= 0) {
    sIdx += 7;
    ota.size = reply.substring(sIdx).toInt();
  }
}

// ---------------------------------------------------------------------------------------------
// response parsing (alarm, pirs, pir_buzzer, door_id)
// ---------------------------------------------------------------------------------------------

static void parseServerResponse(const String &reply) {
  // alarm
  if (reply.indexOf("\"alarm\":true") >= 0) {
    if (!g_alarmArmed) Serial.println("[alarm] armed (outside working hours)");
    g_alarmArmed = true;
    g_alarmUpdateMs = millis();
  } else if (reply.indexOf("\"alarm\":false") >= 0) {
    if (g_alarmArmed) Serial.println("[alarm] disarmed (working hours)");
    g_alarmArmed = false;
    g_alarmUpdateMs = millis();
  }

  // pir_buzzer
  if (reply.indexOf("\"pir_buzzer\":true") >= 0) {
    g_pirBuzzer = true;
  } else if (reply.indexOf("\"pir_buzzer\":false") >= 0) {
    g_pirBuzzer = false;
  }

  // pirs: array of enabled slot numbers, e.g. [1,3]
  int pirsIdx = reply.indexOf("\"pirs\":[");
  if (pirsIdx >= 0) {
    pirsIdx += 8;
    int pirsEnd = reply.indexOf(']', pirsIdx);
    if (pirsEnd > pirsIdx) {
      String arr = reply.substring(pirsIdx, pirsEnd);
      bool newSlots[PIR_SLOT_COUNT] = {};
      // Parse comma-separated integers properly (avoids substring false positives)
      int pos = 0;
      while (pos < (int)arr.length()) {
        while (pos < (int)arr.length() && (arr[pos] == ',' || arr[pos] == ' ')) pos++;
        if (pos >= (int)arr.length()) break;
        int val = arr.substring(pos).toInt();
        if (val >= 1 && val <= PIR_SLOT_COUNT) newSlots[val - 1] = true;
        while (pos < (int)arr.length() && arr[pos] != ',') pos++;
      }
      for (int i = 0; i < PIR_SLOT_COUNT; i++) {
        if (newSlots[i] != g_pirSlotEnabled[i]) {
          Serial.printf("[pir] slot %d %s\n", i + 1, newSlots[i] ? "enabled" : "disabled");
          g_pirSlotEnabled[i] = newSlots[i];
          if (newSlots[i]) {
            // re-read pin when enabling
            g_pirLastRaw[i] = digitalRead(PIR_PINS[i]) == PIR_LEVEL_MOTION;
            g_pirRawSinceMs[i] = millis();
            g_pirState[i] = g_pirLastRaw[i];
          } else {
            // reset state when disabling
            g_pirState[i] = false;
            g_pirLastRaw[i] = false;
            g_pirRawSinceMs[i] = 0;
          }
        }
      }
    } else {
      // empty array "pirs":[]
      for (int i = 0; i < PIR_SLOT_COUNT; i++) {
        if (g_pirSlotEnabled[i]) {
          Serial.printf("[pir] slot %d disabled\n", i + 1);
          g_pirSlotEnabled[i] = false;
          g_pirState[i] = false;
          g_pirLastRaw[i] = false;
          g_pirRawSinceMs[i] = 0;
        }
      }
    }
  }

  // door_id from server (for Serial reference)
  int diIdx = reply.indexOf("\"door_id\":\"");
  if (diIdx >= 0) {
    diIdx += 11;
    int diEnd = reply.indexOf('"', diIdx);
    if (diEnd > diIdx) {
      static String lastDoorId;
      String doorId = reply.substring(diIdx, diEnd);
      if (doorId != lastDoorId) {
        Serial.printf("[sys] server door_id: %s\n", doorId.c_str());
        lastDoorId = doorId;
      }
    }
  }
}

// ---------------------------------------------------------------------------------------------
// network task
// ---------------------------------------------------------------------------------------------

enum Result : uint8_t { SENT_OK, SENT_DISABLED, AUTH_FAILED, BAD_DATA, SEND_FAILED };

// Build and send a report. atMs = millis() timestamp of the event (age computed at send time).
// pirSlot=0 for door events, 1-3 for PIR motion.
static Result postReport(bool open, const char *event, uint32_t atMs,
                          uint8_t pirSlot, String *replyOut) {
  char body[640];
  int n;
  bool isBoot = strcmp(event, "boot") == 0;
  bool isHeartbeat = strcmp(event, "heartbeat") == 0;

  // Compute age_ms as late as possible (after TLS reuse / connection setup)
  uint32_t ageMs = millis() - atMs;

  // Base fields: mac (always), door_id (transition period if defined)
  n = snprintf(body, sizeof(body),
               "{\"mac\":\"%s\","
#ifdef DOOR_ID
               "\"door_id\":\"%s\","
#endif
               "\"state\":\"%s\",\"event\":\"%s\",\"age_ms\":%lu,"
               "\"rssi\":%d,\"ip\":\"%s\",\"fw\":\"%s\"",
               g_mac.c_str(),
#ifdef DOOR_ID
               DOOR_ID,
#endif
               open ? "open" : "closed", event, (unsigned long)ageMs, (int)WiFi.RSSI(),
               WiFi.localIP().toString().c_str(), FW_VERSION);

  // PIR motion: add pir_slot
  if (pirSlot > 0) {
    n += snprintf(body + n, sizeof(body) - n, ",\"pir_slot\":%d", pirSlot);
  }

  // Heartbeat: always include "pir":{} — true = pin active right now (after debounce)
  // The 30s linger is only for the buzzer, not for the status sent to server.
  if (isHeartbeat) {
    n += snprintf(body + n, sizeof(body) - n, ",\"pir\":{");
    bool first = true;
    for (int i = 0; i < PIR_SLOT_COUNT; i++) {
      if (!g_pirSlotEnabled[i]) continue;
      n += snprintf(body + n, sizeof(body) - n, "%s\"%d\":%s",
                    first ? "" : ",", i + 1, g_pirState[i] ? "true" : "false");
      first = false;
    }
    n += snprintf(body + n, sizeof(body) - n, "}");
  }

  // Health: boot + heartbeat only
  if (isBoot || isHeartbeat) {
    n += snprintf(body + n, sizeof(body) - n, ",\"health\":{");
    bool hFirst = true;
    float temp = temperatureRead();
    if (!isnan(temp)) {
      n += snprintf(body + n, sizeof(body) - n, "\"temp_c\":%.1f", temp);
      hFirst = false;
    }
    uint32_t uptimeSec = (uint32_t)(esp_timer_get_time() / 1000000ULL);
    n += snprintf(body + n, sizeof(body) - n,
                  "%s\"heap_free\":%lu,\"heap_min\":%lu,\"uptime_s\":%lu,"
                  "\"reset\":\"%s\",\"wifi_drops\":%lu}",
                  hFirst ? "" : ",",
                  (unsigned long)ESP.getFreeHeap(),
                  (unsigned long)ESP.getMinFreeHeap(),
                  (unsigned long)uptimeSec,
                  g_resetReason,
                  (unsigned long)g_wifiDrops);
  }

  n += snprintf(body + n, sizeof(body) - n, "}");

  if (n >= (int)sizeof(body)) {
    Serial.printf("[http] WARN body truncated: %d >= %d\n", n, (int)sizeof(body));
  }

  // Print first heartbeat body to Serial for verification
  static bool firstHbPrinted = false;
  if (isHeartbeat && !firstHbPrinted) {
    Serial.printf("[http] body: %s\n", body);
    firstHbPrinted = true;
  }

  if (!g_http.begin(g_tls, REPORT_URL)) {
    Serial.println("[http] begin failed");
    return SEND_FAILED;
  }
  g_http.addHeader("Content-Type", "application/json");
  g_http.addHeader("Authorization", "token " API_TOKEN);
  int code = g_http.POST((uint8_t *)body, strlen(body));
  String reply = code > 0 ? g_http.getString() : String();
  g_http.end();

  Serial.printf("[http] %s %s age=%lums -> %d\n", event, open ? "open" : "closed",
                (unsigned long)ageMs, code);
  if (code == 200) {
    reply.replace(" ", "");
    if (reply.indexOf("\"ok\":false") >= 0) {
      Serial.printf("[http] ERP: %s\n", reply.c_str());
      return SENT_DISABLED;
    }
    if (replyOut) *replyOut = reply;
    return SENT_OK;
  }
  if (code == 401 || code == 403) return AUTH_FAILED;
  if (code == 417) {
    Serial.printf("[http] invalid data: %s\n", reply.c_str());
    return BAD_DATA;
  }
  g_tls.stop();
  return SEND_FAILED;
}

static void wifiBegin() {
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  // Hostname from MAC last 3 bytes: "door-c6-ddeeff"
  String host = "door-c6-" + g_mac.substring(9);
  host.replace(":", "");
  host.toLowerCase();
  WiFi.setHostname(host.c_str());
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}

static void netTask(void *) {
  esp_task_wdt_add(nullptr);
  otaNvsInit();
  g_tls.setCACert(ROOT_CA_PEM);
  g_tls.setHandshakeTimeout(TLS_HANDSHAKE_S);
  g_http.setReuse(true);
  g_http.setConnectTimeout(HTTP_CONNECT_MS);
  g_http.setTimeout(HTTP_TIMEOUT_MS);

  wifiBegin();
  bool bootSent = false;
  bool timeStarted = false;
  bool appValidated = false;
  uint32_t wifiDownSince = millis();
  uint32_t lastOkMs = millis();
  uint32_t lastSentMs = 0;
  uint32_t nextTryMs = 0;

  for (;;) {
    esp_task_wdt_reset();

    if (g_otaInProgress) {
      vTaskDelay(pdMS_TO_TICKS(500));
      continue;
    }

    uint32_t now = millis();

    if (now - lastOkMs > NO_SUCCESS_REBOOT_MS) {
      Serial.println("[sys] nothing delivered for 30 min -> reboot");
      delay(100);
      ESP.restart();
    }

    if (WiFi.status() != WL_CONNECTED) {
      g_link = LINK_NO_WIFI;
      if (!wifiDownSince) {
        Serial.println("[wifi] lost");
        wifiDownSince = now ? now : 1;
        g_wifiDrops = g_wifiDrops + 1;
      }
      if (now - wifiDownSince > WIFI_RESTART_MS) {
        Serial.println("[wifi] still down -> restart Wi-Fi");
        WiFi.disconnect();
        delay(200);
        WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
        wifiDownSince = now;
      }
      vTaskDelay(pdMS_TO_TICKS(200));
      continue;
    }
    if (wifiDownSince) {
      Serial.printf("[wifi] connected %s rssi=%d\n", WiFi.localIP().toString().c_str(), (int)WiFi.RSSI());
      wifiDownSince = 0;
      if (g_link == LINK_NO_WIFI) g_link = LINK_STARTING;
      if (!timeStarted) {
        configTime(0, 0, "pool.ntp.org", "time.google.com");
        timeStarted = true;
      }
    }

    if ((int32_t)(now - nextTryMs) < 0) {
      vTaskDelay(pdMS_TO_TICKS(50));
      continue;
    }

    // Decide what to send: boot -> door queue -> PIR pending motion -> heartbeat
    Change c{};
    bool isDoorChange = false;
    const char *event = nullptr;
    bool open = false;
    uint32_t atMs = now;  // event timestamp (age computed inside postReport)
    uint8_t pirSlot = 0;
    bool isPirSend = false;

    if (!bootSent) {
      event = "boot";
      open = g_bootOpen;
      atMs = g_bootAtMs;
    } else if (queuePeek(c)) {
      isDoorChange = true;
      event = "change";
      open = c.open;
      atMs = c.atMs;
    } else if (g_pirPendingMotion && (now - g_pirLastSendMs >= PIR_MIN_SEND_MS)) {
      // PIR motion event (not queued, just latest pending slot)
      for (int i = 0; i < PIR_SLOT_COUNT; i++) {
        if (g_pirPendingMotion & (1 << i)) {
          pirSlot = i + 1;
          g_pirPendingMotion &= ~(1 << i);
          break;
        }
      }
      event = "motion";
      open = g_doorOpen;
      isPirSend = true;
    } else if (g_forceHeartbeat && (now - g_pirLastSendMs >= PIR_MIN_SEND_MS)) {
      // PIR went quiet -> send heartbeat immediately (with pir:{} showing false)
      g_forceHeartbeat = false;
      event = "heartbeat";
      open = g_doorOpen;
      isPirSend = true;
    } else if (now - lastSentMs >= (buzzerShouldBeep() ? ALARM_HEARTBEAT_MS : HEARTBEAT_MS)) {
      event = "heartbeat";
      open = g_doorOpen;
    } else {
      vTaskDelay(pdMS_TO_TICKS(50));
      continue;
    }

    bool isHeartbeat = strcmp(event, "heartbeat") == 0;
    bool isBoot = strcmp(event, "boot") == 0;
    String replyBody;
    g_reportFlashMs = millis();  // trigger 150 ms status LED flash
    Result r = postReport(open, event, atMs, pirSlot, &replyBody);
    now = millis();

    if (r == SENT_OK || r == SENT_DISABLED || r == BAD_DATA) {
      if (!bootSent) bootSent = true;
      else if (isDoorChange) queuePopIf(c.seq);
      if (isPirSend) g_pirLastSendMs = now;
      lastSentMs = now;
    }

    switch (r) {
      case SENT_OK:
        g_link = LINK_OK;
        lastOkMs = now;
        nextTryMs = now;
        if (!appValidated) {
          esp_ota_mark_app_valid_cancel_rollback();
          otaNvsClearPending();
          Serial.println("[ota] firmware validated (rollback cancelled)");
          appValidated = true;
        }
        break;
      case SENT_DISABLED:
      case AUTH_FAILED:
        g_link = LINK_REJECTED;
        lastOkMs = now;
        nextTryMs = now + REJECTED_RETRY_MS;
        break;
      case BAD_DATA:
        g_link = LINK_REJECTED;
        nextTryMs = now + REJECTED_RETRY_MS;
        break;
      case SEND_FAILED:
        g_link = LINK_SERVER_ERROR;
        nextTryMs = now + RETRY_MS;
        break;
    }

    // Parse server response (alarm, pirs, pir_buzzer, door_id)
    if (r == SENT_OK && replyBody.length() > 0) {
      parseServerResponse(replyBody);

      // OTA: only in heartbeat response
      if (isHeartbeat) {
        OtaInfo ota;
        parseOtaInfo(replyBody, ota);
        if (ota.url.length() > 0 && ota.version.length() > 0 &&
            ota.version != FW_VERSION && otaShouldAttempt(ota)) {
          performHttpOta(ota);
        }
      }
    }
  }
}

// ---------------------------------------------------------------------------------------------

void setup() {
  Serial.begin(115200);
  delay(200);

  WiFi.mode(WIFI_STA);
  g_mac = WiFi.macAddress();
  WiFi.mode(WIFI_OFF);

  initResetReason();
  Serial.printf("\n[sys] door sensor fw %s, MAC %s, reset=%s\n", FW_VERSION, g_mac.c_str(), g_resetReason);
#ifdef DOOR_ID
  Serial.printf("[sys] door_id (transition): %s\n", DOOR_ID);
#endif

  esp_task_wdt_config_t wdt = {.timeout_ms = WATCHDOG_MS, .idle_core_mask = 0, .trigger_panic = true};
  esp_task_wdt_reconfigure(&wdt);
  esp_task_wdt_add(nullptr);

  g_qLock = xSemaphoreCreateMutex();
  ledsBegin();
  buzzerBegin();
  sensorBegin();
  pirBegin();
  Serial.printf("[door] at boot: %s\n", g_bootOpen ? "OPEN" : "CLOSED");

  xTaskCreate(netTask, "net", 12288, nullptr, 1, nullptr);
}

void loop() {
  esp_task_wdt_reset();
  sensorPoll();
  ledsUpdate();  // always: handles OTA cycling animation too
  if (!g_otaInProgress) {
    pirPoll();
    buzzerUpdate();
  }
  delay(5);
}
