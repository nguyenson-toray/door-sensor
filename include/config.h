// Pins, timings and server of the door sensor board. See README.md for the wiring.
#pragma once

#define FW_VERSION "1.0.0"

// ERP endpoint. erp.tiqn.com.vn resolves to 10.0.1.20 through the factory DNS (10.0.1.3).
#define REPORT_URL "https://erp.tiqn.com.vn:8888/api/method/customize_erpnext.network.door.sensor.report"

// ---- pins (ESP32-C6-DevKitC-1, standard board pinout) -----------------------------------
// Avoid GPIO 4/5/8/9/15 (strapping, GPIO8 = on-board RGB LED), 12/13 (USB), 16/17 (UART0).
// Reserved: 0/1 (Phase 2: battery/mains), 3/6/7 (spare).
#define PIN_SENSOR 2      // magnetic contact to GND, internal pull-up
#define PIN_LED_CLOSED 18 // green LED: door closed
#define PIN_LED_OPEN 19   // red LED: door open (wire swapped from v1.0)
#define PIN_LED_STATUS 20 // blue LED: status/errors (wire swapped from v1.0)
#define PIN_LED_MOTION 11 // white LED: PIR motion (NEW in v1.2)
#define PIN_BUZZER 10     // MH-FMD active buzzer (active LOW, VCC from 3.3V)

// PIR Hikvision DS-PDP18-EG2 alarm contacts (NC dry contact, external 10kΩ pullup + 100nF)
#define PIN_PIR_1 21 // PIR slot 1
#define PIN_PIR_2 22 // PIR slot 2
#define PIN_PIR_3 23 // PIR slot 3
#define PIR_SLOT_COUNT 3

// NC contact: closed circuit while the door is closed -> pin LOW = closed, HIGH = open.
// A cut wire therefore reads "open" (fails to the safe side). If the bench test shows the
// opposite (door closed -> "open" on Serial), change this to LOW.
#define SENSOR_LEVEL_OPEN HIGH

// PIR NC contact: closed = LOW (quiet), open = HIGH (motion or wire cut = safe side).
// If the sensor uses NO contacts, change to LOW.
#define PIR_LEVEL_MOTION HIGH

// ---- timing ------------------------------------------------------------------------------
#define DEBOUNCE_MS 500UL                           // door contact debounce (500 ms for spring-close bounce)
#define RETRY_MS 5000UL                             // failed report -> retry
#define REJECTED_RETRY_MS 60000UL                   // 401/403/417: no point retrying every 5 s
#define HEARTBEAT_MS 60000UL                        // ERP marks the door offline after 5 min of silence
#define WIFI_RESTART_MS 60000UL                     // Wi-Fi down this long -> disconnect + begin again
#define NO_SUCCESS_REBOOT_MS (30UL * 60UL * 1000UL) // nothing delivered for 30 min -> reboot
#define WATCHDOG_MS 60000UL
#define HTTP_CONNECT_MS 5000
#define HTTP_TIMEOUT_MS 8000
#define TLS_HANDSHAKE_S 10

#define OTA_FAIL_RETRY_MS (30UL * 60UL * 1000UL) // download failed -> wait before retry
#define OTA_HTTP_TIMEOUT_MS 30000                // longer timeout for firmware download

// ---- buzzer / alarm ------------------------------------------------------------------
#define ALARM_BEEP_MS 500UL                    // on time per beep cycle
#define ALARM_PAUSE_MS 500UL                   // off time per beep cycle
#define ALARM_TIMEOUT_MS (5UL * 60UL * 1000UL) // no heartbeat with alarm for 5 min -> disable
#define ALARM_HEARTBEAT_MS 10000UL             // fast heartbeat while buzzer is active

// ---- PIR -----------------------------------------------------------------------------
#define PIR_DEBOUNCE_MS 200UL        // quiet → motion: pin active this long to trigger
#define PIR_OFF_DELAY_MS 10000UL     // motion → quiet: pin must stay quiet 10s before "yên"
#define PIR_MIN_SEND_MS 5000UL       // min 5s between any two PIR-triggered sends
#define PIR_MOTION_LINGER_MS 30000UL // buzzer stays active 30s after last motion

#define QUEUE_LEN 32 // door changes kept while ERP is unreachable (PIR uses separate path)

// ---- LEDs --------------------------------------------------------------------------------
#define LED_DUTY 102       // 0..255 -> ~40 %: readable, not glaring (external LEDs)
#define ONBOARD_RGB_DIM 20 // on-board WS2812 brightness (0..255, low = not glaring)
#define LED_PWM_HZ 5000
#define LED_PWM_BITS 8
#define REPORT_FLASH_MS 150 // status LED flash duration per report send
#define MOTION_BLINK_MS 250 // motion LED half-period (250 on / 250 off)
#define OTA_STEP_MS 300     // OTA cycling animation step duration
