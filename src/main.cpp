// Door sensor – ESP32-C6 Super Mini
// Đọc cảm biến cửa từ, gửi trạng thái về door_control (ERPNext) qua Wi-Fi.
#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <Preferences.h>
#include "config.h"
#ifndef SIMULATION
#include <WiFiManager.h>
#endif

// ---------- Cấu hình lưu trong bộ nhớ board ----------
struct Config
{
  String doorId, server, apiKey, apiSecret;
} cfg;
Preferences prefs;

void loadConfig()
{
  prefs.begin("door", true);
  cfg.doorId = prefs.getString("door", DEFAULT_DOOR_ID);
  cfg.server = prefs.getString("server", DEFAULT_SERVER);
  cfg.apiKey = prefs.getString("key", DEFAULT_API_KEY);
  cfg.apiSecret = prefs.getString("secret", DEFAULT_API_SECRET);
  prefs.end();
#ifdef SIMULATION
  cfg.doorId = DEFAULT_DOOR_ID;
  cfg.server = DEFAULT_SERVER;
#endif
}

void saveConfig()
{
  prefs.begin("door", false);
  prefs.putString("door", cfg.doorId);
  prefs.putString("server", cfg.server);
  prefs.putString("key", cfg.apiKey);
  prefs.putString("secret", cfg.apiSecret);
  prefs.end();
}

// ---------- LED RGB ----------
void led(uint8_t r, uint8_t g, uint8_t b)
{
  rgbLedWrite(PIN_RGB_LED, r * LED_BRIGHTNESS / 255, g * LED_BRIGHTNESS / 255, b * LED_BRIGHTNESS / 255);
}

// ---------- 2 LED ngoài ----------
void setPinLed(int pin, bool on)
{
  if (pin >= 0)
    digitalWrite(pin, on ? HIGH : LOW);
}
void closedLed(bool on) { setPinLed(PIN_CLOSED_LED, on); } // sáng khi cửa đóng
void wifiLed(bool on) { setPinLed(PIN_WIFI_LED, on); }     // sáng khi có Wi-Fi
void wifiLedBlink() { wifiLed((millis() / 500) % 2); }     // nháy 1 Hz khi đang kết nối

void initLeds()
{
  if (PIN_CLOSED_LED >= 0)
    pinMode(PIN_CLOSED_LED, OUTPUT);
  if (PIN_WIFI_LED >= 0)
    pinMode(PIN_WIFI_LED, OUTPUT);
  closedLed(false);
  wifiLed(false);
}

// ---------- Cảm biến ----------
// Trả về "closed", "open" hoặc "fault" (đứt dây, chỉ khi USE_ALT_PIN = 1)
const char *readRaw()
{
  bool mainClosed = digitalRead(PIN_SENSOR) == LOW; // tiếp điểm thông → kéo xuống GND
#if USE_ALT_PIN
  bool altClosed = digitalRead(PIN_SENSOR_ALT) == LOW;
  if (!mainClosed && !altClosed)
    return "fault"; // cả hai chân đều hở → đứt dây
#endif
  return mainClosed ? "closed" : "open";
}

String stableState; // trạng thái đã xác nhận
String candidate;   // trạng thái đang chờ đủ thời gian chống dội
unsigned long candidateSince = 0;
unsigned long stateChangedAt = 0;

bool pollSensor()
{ // true khi trạng thái ổn định vừa đổi
  String raw = readRaw();
  if (raw != candidate)
  {
    candidate = raw;
    candidateSince = millis();
  }
  if (candidate != stableState && millis() - candidateSince >= DEBOUNCE_MS)
  {
    stableState = candidate;
    stateChangedAt = millis();
    return true;
  }
  return false;
}

// ---------- Gửi về ERPNext ----------
bool postState(const char *event)
{
  if (WiFi.status() != WL_CONNECTED)
    return false;
  if (cfg.doorId.isEmpty())
  {
    Serial.println("Chua cau hinh ma cua");
    return false;
  }

  char url[160];
  snprintf(url, sizeof(url), "%s%s", cfg.server.c_str(), API_PATH);

  char body[256];
  snprintf(body, sizeof(body),
           "{\"door_id\":\"%s\",\"state\":\"%s\",\"event\":\"%s\","
           "\"age_ms\":%lu,\"rssi\":%d,\"ip\":\"%s\",\"fw\":\"" FW_VERSION "\"}",
           cfg.doorId.c_str(), stableState.c_str(), event,
           millis() - stateChangedAt, WiFi.RSSI(), WiFi.localIP().toString().c_str());

  Serial.printf("POST %s\n", url);

  HTTPClient http;
  WiFiClientSecure secure;
  WiFiClient plain;
  bool ok;
  if (strncmp(url, "https", 5) == 0)
  {
    secure.setInsecure();
    ok = http.begin(secure, url);
  }
  else
  {
    ok = http.begin(plain, url);
  }
  if (!ok)
  {
    Serial.println("http.begin FAILED");
    return false;
  }

  http.setTimeout(HTTP_TIMEOUT_MS);
  http.addHeader("Content-Type", "application/json");
  if (!cfg.apiKey.isEmpty())
    http.addHeader("Authorization", "token " + cfg.apiKey + ":" + cfg.apiSecret);

  int code = http.POST((uint8_t *)body, strlen(body));
  Serial.printf("-> %d\n", code);
  if (code > 0)
  {
    Serial.println(http.getString());
  }
  else
  {
    Serial.printf("ERR: %s\n", http.errorToString(code).c_str());
  }
  http.end();
  return code == 200;
}

// ---------- Wi-Fi và trang cấu hình ----------
#ifndef SIMULATION
void runConfigPortal()
{
  led(0, 0, 255); // xanh dương: đang ở chế độ cấu hình
  wifiLed(false); // chưa có Wi-Fi nhà máy trong lúc cấu hình
  WiFiManager wm;
  WiFiManagerParameter pDoor("door", "Ma cua (vi du KHO-01)", cfg.doorId.c_str(), 32);
  WiFiManagerParameter pServer("server", "May chu ERPNext", cfg.server.c_str(), 96);
  WiFiManagerParameter pKey("key", "API key", cfg.apiKey.c_str(), 40);
  WiFiManagerParameter pSecret("secret", "API secret", cfg.apiSecret.c_str(), 40);
  wm.addParameter(&pDoor);
  wm.addParameter(&pServer);
  wm.addParameter(&pKey);
  wm.addParameter(&pSecret);
  wm.setConfigPortalTimeout(300); // 5 phút không thao tác → thoát

  String ap = "Door-" + (cfg.doorId.isEmpty() ? String((uint32_t)ESP.getEfuseMac(), HEX) : cfg.doorId);
  wm.startConfigPortal(ap.c_str(), PORTAL_PASSWORD);

  cfg.doorId = pDoor.getValue();
  cfg.server = pServer.getValue();
  cfg.apiKey = pKey.getValue();
  cfg.apiSecret = pSecret.getValue();
  cfg.server.trim();
  if (cfg.server.endsWith("/"))
    cfg.server.remove(cfg.server.length() - 1);
  saveConfig();
  ESP.restart();
}
#endif

void connectWiFi()
{
  WiFi.mode(WIFI_STA);
#ifdef SIMULATION
  WiFi.begin(SIM_WIFI_SSID, SIM_WIFI_PASS, 6);
#else
  WiFi.begin(); // dùng Wi-Fi đã lưu từ trang cấu hình
#endif
  Serial.print("Ket noi Wi-Fi");
  for (int i = 0; i < 40 && WiFi.status() != WL_CONNECTED; i++)
  {
    led(0, 0, (i % 2) ? 255 : 0); // nháy xanh dương
    wifiLed(i % 2);               // LED Wi-Fi ngoài nháy theo
    delay(500);
    Serial.print(".");
  }
  wifiLed(WiFi.status() == WL_CONNECTED);
  Serial.println(WiFi.status() == WL_CONNECTED ? " OK " + WiFi.localIP().toString() : " that bai");
}

bool bootHeld(unsigned long ms)
{
  unsigned long t = millis();
  while (digitalRead(PIN_BOOT_BTN) == LOW)
  {
    if (millis() - t >= ms)
      return true;
    delay(10);
  }
  return false;
}

// ---------- Chương trình chính ----------
bool pending = false; // còn trạng thái chưa gửi được
unsigned long lastSend = 0, lastTry = 0, wifiLostAt = 0;

void showState()
{
  if (stableState == "closed")
    led(0, 255, 0); // xanh lá: cửa đóng
  else if (stableState == "open")
    led(255, 0, 0); // đỏ: cửa mở
  else
    led(255, 0, 255);                 // tím: lỗi dây
  closedLed(stableState == "closed"); // LED ngoài chỉ theo trạng thái cửa
}

void setup()
{
  Serial.begin(115200);
  delay(500);
  pinMode(PIN_SENSOR, INPUT_PULLUP);
#if USE_ALT_PIN
  pinMode(PIN_SENSOR_ALT, INPUT_PULLUP);
#endif
  pinMode(PIN_BOOT_BTN, INPUT_PULLUP);
  initLeds();
  Serial.printf("Door sensor %s\n", FW_VERSION);

  loadConfig();
#ifndef SIMULATION
  // Chưa có cấu hình, hoặc chưa từng kết nối Wi-Fi → mở trang cấu hình
  WiFi.mode(WIFI_STA);
  if (cfg.doorId.isEmpty() || WiFi.SSID().isEmpty())
    runConfigPortal();
#endif
  connectWiFi();

  stableState = candidate = readRaw();
  stateChangedAt = millis();
  showState();
  pending = !postState("boot");
  lastSend = lastTry = millis();
}

void loop()
{
#ifndef SIMULATION
  if (bootHeld(3000))
    runConfigPortal(); // giữ BOOT 3 giây → cấu hình lại
#endif

  // Wi-Fi rớt: tự kết nối lại, quá lâu thì khởi động lại board
  if (WiFi.status() != WL_CONNECTED)
  {
    if (!wifiLostAt)
      wifiLostAt = millis();
    if (millis() - wifiLostAt > WIFI_RESTART_MS)
      ESP.restart();
    led(0, 0, (millis() / 500) % 2 ? 255 : 0);
    wifiLedBlink();
    WiFi.reconnect();
    delay(1000);
  }
  else if (wifiLostAt)
  {
    wifiLostAt = 0;
    wifiLed(true);
    showState();
  }

  if (pollSensor())
  {
    Serial.printf("Cua: %s\n", stableState.c_str());
    showState();
    pending = true;
    lastTry = 0; // gửi ngay
  }

  unsigned long now = millis();
  if (pending && now - lastTry >= (lastTry ? RETRY_MS : 0))
  {
    lastTry = now;
    if (postState("change"))
    {
      pending = false;
      lastSend = now;
    }
  }
  else if (!pending && now - lastSend >= HEARTBEAT_MS)
  {
    lastSend = now;
    if (!postState("heartbeat"))
      pending = true; // gửi lỗi → thử lại theo chu kỳ RETRY_MS
  }
  delay(20);
}