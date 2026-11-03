#pragma once

// ===== Phần cứng ESP32-C6 Super Mini =====
#define PIN_SENSOR 2      // chân cảm biến "thông với COM khi cửa ĐÓNG" (COM → GND)
#define PIN_SENSOR_ALT 3  // (tùy chọn) chân còn lại của cảm biến 3 chân, để phát hiện đứt dây
#define USE_ALT_PIN 0     // 1 = dùng PIN_SENSOR_ALT để báo lỗi dây
#define PIN_RGB_LED 8     // LED RGB WS2812 trên board
#define PIN_BOOT_BTN 9    // nút BOOT: giữ 3 giây khi đang chạy → mở trang cấu hình
#define LED_BRIGHTNESS 20 // 0–255, để thấp cho đỡ chói

// LED ngoài: GPIOx → điện trở 330Ω → LED (+), LED (−) → GND. Đặt -1 nếu không lắp
#define PIN_CLOSED_LED 4 // LED xanh lá: sáng khi cửa ĐÓNG
#define PIN_WIFI_LED 5   // LED xanh dương: sáng khi đã kết nối Wi-Fi, nháy khi đang kết nối

// ===== Thời gian =====
#define DEBOUNCE_MS 300UL        // trạng thái phải ổn định bấy lâu mới tính là đổi
#define HEARTBEAT_MS 60000UL     // gửi "còn sống" mỗi 60 giây
#define RETRY_MS 5000UL          // gửi lỗi → thử lại sau 5 giây
#define WIFI_RESTART_MS 600000UL // mất Wi-Fi quá 10 phút → khởi động lại board
#define HTTP_TIMEOUT_MS 8000

#define FW_VERSION "1.0.0"

// ===== Đường dẫn API trên ERPNext =====
#define API_PATH "/api/method/customize_erpnext.network.door.sensor.report"

// ===== Cấu hình mặc định =====
// Board thật: các giá trị này được nhập qua trang cấu hình (WiFiManager) và lưu trong bộ nhớ board.
// Mô phỏng Wokwi: dùng trực tiếp các giá trị dưới đây.
#ifdef SIMULATION
#define SIM_WIFI_SSID "Wokwi-GUEST"
#define SIM_WIFI_PASS ""
#define DEFAULT_DOOR_ID "production_canteen"
// HTTP qua proxy (python tools/proxy.py) — ko dùng HTTPS vì Wokwi hết heap
#define DEFAULT_SERVER "http://host.wokwi.internal:8000"
#else
#define DEFAULT_DOOR_ID ""
#define DEFAULT_SERVER "https://erp.tiqn.com.vn:8888"
#endif
#define DEFAULT_API_KEY "46d9bf496565703"
#define DEFAULT_API_SECRET "7552574c40980e2"

// Mật khẩu Wi-Fi phát ra khi mở trang cấu hình (tối thiểu 8 ký tự)
#define PORTAL_PASSWORD "doorsetup"