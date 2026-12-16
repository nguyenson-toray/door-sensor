// ESP32-C6 door sensor for TIQN ERP (/door_control, "monitor-only door").
//
// The board reads one magnetic contact and posts the door state to ERP:
//   POST REPORT_URL   Authorization: token <api_key>:<api_secret>
//   {"door_id","state":"open|closed","event":"boot|change|heartbeat","age_ms","rssi","ip","fw"}
// Server side + contract: apps/customize_erpnext/customize_erpnext/network/door/sensor.py
// and network/door/README.md section 13. ERP never calls the board.
//
// Two tasks:
//   loop()   : reads + debounces the contact, queues every change, drives the LEDs.
//              Never blocks, so the LEDs and the door reading keep working while ERP is slow.
//   netTask  : keeps Wi-Fi up, sends boot -> queued changes (oldest first, each with its own
//              age_ms) -> heartbeat. A change is removed from the queue only once ERP answered 200.
//
// LEDs: green = door closed, blue = door open (always from the local contact, also offline).
// Red: off = ERP received the last report; fast blink = no Wi-Fi; slow blink = Wi-Fi but ERP
// does not answer; double blink = ERP refused (wrong token / sensor disabled in ERP);
// steady = starting up. All three off = no power or the board hangs.

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_task_wdt.h>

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

enum Link : uint8_t { LINK_STARTING, LINK_OK, LINK_NO_WIFI, LINK_SERVER_ERROR, LINK_REJECTED };
static volatile Link g_link = LINK_STARTING;

static volatile bool g_doorOpen = false;      // debounced state (written by loop only)
static bool g_bootOpen = false;               // state at boot, sent with event "boot"
static uint32_t g_bootAtMs = 0;

struct Change {
  uint32_t seq;
  uint32_t atMs;   // millis() when the contact really changed (start of the stable period)
  bool open;
};

static Change g_queue[QUEUE_LEN];
static uint8_t g_qHead = 0, g_qCount = 0;
static uint32_t g_qSeq = 0;
static SemaphoreHandle_t g_qLock;

static void queuePush(bool open, uint32_t atMs) {
  xSemaphoreTake(g_qLock, portMAX_DELAY);
  if (g_qCount == QUEUE_LEN) {   // ERP unreachable for long: drop the oldest, keep the latest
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

// Remove the head only if it is still the change that was sent (loop may have dropped it).
static void queuePopIf(uint32_t seq) {
  xSemaphoreTake(g_qLock, portMAX_DELAY);
  if (g_qCount && g_queue[g_qHead].seq == seq) {
    g_qHead = (g_qHead + 1) % QUEUE_LEN;
    g_qCount--;
  }
  xSemaphoreGive(g_qLock);
}

// ---------------------------------------------------------------------------------------------
// LEDs
// ---------------------------------------------------------------------------------------------

static void ledSet(uint8_t pin, bool on) { ledcWrite(pin, on ? LED_DUTY : 0); }

static void ledsBegin() {
  for (uint8_t pin : {PIN_LED_GREEN, PIN_LED_BLUE, PIN_LED_RED}) {
    ledcAttach(pin, LED_PWM_HZ, LED_PWM_BITS);
    ledSet(pin, false);
  }
#ifdef RGB_BUILTIN
  // lamp test on RGB: green -> blue -> red
  rgbLedWrite(RGB_BUILTIN, 0, ONBOARD_RGB_DIM, 0); delay(300);
  rgbLedWrite(RGB_BUILTIN, 0, 0, ONBOARD_RGB_DIM); delay(300);
  rgbLedWrite(RGB_BUILTIN, ONBOARD_RGB_DIM, 0, 0); delay(300);
  rgbLedWrite(RGB_BUILTIN, 0, 0, 0);
#endif
  // lamp test: each external LED once
  for (uint8_t pin : {PIN_LED_GREEN, PIN_LED_BLUE, PIN_LED_RED}) {
    ledSet(pin, true);
    delay(300);
    ledSet(pin, false);
  }
}

static bool redPattern(Link link, uint32_t now) {
  switch (link) {
    case LINK_OK: return false;
    case LINK_STARTING: return true;
    case LINK_NO_WIFI: return (now / 100) % 2 == 0;     // fast: 5 per second
    case LINK_SERVER_ERROR: return (now / 500) % 2 == 0;  // slow: 1 per second
    case LINK_REJECTED: {                                  // double blink, 2 s pause
      uint32_t t = now % 2600;
      return t < 150 || (t >= 300 && t < 450);
    }
  }
  return false;
}

static void ledsUpdate() {
  bool open = g_doorOpen;
  bool red = redPattern(g_link, millis());
  ledSet(PIN_LED_GREEN, !open);
  ledSet(PIN_LED_BLUE, open);
  ledSet(PIN_LED_RED, red);
#ifdef RGB_BUILTIN
  uint8_t r = red ? ONBOARD_RGB_DIM : 0;
  uint8_t g = !open ? ONBOARD_RGB_DIM : 0;
  uint8_t b = open ? ONBOARD_RGB_DIM : 0;
  rgbLedWrite(RGB_BUILTIN, r, g, b);
#endif
}

// ---------------------------------------------------------------------------------------------
// contact
// ---------------------------------------------------------------------------------------------

static bool readOpenRaw() { return digitalRead(PIN_SENSOR) == SENSOR_LEVEL_OPEN; }

static bool g_lastRaw = false;
static uint32_t g_rawSinceMs = 0;

static void sensorBegin() {
  pinMode(PIN_SENSOR, INPUT_PULLUP);
  delay(20);
  // settle: the reading must be the same 5 times in a row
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
// network task
// ---------------------------------------------------------------------------------------------

static WiFiClientSecure g_tls;
static HTTPClient g_http;

// SENT_OK: accepted. SENT_DISABLED: 200 but ok:false (door_id unknown -> added disabled, or the
// sensor is disabled in ERP). AUTH_FAILED: 401/403, NOT accepted. BAD_DATA: 417. SEND_FAILED: no answer.
enum Result : uint8_t { SENT_OK, SENT_DISABLED, AUTH_FAILED, BAD_DATA, SEND_FAILED };

static Result postReport(bool open, const char *event, uint32_t ageMs) {
  char body[256];
  snprintf(body, sizeof(body),
           "{\"door_id\":\"%s\",\"state\":\"%s\",\"event\":\"%s\",\"age_ms\":%lu,"
           "\"rssi\":%d,\"ip\":\"%s\",\"fw\":\"%s\"}",
           DOOR_ID, open ? "open" : "closed", event, (unsigned long)ageMs, (int)WiFi.RSSI(),
           WiFi.localIP().toString().c_str(), FW_VERSION);

  if (!g_http.begin(g_tls, REPORT_URL)) {
    Serial.println("[http] begin failed");
    return SEND_FAILED;
  }
  g_http.addHeader("Content-Type", "application/json");
  g_http.addHeader("Authorization", "token " API_TOKEN);   // never printed
  int code = g_http.POST((uint8_t *)body, strlen(body));
  String reply = code > 0 ? g_http.getString() : String();
  g_http.end();   // keeps the TLS connection open (setReuse) for the next report

  Serial.printf("[http] %s %s age=%lums -> %d\n", event, open ? "open" : "closed", (unsigned long)ageMs, code);
  if (code == 200) {
    reply.replace(" ", "");
    if (reply.indexOf("\"ok\":false") >= 0) {
      // delivered, but ERP does not accept this door: unknown door_id (added disabled) or disabled
      Serial.printf("[http] ERP: %s\n", reply.c_str());
      return SENT_DISABLED;
    }
    return SENT_OK;
  }
  if (code == 401 || code == 403) return AUTH_FAILED;    // wrong token / user lacks role Door Sensor
  if (code == 417) {                                     // ERP says the data is invalid
    Serial.printf("[http] invalid data: %s\n", reply.c_str());
    return BAD_DATA;
  }
  g_tls.stop();   // timeout / 5xx / TLS error: start clean next time
  return SEND_FAILED;
}

static void wifiBegin() {
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);   // mains powered: steady latency, no modem sleep
  WiFi.setAutoReconnect(true);
  static String host = String("door-") + DOOR_ID;   // static: outlives the call whatever setHostname keeps
  host.replace("_", "-");
  WiFi.setHostname(host.c_str());
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
}

static void netTask(void *) {
  esp_task_wdt_add(nullptr);
  g_tls.setCACert(ROOT_CA_PEM);
  g_tls.setHandshakeTimeout(TLS_HANDSHAKE_S);
  g_http.setReuse(true);
  g_http.setConnectTimeout(HTTP_CONNECT_MS);
  g_http.setTimeout(HTTP_TIMEOUT_MS);

  wifiBegin();
  bool bootSent = false;
  bool timeStarted = false;
  uint32_t wifiDownSince = millis();
  uint32_t lastOkMs = millis();      // counts toward the 30-min reboot from power-on
  uint32_t lastSentMs = 0;           // any report delivered (heartbeat is skipped after one)
  uint32_t nextTryMs = 0;

  for (;;) {
    esp_task_wdt_reset();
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
        // not needed by the contract (age_ms is relative); gives TLS a real clock if it checks dates
        configTime(0, 0, "pool.ntp.org", "time.google.com");
        timeStarted = true;
      }
    }

    if ((int32_t)(now - nextTryMs) < 0) {
      vTaskDelay(pdMS_TO_TICKS(50));
      continue;
    }

    // what to send: boot first, then the oldest queued change, else a heartbeat when due
    Change c{};
    bool isChange = false;
    const char *event = nullptr;
    bool open = false;
    uint32_t age = 0;
    if (!bootSent) {
      event = "boot";
      open = g_bootOpen;
      age = now - g_bootAtMs;
    } else if (queuePeek(c)) {
      isChange = true;
      event = "change";
      open = c.open;
      age = now - c.atMs;
    } else if (now - lastSentMs >= HEARTBEAT_MS) {
      event = "heartbeat";
      open = g_doorOpen;
    } else {
      vTaskDelay(pdMS_TO_TICKS(50));
      continue;
    }

    Result r = postReport(open, event, age);
    now = millis();
    if (r == SENT_OK || r == SENT_DISABLED || r == BAD_DATA) {
      // ERP answered for this report: done (sending it again would get the same answer)
      if (!bootSent) bootSent = true;
      else if (isChange) queuePopIf(c.seq);
      lastSentMs = now;
    }
    switch (r) {
      case SENT_OK:
        g_link = LINK_OK;
        lastOkMs = now;
        nextTryMs = now;
        break;
      case SENT_DISABLED:
      case AUTH_FAILED:
        // ERP is reachable but refuses: an admin must act (tick Enabled / new key). Retry slowly;
        // a 401/403 report stays queued and goes out once fixed. No 30-min reboot for this.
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
  }
}

// ---------------------------------------------------------------------------------------------

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.printf("\n[sys] door sensor fw %s, door_id %s\n", FW_VERSION, DOOR_ID);
  Serial.printf("[sys] MAC: %s\n", WiFi.macAddress().c_str());

  esp_task_wdt_config_t wdt = {.timeout_ms = WATCHDOG_MS, .idle_core_mask = 0, .trigger_panic = true};
  if (esp_task_wdt_init(&wdt) == ESP_ERR_INVALID_STATE) esp_task_wdt_reconfigure(&wdt);
  esp_task_wdt_add(nullptr);   // the loop task

  g_qLock = xSemaphoreCreateMutex();
  ledsBegin();
  sensorBegin();
  Serial.printf("[door] at boot: %s\n", g_bootOpen ? "OPEN" : "CLOSED");

  xTaskCreate(netTask, "net", 8192, nullptr, 1, nullptr);
}

void loop() {
  esp_task_wdt_reset();
  sensorPoll();
  ledsUpdate();
  delay(5);
}
