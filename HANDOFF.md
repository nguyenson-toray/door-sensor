# Bàn giao cho Claude Desktop (máy Windows, VS Code + PlatformIO)

Phân công (16/12/2026): **server ERP** do Claude Code trên server làm (đã xong, đang chạy). **Firmware board** do
Claude Desktop làm trên máy Windows. Thư mục này là spec + bản tham khảo fw 2.0.0. Bản tham khảo này được viết trên
server và chỉ được biên dịch thử, CHƯA chạy trên board thật (16/12: `pio run` OK, pioarduino 61.04.00 = Arduino core 4.0.0, không warning, RAM 14 %, Flash 37 %). Claude Desktop được dùng lại hoặc viết lại, miễn đúng
hợp đồng ở dưới.

## Việc cần làm

Firmware cho ESP32-C6-DevKitC-1-N8 ở cửa Canteen: đọc cảm biến từ, gửi trạng thái về ERP, điều khiển 3 LED.
Đấu nối, bảng LED, cách nạp và các bước test trên bàn: xem `README.md`. Thời gian, chân và URL nằm ở `include/config.h`.

## Hợp đồng với server (KHÔNG được đổi: server đã chạy theo nó)

```
POST https://erp.tiqn.com.vn:8888/api/method/customize_erpnext.network.door.sensor.report
Authorization: token <api_key>:<api_secret>      (user esp32_door@tiqn.com.vn, chỉ role Door Sensor)
Content-Type: application/json
{"door_id":"production_canteen","state":"open|closed","event":"boot|change|heartbeat",
 "age_ms":120,"rssi":-61,"ip":"10.0.1.80","fw":"2.0.0"}
→ 200 {"message":{"ok":true,"changed":<bool>}}
```

- `door_id`: chỉ gồm `[A-Za-z0-9._-]`, tối đa 32 ký tự. Bản test dùng `TEST-C6`; ERP tự thêm nó dưới dạng sensor **tắt**
  và trả `200 ok:false`. Khi lắp thật dùng `production_canteen`.
- `age_ms`: thời gian từ lúc cửa đổi thật tới lúc gửi. Server lấy event_time = lúc nhận − age_ms. Giá trị < 0 hoặc > 24 h
  bị coi là 0.
- Mã trả về:
  - Mọi report đã xử lý đều trả **200**, kể cả report trùng, sensor tắt hay door_id lạ (`ok:false`).
  - 401/403: sai token hoặc thiếu role.
  - 417: dữ liệu sai.
  - Server bỏ qua trường lạ ⇒ có thể gửi thêm `power`/`battery_mv` (GĐ2).
- Heartbeat ≤ 60 s. Sau 5 phút không nhận được gì, ERP coi board offline (đặt trạng thái `unknown` + gửi tin Telegram).
- Cảnh báo do ERP lo: mở/đóng ngoài giờ, cửa bị bỏ mở, offline. Board **không** cần biết giờ làm việc.

## Phần cứng đã chốt

- Cảm biến từ 2 dây **NC**, dây ~1 m: GPIO2 ↔ GND, `INPUT_PULLUP`. LOW = đóng, HIGH = mở, đứt dây = "mở".
- LED: Vf **xanh lá 3,6 V, xanh dương 3,6 V, đỏ 3,9 V**. GPIO chỉ ra 3,3 V nên không đủ ⇒ LED lấy nguồn 5 V và
  đóng/ngắt qua transistor NPN hoặc MOSFET, GPIO18/19/20 vẫn là mức cao = sáng (xem README "LEDs from 5 V").
- Nguồn: UPS mini. Adapter 5 V cấp thẳng cho board, pin 18650 chỉ dự phòng ⇒ không cần deep sleep.
- Wi-Fi: SSID/password ghi cứng trong `include/secrets.h` (không commit). C6 chỉ dùng 2,4 GHz.

## Ý nghĩa LED (user đã duyệt)

Xanh lá sáng liền = cửa đóng · xanh dương sáng liền = cửa mở (luôn đọc từ cảm biến tại chỗ, kể cả khi mất mạng).
Đèn đỏ:
- tắt = ERP đã nhận báo cáo, mọi thứ ổn
- nháy nhanh = mất Wi-Fi
- nháy chậm = có Wi-Fi nhưng ERP không trả lời
- nháy đôi = ERP từ chối (sai token, hoặc sensor chưa được bật trên ERP)
- sáng liền = đang khởi động

Khi bật nguồn, 3 đèn sáng lần lượt 1 vòng.

## Bảo mật

- Không in token ra Serial (fw 1.0.0 từng in).
- Trước khi lắp: bấm **Generate Keys** lại cho `esp32_door@` rồi nạp secret mới.
- Không đưa `secrets.h` vào git hay vào chat.
- HTTPS phải kiểm cert, không dùng `setInsecure`: tin ISRG Root X1 + X2 (`include/root_ca.h`). Chuỗi chứng chỉ hiện
  tại là YE1 → Root YE → X2 → X1.

## Kiểm tra phía ERP khi test

- Trang `/door_control`: thẻ "Canteen" (hoặc TEST-C6 sau khi tick Enabled) hiện Door open/closed và giờ đổi trạng thái.
- Door Sensor (Desk): Last Seen, RSSI, Firmware. Door Sensor Event: mỗi lần đổi trạng thái là 1 dòng.
- Lỗi phía server: Error Log, tiêu đề "Door Sensor".
