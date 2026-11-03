# door-sensor – ESP32-C6 Super Mini → door_control (ERPNext)

Cảm biến cửa từ gửi trạng thái Đóng/Mở về app door_control trên ERPNext qua Wi-Fi.
Hướng dẫn đầy đủ nằm trong tài liệu "Cảm biến cửa ESP32-C6 – Hướng dẫn triển khai".

## Chạy nhanh

1. VS Code + extension **PlatformIO IDE** + **Wokwi Simulator**, cài Git for Windows.
2. Mở thư mục này trong VS Code.
3. Mô phỏng: `python tools/mock_server.py` → chọn `env:wokwi` → Build → mở `diagram.json` → F1 "Wokwi: Start Simulator".
4. Board thật: chọn `env:esp32c6` → Upload → cấp nguồn → kết nối Wi-Fi `Door-xxxx` (mật khẩu `doorsetup`) để nhập Wi-Fi, mã cửa, máy chủ, API key/secret.

## Đấu nối

| Cảm biến | ESP32-C6 |
|---|---|
| COM | GND |
| Chân thông khi cửa đóng | GPIO2 |
| Chân còn lại | để trống / GPIO3 (USE_ALT_PIN 1) |

## Thư mục

- `src/config.h` – chân, thời gian, đường dẫn API, giá trị mặc định
- `src/main.cpp` – chương trình
- `diagram.json`, `wokwi.toml` – mô phỏng Wokwi
- `tools/mock_server.py` – máy chủ giả lập API
