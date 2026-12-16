// Pins, timings and server of the door sensor board. See README.md for the wiring.
#pragma once

#define FW_VERSION "2.0.0"

// ERP endpoint. erp.tiqn.com.vn resolves to 10.0.1.20 through the factory DNS (10.0.1.3).
#define REPORT_URL "https://erp.tiqn.com.vn:8888/api/method/customize_erpnext.network.door.sensor.report"

// ---- pins (ESP32-C6-DevKitC-1) ----------------------------------------------------------
// Avoid GPIO 4/5/8/9/15 (strapping, GPIO8 = on-board RGB LED), 12/13 (USB), 16/17 (UART0).
#define PIN_SENSOR      2    // magnetic contact to GND, internal pull-up
#define PIN_LED_GREEN   18   // door closed
#define PIN_LED_BLUE    19   // door open
#define PIN_LED_RED     20   // problem with Wi-Fi / ERP (off = all good)

// NC contact: closed circuit while the door is closed -> pin LOW = closed, HIGH = open.
// A cut wire therefore reads "open" (fails to the safe side). If the bench test shows the
// opposite (door closed -> "open" on Serial), change this to LOW.
#define SENSOR_LEVEL_OPEN HIGH

// ---- timing ------------------------------------------------------------------------------
#define DEBOUNCE_MS          50UL        // contact must stay still this long to count
#define RETRY_MS             5000UL      // failed report -> retry
#define REJECTED_RETRY_MS    60000UL     // 401/403/417: no point retrying every 5 s
#define HEARTBEAT_MS         60000UL     // ERP marks the door offline after 5 min of silence
#define WIFI_RESTART_MS      60000UL     // Wi-Fi down this long -> disconnect + begin again
#define NO_SUCCESS_REBOOT_MS (30UL * 60UL * 1000UL)   // nothing delivered for 30 min -> reboot
#define WATCHDOG_MS          60000UL
#define HTTP_CONNECT_MS      5000
#define HTTP_TIMEOUT_MS      8000
#define TLS_HANDSHAKE_S      10

#define QUEUE_LEN            32          // door changes kept while ERP is unreachable

// ---- LEDs --------------------------------------------------------------------------------
#define LED_DUTY             102         // 0..255 -> ~40 %: readable, not glaring (external LEDs)
#define ONBOARD_RGB_DIM      20          // on-board RGB LED brightness (0..255, low = not glaring)
#define LED_PWM_HZ           5000
#define LED_PWM_BITS         8
