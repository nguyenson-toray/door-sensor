// Copy this file to secrets.h (same folder) and fill it in. secrets.h is in .gitignore:
// never commit it, never paste it in a chat or ticket.
#pragma once

// Wi-Fi at the door. The ESP32-C6 only uses 2.4 GHz: a dual-band SSID is fine.
#define WIFI_SSID      "your-ssid"
#define WIFI_PASSWORD  "your-password"

// ERP user esp32_door@tiqn.com.vn (role Door Sensor only):
// User form > Settings > API Access > Generate Keys. Format "api_key:api_secret".
#define API_TOKEN      "api_key:api_secret"

// = Sensor ID of the Door Sensor in ERP. Bench test: TEST-C6 (ERP adds it disabled).
#define DOOR_ID        "production_canteen"
